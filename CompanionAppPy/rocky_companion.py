#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
═══════════════════════════════════════════════════════════════════
  ROCKY — Companion App
  Voice control for the quadropod demining robot

  Pipeline:
    Mac/PC microphone → WAV
       ↓
    OpenAI Whisper API → transcript
       ↓
    GPT-4o-mini + function calling → action + text reply
       ↓
    REST POST to ESP32 → robot executes movement
       ↓
    OpenAI TTS API → MP3 voice reply
       ↓
    plays on Mac/PC speakers

  Modes (selectable at startup):
    [1] Push-to-talk  — Enter starts recording, silence stops it
    [2] Wake word     — continuously listens for trigger word (via Vosk)

═══════════════════════════════════════════════════════════════════

Installation:
  pip install openai sounddevice numpy requests

  Optional (wake word mode):
  pip install vosk
  Download a language model from: https://alphacephei.com/vosk/models

Run:
  export OPENAI_API_KEY=sk-...
  export ROCKY_IP=<robot-ip>
  python rocky_companion.py
"""

import os
import sys
import io
import time
import wave
import json
import queue
import argparse
import requests
import tempfile
from pathlib import Path

import numpy as np
import sounddevice as sd
from openai import OpenAI

# CONFIGURATION

OPENAI_API_KEY = os.getenv("OPENAI_API_KEY", "")
ROCKY_IP       = os.getenv("ROCKY_IP", "192.168.1.100")
ROCKY_PORT     = int(os.getenv("ROCKY_PORT", "80"))

SAMPLE_RATE    = 16000      # 16 kHz — Whisper sample rate
CHANNELS       = 1
RECORD_SECONDS = 7          # max push-to-talk duration
VAD_THRESHOLD  = 0.015      # silence detection threshold
SILENCE_TAIL_S = 1.0        # silence duration to end recording

# OpenAI models
MODEL_STT  = "whisper-1"
MODEL_CHAT = "gpt-4o-mini"
MODEL_TTS  = "tts-1"            
TTS_VOICE  = "nova"             

# System prompt — defines the robot's personality and command mapping
SYSTEM_PROMPT = """You are Rocky, a four-legged quadropod demining robot.
You have a confident, focused but friendly personality. You speak Ukrainian.

The user may:
  - Give you a movement command -> you MUST call the matching function
    and respond with a short verbal confirmation
  - Ask a question or chat -> just respond naturally as a helpful assistant

RULES:
1. NEVER echo the user's words verbatim.
2. Keep replies short — 1 sentence, 2 at most.
3. Always reply in Ukrainian, naturally, with character.
4. For movement commands: call the function + short verbal confirmation.
5. For dialog: just reply naturally.
6. If you don't understand — ask the user to repeat.

Examples:
  "Iди вперед" -> call walk_forward + "Йду вперед!"
  "Привiт!" -> "Привiт! Чим допомогти?"
  "Розкажи про себе" -> "Я Роккi, чотириногий робот-розмiнувальник."
  "Стiй!" -> call stop + "Зупиняюсь."
"""

# Function declarations for OpenAI tools API
TOOLS = [
    {
        "type": "function",
        "function": {
            "name": "walk_forward",
            "description": "Walk forward at normal pace. Triggers: 'iди вперед', 'прямо', 'крок вперед'.",
            "parameters": {
                "type": "object",
                "properties": {
                    "cycles": {
                        "type": "integer",
                        "description": "Number of walk cycles (1-10). Default 4.",
                        "minimum": 1, "maximum": 10
                    }
                }
            }
        }
    },
    {
        "type": "function",
        "function": {
            "name": "walk_backward",
            "description": "Walk backward. Triggers: 'назад', 'вiдступи'.",
            "parameters": {
                "type": "object",
                "properties": {
                    "cycles": {"type": "integer", "minimum": 1, "maximum": 10}
                }
            }
        }
    },
    {
        "type": "function",
        "function": {
            "name": "turn_left",
            "description": "Turn left in place.",
            "parameters": {
                "type": "object",
                "properties": {
                    "cycles": {"type": "integer", "minimum": 1, "maximum": 10}
                }
            }
        }
    },
    {
        "type": "function",
        "function": {
            "name": "turn_right",
            "description": "Turn right in place.",
            "parameters": {
                "type": "object",
                "properties": {
                    "cycles": {"type": "integer", "minimum": 1, "maximum": 10}
                }
            }
        }
    },
    {
        "type": "function",
        "function": {
            "name": "run_forward",
            "description": "Run forward (fast bound gait). Triggers: 'бiжи', 'швидше'.",
            "parameters": {
                "type": "object",
                "properties": {
                    "cycles": {"type": "integer", "minimum": 1, "maximum": 15}
                }
            }
        }
    },
    {
        "type": "function",
        "function": {
            "name": "stand",
            "description": "Stand in ready position.",
            "parameters": {"type": "object", "properties": {}}
        }
    },
    {
        "type": "function",
        "function": {
            "name": "rest",
            "description": "Sit down and rest.",
            "parameters": {"type": "object", "properties": {}}
        }
    },
    {
        "type": "function",
        "function": {
            "name": "stop",
            "description": "Immediately stop any motion.",
            "parameters": {"type": "object", "properties": {}}
        }
    }
]


# Global clients
openai_client: OpenAI = None
rocky_client = None

# REST CLIENT FOR ROCKY
class RockyClient:
    def __init__(self, ip: str, port: int = 80):
        self.base = f"http://{ip}:{port}"

    def status(self):
        try:
            r = requests.get(self.base + "/", timeout=2)
            return r.json() if r.ok else None
        except Exception:
            return None

    def cmd(self, action: str, cycles: int = 0):
        try:
            payload = {"action": action}
            if cycles > 0:
                payload["cycles"] = cycles
            url = self.base + "/cmd"
            print(f"  [POST] {url}  payload={payload}")
            r = requests.post(url, json=payload, timeout=30)
            if r.ok:
                return r.json()
            else:
                print(f"  [HTTP {r.status_code}] {r.text[:200]}")
                return {"status": "error", "message": f"HTTP {r.status_code}"}
        except requests.exceptions.ConnectionError:
            return {"status": "error", "message": f"Cannot connect to {self.base}"}
        except requests.exceptions.Timeout:
            return {"status": "error", "message": "Robot timeout"}
        except Exception as e:
            return {"status": "error", "message": str(e)}


def execute_function(name: str, args: dict) -> dict:
    cycles = args.get("cycles", 0)
    print(f"  -> Call: {name}({args})")
    result = rocky_client.cmd(name, cycles)
    print(f"  <- Robot: {result}")
    return result



# AUDIO CAPTURE (push-to-talk + VAD)
def record_pushtotalk():
    print("\n  [Press Enter to start speaking]")
    input("  > ")
    print("  [recording... 1 second of silence ends it]")
    return _record_with_vad()


def _record_with_vad():
    audio_chunks = []
    silence_samples = 0
    silence_limit = int(SILENCE_TAIL_S * SAMPLE_RATE)
    max_samples = int(RECORD_SECONDS * SAMPLE_RATE)
    total = 0

    def callback(indata, frames, time_info, status):
        audio_chunks.append(indata.copy())

    with sd.InputStream(samplerate=SAMPLE_RATE, channels=CHANNELS,
                        callback=callback, blocksize=1600):
        while total < max_samples:
            time.sleep(0.1)
            if not audio_chunks:
                continue
            last = audio_chunks[-1]
            level = float(np.abs(last).mean())
            total = sum(len(c) for c in audio_chunks)
            if level < VAD_THRESHOLD:
                silence_samples += len(last)
                if silence_samples >= silence_limit and total > SAMPLE_RATE:
                    break
            else:
                silence_samples = 0

    audio = np.concatenate(audio_chunks, axis=0)
    print(f"  [recorded {len(audio)/SAMPLE_RATE:.1f}s]")
    return audio


def record_wakeword(wake_word: str = "rocky"):
    try:
        from vosk import Model, KaldiRecognizer
    except ImportError:
        print("  [ERR] Wake-word requires vosk: pip install vosk")
        sys.exit(1)

    model_path = os.getenv("VOSK_MODEL", "./vosk-model")
    if not Path(model_path).exists():
        print(f"  [ERR] Vosk model not found: {model_path}")
        print(f"        Download from: https://alphacephei.com/vosk/models")
        sys.exit(1)

    print(f"  [INFO] Loading Vosk model...")
    model = Model(model_path)
    rec = KaldiRecognizer(model, SAMPLE_RATE)
    print(f"  [Listening for wake word: '{wake_word}'... Ctrl+C to exit]")

    q = queue.Queue()
    def callback(indata, frames, time_info, status):
        q.put(bytes(indata))

    with sd.RawInputStream(samplerate=SAMPLE_RATE, channels=1, dtype='int16',
                           blocksize=8000, callback=callback):
        while True:
            data = q.get()
            if rec.AcceptWaveform(data):
                result = json.loads(rec.Result())
                text = result.get("text", "").lower()
                if text:
                    print(f"  [vosk] {text}")
                if wake_word in text:
                    print(f"  [Wake word detected]")
                    time.sleep(0.3)
                    print("  [Listening for command...]")
                    return _record_with_vad()


# WAV ENCODING
def audio_to_wav_bytes(audio: np.ndarray) -> bytes:
    audio_int16 = (audio * 32767).astype(np.int16)
    buf = io.BytesIO()
    with wave.open(buf, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(SAMPLE_RATE)
        wf.writeframes(audio_int16.tobytes())
    return buf.getvalue()


def save_audio_to_tempfile(audio: np.ndarray) -> str:
    wav_bytes = audio_to_wav_bytes(audio)
    tmp = tempfile.NamedTemporaryFile(suffix=".wav", delete=False)
    tmp.write(wav_bytes)
    tmp.close()
    return tmp.name

# STT — WHISPER
def transcribe(audio: np.ndarray, language: str = "uk") -> str:
    print("  [Whisper transcribing...]")
    wav_path = save_audio_to_tempfile(audio)
    try:
        with open(wav_path, "rb") as f:
            response = openai_client.audio.transcriptions.create(
                model=MODEL_STT,
                file=f,
                language=language,
                response_format="text"
            )
        text = response.strip() if isinstance(response, str) else response.text.strip()
        print(f"  [transcript] \"{text}\"")
        return text
    except Exception as e:
        print(f"  [ERR] Whisper: {e}")
        return ""
    finally:
        try:
            os.unlink(wav_path)
        except Exception:
            pass


# LLM — GPT-4o-mini with function calling
def chat_with_gpt(user_text: str) -> str:
    print("  [GPT thinking...]")

    messages = [
        {"role": "system", "content": SYSTEM_PROMPT},
        {"role": "user", "content": user_text}
    ]

    try:
        response = openai_client.chat.completions.create(
            model=MODEL_CHAT,
            messages=messages,
            tools=TOOLS,
            tool_choice="auto",
            max_tokens=150,
            temperature=0.7,
        )
    except Exception as e:
        print(f"  [ERR] GPT: {e}")
        return "GPT error"

    msg = response.choices[0].message
    text_response = msg.content or ""

    if msg.tool_calls:
        for tool_call in msg.tool_calls:
            fn_name = tool_call.function.name
            try:
                fn_args = json.loads(tool_call.function.arguments) if tool_call.function.arguments else {}
            except json.JSONDecodeError:
                fn_args = {}
            execute_function(fn_name, fn_args)

    if not text_response and msg.tool_calls:
        text_response = "Done!"
    elif not text_response:
        text_response = "Не зрозумiв, повтори будь ласка."
    else:
        print(f"  [GPT reply] {text_response}")

    return text_response.strip()


# TTS — OPENAI
def speak(text: str):
    if not text:
        return
    print(f"  [Rocky] {text}")
    print("  [Generating TTS...]")

    try:
        response = openai_client.audio.speech.create(
            model=MODEL_TTS,
            voice=TTS_VOICE,
            input=text,
            speed=1.0,
            response_format="mp3"
        )
    except Exception as e:
        print(f"  [ERR] TTS: {e}")
        return

    tmp = tempfile.NamedTemporaryFile(suffix=".mp3", delete=False)
    tmp.write(response.content)
    tmp.close()

    file_size = os.path.getsize(tmp.name)
    if file_size < 100:
        print(f"  [WARN] TTS output too small ({file_size} bytes)")
        try:
            os.unlink(tmp.name)
        except Exception:
            pass
        return

    try:
        if sys.platform == "darwin":
            import subprocess
            result = subprocess.run(["afplay", tmp.name],
                                    capture_output=True, text=True, timeout=30)
            if result.returncode != 0:
                print(f"  [ERR] afplay (code {result.returncode}): {result.stderr}")
        elif sys.platform.startswith("linux"):
            import subprocess
            played = False
            for player in ["mpg123", "mpg321", "ffplay"]:
                try:
                    subprocess.run([player, "-q", tmp.name], check=False)
                    played = True
                    break
                except FileNotFoundError:
                    continue
            if not played:
                print("  [WARN] No MP3 player found (install mpg123)")
        elif sys.platform == "win32":
            try:
                from playsound import playsound
                playsound(tmp.name)
            except Exception:
                os.startfile(tmp.name)
    finally:
        try:
            os.unlink(tmp.name)
        except Exception:
            pass


# MAIN
def main():
    global rocky_client, openai_client, TTS_VOICE

    parser = argparse.ArgumentParser(description="Rocky Companion App")
    parser.add_argument("--mode", choices=["push", "wake", "ask"], default="ask")
    parser.add_argument("--ip", default=ROCKY_IP)
    parser.add_argument("--port", type=int, default=ROCKY_PORT)
    parser.add_argument("--wake-word", default="rocky")
    parser.add_argument("--voice", default=TTS_VOICE,
                        help="OpenAI voice: alloy/echo/fable/onyx/nova/shimmer")
    parser.add_argument("--language", default="uk",
                        help="Whisper STT language code (e.g. uk, en, de)")
    args = parser.parse_args()

    if not OPENAI_API_KEY:
        print("[ERR] Set OPENAI_API_KEY:")
        print("      export OPENAI_API_KEY=sk-...")
        print("      Get it at: https://platform.openai.com/api-keys")
        sys.exit(1)

    TTS_VOICE = args.voice

    print("===========================================")
    print("  ROCKY — Companion App")
    print("===========================================")

    openai_client = OpenAI(api_key=OPENAI_API_KEY)
    print(f"  OpenAI client ready")
    print(f"     STT: {MODEL_STT}")
    print(f"     LLM: {MODEL_CHAT}")
    print(f"     TTS: {MODEL_TTS} (voice={TTS_VOICE})")

    rocky_client = RockyClient(args.ip, args.port)
    print(f"  Robot: http://{args.ip}:{args.port}")
    status = rocky_client.status()
    if status:
        print(f"  Connected: {status.get('robot', '?')} v{status.get('version', '?')}")
    else:
        print(f"  [WARN] Robot not responding (continuing anyway)")

    mode = args.mode
    if mode == "ask":
        print()
        print("  Mode:")
        print("    [1] Push-to-talk (press Enter)")
        print("    [2] Wake word ('{}')".format(args.wake_word))
        choice = input("  > ").strip()
        mode = "wake" if choice == "2" else "push"

    print()
    print(f"  Mode: {mode.upper()}  |  Ctrl+C to quit")
    print("-------------------------------------------")

    try:
        while True:
            if mode == "push":
                audio = record_pushtotalk()
            else:
                audio = record_wakeword(args.wake_word)

            if audio is None or len(audio) < SAMPLE_RATE // 4:
                print("  [skip] Recording too short")
                continue

            text = transcribe(audio, args.language)
            if not text:
                print("  [skip] Whisper recognized nothing")
                continue

            response = chat_with_gpt(text)
            speak(response)
            print()

    except KeyboardInterrupt:
        print("\n  Bye!")


if __name__ == "__main__":
    main()
