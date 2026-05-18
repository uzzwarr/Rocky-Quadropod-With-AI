/*
 * ═══════════════════════════════════════════════════════════════════
 *  ROCKY — Quadropod Demining Robot
 *  Main firmware (ESP32-S3 + 8 servos + WiFi REST API)
 *
 *  Features:
 *    - Smooth quadruped walking (4-phase trot gait)
 *    - Adaptive smoothstep servo interpolation
 *    - WiFi REST API for remote control
 *    - WS2812B status LED with mode colors
 *    - Emergency stop flag
 *
 *  REST API endpoints:
 *     GET  /        → status (JSON)
 *     POST /walk    → walkForward(cycles)
 *     POST /back    → walkBackward(cycles)
 *     POST /left    → turnLeft(cycles)
 *     POST /right   → turnRight(cycles)
 *     POST /run     → runForward(cycles)
 *     POST /stand   → standing pose
 *     POST /rest    → resting pose
 *     POST /stop    → emergency stop
 *     POST /cmd     → universal command {action, cycles}
 *     POST /tune    → adjust gait parameters
 *
 *  Servo pinout (ESP32-S3):
 *    Index │ GPIO │ Joint
 *      0   │  15  │ R1 — Right Front Hip
 *      1   │  16  │ R2 — Right Back Hip
 *      2   │   8  │ L1 — Left Front Hip
 *      3   │   6  │ L2 — Left Back Hip
 *      4   │  17  │ R4 — Right Front Knee
 *      5   │   4  │ R3 — Right Back Knee
 *      6   │   5  │ L3 — Left Front Knee
 *      7   │   7  │ L4 — Left Back Knee
 *
 *  Status LED: GPIO 48 (onboard WS2812B)
 *
 *  Required libraries (Arduino Library Manager):
 *    - ESP32Servo by Kevin Harrington
 *    - ArduinoJson by Benoit Blanchon (>= 7.0)
 *    - Adafruit NeoPixel
 *
 *  License: MIT
 * ═══════════════════════════════════════════════════════════════════
 */

#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <ESP32Servo.h>
#include <Adafruit_NeoPixel.h>

// CONFIGURATION — SET YOUR OWN VALUES
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const uint16_t HTTP_PORT  = 80;

// ─── SERVO PINOUT ──────────────────────────────────────────────────
Servo servos[8];
const int servoPins[8] = {
  15, // 0: R1 — Right Front Hip
  16, // 1: R2 — Right Back Hip
   8, // 2: L1 — Left Front Hip
   6, // 3: L2 — Left Back Hip
  17, // 4: R4 — Right Front Knee
   4, // 5: R3 — Right Back Knee
   5, // 6: L3 — Left Front Knee
   7  // 7: L4 — Left Back Knee
};

// Current and target servo angles (absolute 0-180 degrees)
float currentPos[8] = {90, 90, 90, 90, 90, 90, 90, 90};
int   targetPos[8]  = {90, 90, 90, 90, 90, 90, 90, 90};

// STATUS LED
#define LED_PIN     48
#define LED_COUNT   1
Adafruit_NeoPixel statusLED(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

#define COLOR_BOOTING    statusLED.Color(40, 20, 0)
#define COLOR_NO_WIFI    statusLED.Color(60, 0, 0)
#define COLOR_READY      statusLED.Color(0, 30, 0)
#define COLOR_WALK       statusLED.Color(0, 0, 50)
#define COLOR_BUSY       statusLED.Color(50, 30, 0)

void setLED(uint32_t color) {
  statusLED.setPixelColor(0, color);
  statusLED.show();
}

// GAIT PARAMETERS (tunable via REST /tune)
int   walkStand   = 90;    // neutral position
int   walkLift    = 115;   // knee lift angle
int   walkStride  = 30;    // hip swing amplitude

// Running parameters — larger amplitudes, faster
int   runLift     = 130;
int   runStride   = 42;
int   runDuration = 150;

// Emergency stop flag (checked inside gait cycles)
volatile bool stopFlag = false;

// SMOOTHSTEP INTERPOLATION
// Animates all 8 servos to their target positions with ease-in-out.
// Adaptive step count: 1 step per 2 degrees, clamped to [8, 30].
// This eliminates jerky transitions between gait phases.
void moveSmoothly(int durationMs) {
  if (stopFlag) return;

  // Compute max delta across all servos
  float maxDelta = 0;
  for (int i = 0; i < 8; i++) {
    float d = fabs(targetPos[i] - currentPos[i]);
    if (d > maxDelta) maxDelta = d;
  }

  // Adaptive step count
  int steps = (int)(maxDelta / 2.0f);
  if (steps < 8)  steps = 8;
  if (steps > 30) steps = 30;

  int delayPerStep = durationMs / steps;
  if (delayPerStep < 2) delayPerStep = 2;

  float startPos[8];
  for (int i = 0; i < 8; i++) startPos[i] = currentPos[i];

  for (int s = 1; s <= steps; s++) {
    if (stopFlag) return;
    float t = (float)s / (float)steps;
    // Smoothstep: 3t^2 - 2t^3 (ease-in-out)
    float te = t * t * (3.0f - 2.0f * t);

    for (int i = 0; i < 8; i++) {
      float angle = startPos[i] + (targetPos[i] - startPos[i]) * te;
      int ai = (int)round(angle);
      if (ai < 0) ai = 0;
      if (ai > 180) ai = 180;
      servos[i].write(ai);
      currentPos[i] = angle;
    }
    delay(delayPerStep);
  }

  // Pin final positions exactly
  for (int i = 0; i < 8; i++) currentPos[i] = targetPos[i];
}

// BASIC POSES
void poseStand() {
  for (int i = 0; i < 8; i++) targetPos[i] = walkStand;
  moveSmoothly(400);
}

void poseRest() {
  // Hips centered, knees bent (robot sits down)
  for (int i = 0; i < 4; i++) targetPos[i] = walkStand;
  for (int i = 4; i < 8; i++) targetPos[i] = walkStand - 35;
  moveSmoothly(500);
}

void poseReady() {
  for (int i = 0; i < 4; i++) targetPos[i] = walkStand;
  for (int i = 4; i < 8; i++) targetPos[i] = walkStand - 10;
  moveSmoothly(300);
}

// ═══════════════════════════════════════════════════════════════════
// WALKING FORWARD — 4-phase diagonal trot gait
// ═══════════════════════════════════════════════════════════════════
void walkForwardOnce() {
  int fwdR = walkStand + walkStride;
  int bwdR = walkStand - walkStride;
  int fwdL = walkStand - walkStride;
  int bwdL = walkStand + walkStride;

  // Phase 1: Diagonal A lifts knees and swings hips forward
  targetPos[6] = walkLift;   // L3 knee up
  targetPos[5] = walkLift;   // R3 knee up
  targetPos[4] = walkStand;
  targetPos[7] = walkStand;

  targetPos[2] = fwdL;       // L1 hip forward
  targetPos[1] = fwdR;       // R2 hip forward
  targetPos[0] = bwdR;       // R1 hip pushes back
  targetPos[3] = bwdL;       // L2 hip pushes back
  moveSmoothly(400);

  // Phase 2: Diagonal A plants knees
  targetPos[6] = walkStand;
  targetPos[5] = walkStand;
  moveSmoothly(180);

  if (stopFlag) return;

  // Phase 3: Diagonal B lifts knees and swings hips forward
  targetPos[4] = walkLift;
  targetPos[7] = walkLift;
  targetPos[6] = walkStand;
  targetPos[5] = walkStand;

  targetPos[0] = fwdR;
  targetPos[3] = fwdL;
  targetPos[2] = bwdL;
  targetPos[1] = bwdR;
  moveSmoothly(400);

  // Phase 4: Diagonal B plants knees
  targetPos[4] = walkStand;
  targetPos[7] = walkStand;
  moveSmoothly(180);
}

// WALKING BACKWARD — inverted hip directions
void walkBackwardOnce() {
  int fwdR = walkStand - walkStride;
  int bwdR = walkStand + walkStride;
  int fwdL = walkStand + walkStride;
  int bwdL = walkStand - walkStride;

  targetPos[6] = walkLift;
  targetPos[5] = walkLift;
  targetPos[4] = walkStand;
  targetPos[7] = walkStand;
  targetPos[2] = fwdL;
  targetPos[1] = fwdR;
  targetPos[0] = bwdR;
  targetPos[3] = bwdL;
  moveSmoothly(400);

  targetPos[6] = walkStand;
  targetPos[5] = walkStand;
  moveSmoothly(180);

  if (stopFlag) return;

  targetPos[4] = walkLift;
  targetPos[7] = walkLift;
  targetPos[6] = walkStand;
  targetPos[5] = walkStand;
  targetPos[0] = fwdR;
  targetPos[3] = fwdL;
  targetPos[2] = bwdL;
  targetPos[1] = bwdR;
  moveSmoothly(400);

  targetPos[4] = walkStand;
  targetPos[7] = walkStand;
  moveSmoothly(180);
}

// TURN RIGHT — left legs step forward, right legs step backward
void turnRightOnce() {
  // Phase 1: Diagonal A lifts
  targetPos[6] = walkLift;
  targetPos[5] = walkLift;
  targetPos[4] = walkStand;
  targetPos[7] = walkStand;

  targetPos[0] = walkStand + walkStride;
  targetPos[1] = walkStand + walkStride;
  targetPos[2] = walkStand - walkStride;
  targetPos[3] = walkStand - walkStride;
  moveSmoothly(400);

  targetPos[6] = walkStand;
  targetPos[5] = walkStand;
  moveSmoothly(180);

  if (stopFlag) return;

  // Phase 3: Diagonal B continues rotation
  targetPos[4] = walkLift;
  targetPos[7] = walkLift;
  targetPos[6] = walkStand;
  targetPos[5] = walkStand;

  targetPos[0] = walkStand - walkStride;
  targetPos[1] = walkStand - walkStride;
  targetPos[2] = walkStand + walkStride;
  targetPos[3] = walkStand + walkStride;
  moveSmoothly(400);

  targetPos[4] = walkStand;
  targetPos[7] = walkStand;
  moveSmoothly(180);
}

// TURN LEFT — mirrored turnRight
void turnLeftOnce() {
  targetPos[6] = walkLift;
  targetPos[5] = walkLift;
  targetPos[4] = walkStand;
  targetPos[7] = walkStand;

  targetPos[0] = walkStand - walkStride;
  targetPos[1] = walkStand - walkStride;
  targetPos[2] = walkStand + walkStride;
  targetPos[3] = walkStand + walkStride;
  moveSmoothly(400);

  targetPos[6] = walkStand;
  targetPos[5] = walkStand;
  moveSmoothly(180);

  if (stopFlag) return;

  targetPos[4] = walkLift;
  targetPos[7] = walkLift;
  targetPos[6] = walkStand;
  targetPos[5] = walkStand;

  targetPos[0] = walkStand + walkStride;
  targetPos[1] = walkStand + walkStride;
  targetPos[2] = walkStand - walkStride;
  targetPos[3] = walkStand - walkStride;
  moveSmoothly(400);

  targetPos[4] = walkStand;
  targetPos[7] = walkStand;
  moveSmoothly(180);
}

// RUNNING — bound gait (front pair + back pair sync, larger amplitude)
void runForwardOnce() {
  int fwdR = walkStand + runStride;
  int bwdR = walkStand - runStride;
  int fwdL = walkStand - runStride;
  int bwdL = walkStand + runStride;

  // Phase 1: Front legs (R4, L3) lift and swing forward
  targetPos[4] = runLift;
  targetPos[6] = runLift;
  targetPos[5] = walkStand;
  targetPos[7] = walkStand;

  targetPos[0] = fwdR;
  targetPos[2] = fwdL;
  targetPos[1] = bwdR;
  targetPos[3] = bwdL;
  moveSmoothly(runDuration);

  // Phase 2: Front plant
  targetPos[4] = walkStand;
  targetPos[6] = walkStand;
  moveSmoothly(60);

  if (stopFlag) return;

  // Phase 3: Back legs (R3, L4) lift
  targetPos[5] = runLift;
  targetPos[7] = runLift;
  targetPos[4] = walkStand;
  targetPos[6] = walkStand;

  targetPos[1] = fwdR;
  targetPos[3] = fwdL;
  targetPos[0] = bwdR;
  targetPos[2] = bwdL;
  moveSmoothly(runDuration);

  // Phase 4: Back plant
  targetPos[5] = walkStand;
  targetPos[7] = walkStand;
  moveSmoothly(60);
}


// CYCLE SERIES (with stop flag check)
void walkForward(int cycles)  { stopFlag = false; for (int i = 0; i < cycles && !stopFlag; i++) walkForwardOnce(); }
void walkBackward(int cycles) { stopFlag = false; for (int i = 0; i < cycles && !stopFlag; i++) walkBackwardOnce(); }
void turnRight(int cycles)    { stopFlag = false; for (int i = 0; i < cycles && !stopFlag; i++) turnRightOnce(); }
void turnLeft(int cycles)     { stopFlag = false; for (int i = 0; i < cycles && !stopFlag; i++) turnLeftOnce(); }
void runForward(int cycles)   { stopFlag = false; for (int i = 0; i < cycles && !stopFlag; i++) runForwardOnce(); }

// WEB SERVER
WebServer server(HTTP_PORT);

void sendOK(const String& msg = "ok") {
  JsonDocument doc;
  doc["status"] = "ok";
  doc["message"] = msg;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void sendError(int code, const String& msg) {
  JsonDocument doc;
  doc["status"] = "error";
  doc["message"] = msg;
  String out;
  serializeJson(doc, out);
  server.send(code, "application/json", out);
}

void handleRoot() {
  JsonDocument doc;
  doc["robot"]      = "Rocky";
  doc["model"]      = "Quadropod-Demining";
  doc["version"]    = "1.0";
  doc["ip"]         = WiFi.localIP().toString();
  doc["uptime_s"]   = millis() / 1000;
  doc["free_heap"]  = ESP.getFreeHeap();
  doc["walkStand"]  = walkStand;
  doc["walkLift"]   = walkLift;
  doc["walkStride"] = walkStride;

  JsonArray cmds = doc["commands"].to<JsonArray>();
  cmds.add("/walk");  cmds.add("/back");
  cmds.add("/left");  cmds.add("/right");
  cmds.add("/run");   cmds.add("/stand");
  cmds.add("/rest");  cmds.add("/stop");
  cmds.add("/tune");  cmds.add("/cmd");

  String out;
  serializeJsonPretty(doc, out);
  server.send(200, "application/json", out);
}

int parseCycles(int defaultVal = 2) {
  if (server.hasArg("cycles")) {
    int c = server.arg("cycles").toInt();
    if (c > 0 && c <= 100) return c;
  }
  if (server.hasArg("plain")) {
    JsonDocument doc;
    if (!deserializeJson(doc, server.arg("plain")) && doc["cycles"].is<int>()) {
      int c = doc["cycles"].as<int>();
      if (c > 0 && c <= 100) return c;
    }
  }
  return defaultVal;
}

void handleWalk()  { setLED(COLOR_WALK); int c = parseCycles(4); walkForward(c);  setLED(COLOR_READY); sendOK("walked " + String(c)); }
void handleBack()  { setLED(COLOR_WALK); int c = parseCycles(4); walkBackward(c); setLED(COLOR_READY); sendOK("walked back " + String(c)); }
void handleLeft()  { setLED(COLOR_WALK); int c = parseCycles(3); turnLeft(c);     setLED(COLOR_READY); sendOK("turned left " + String(c)); }
void handleRight() { setLED(COLOR_WALK); int c = parseCycles(3); turnRight(c);    setLED(COLOR_READY); sendOK("turned right " + String(c)); }
void handleRun()   { setLED(COLOR_WALK); int c = parseCycles(6); runForward(c);   setLED(COLOR_READY); sendOK("ran " + String(c)); }
void handleStand() { setLED(COLOR_BUSY); poseStand(); setLED(COLOR_READY); sendOK("standing"); }
void handleRest()  { setLED(COLOR_BUSY); poseRest();  setLED(COLOR_READY); sendOK("resting"); }
void handleStop()  { stopFlag = true; setLED(COLOR_READY); sendOK("stop"); }

void handleTune() {
  if (!server.hasArg("plain")) { sendError(400, "JSON body required"); return; }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) { sendError(400, "invalid JSON"); return; }

  if (doc["stride"].is<int>())  { int v = doc["stride"].as<int>();  if (v >= 5 && v <= 50) walkStride = v; }
  if (doc["lift"].is<int>())    { int v = doc["lift"].as<int>();    if (v >= 95 && v <= 140) walkLift = v; }
  if (doc["stand"].is<int>())   { int v = doc["stand"].as<int>();   if (v >= 70 && v <= 110) walkStand = v; }

  JsonDocument out;
  out["status"] = "ok";
  out["walkStride"] = walkStride;
  out["walkLift"]   = walkLift;
  out["walkStand"]  = walkStand;
  String body;
  serializeJson(out, body);
  server.send(200, "application/json", body);
}

// Universal command: POST /cmd {"action":"walk","cycles":4}
// Designed for AI companion integration.
void handleCmd() {
  if (!server.hasArg("plain")) { sendError(400, "JSON body required"); return; }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) { sendError(400, "invalid JSON"); return; }

  String action = doc["action"] | "";
  int cycles = doc["cycles"] | 0;

  setLED(COLOR_BUSY);
  String result;

  if (action == "walk" || action == "walk_forward" || action == "forward") {
    if (cycles == 0) cycles = 4;
    setLED(COLOR_WALK); walkForward(cycles);
    result = "walked " + String(cycles);
  } else if (action == "back" || action == "walk_backward" || action == "backward") {
    if (cycles == 0) cycles = 4;
    setLED(COLOR_WALK); walkBackward(cycles);
    result = "walked back " + String(cycles);
  } else if (action == "left" || action == "turn_left") {
    if (cycles == 0) cycles = 3;
    setLED(COLOR_WALK); turnLeft(cycles);
    result = "turned left " + String(cycles);
  } else if (action == "right" || action == "turn_right") {
    if (cycles == 0) cycles = 3;
    setLED(COLOR_WALK); turnRight(cycles);
    result = "turned right " + String(cycles);
  } else if (action == "run" || action == "run_forward") {
    if (cycles == 0) cycles = 6;
    setLED(COLOR_WALK); runForward(cycles);
    result = "ran " + String(cycles);
  } else if (action == "stand") {
    poseStand();
    result = "standing";
  } else if (action == "rest" || action == "sit") {
    poseRest();
    result = "resting";
  } else if (action == "stop") {
    stopFlag = true;
    result = "stop";
  } else {
    setLED(COLOR_READY);
    sendError(400, "unknown action: " + action);
    return;
  }

  setLED(COLOR_READY);
  sendOK(result);
}

void handleNotFound() { sendError(404, "not found: " + server.uri()); }

// SETUP
void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println();
  Serial.println("═══════════════════════════════════════════");
  Serial.println(" ROCKY — Quadropod Demining Robot");
  Serial.println(" Firmware v1.0");
  Serial.println("═══════════════════════════════════════════");

  // Status LED
  statusLED.begin();
  statusLED.setBrightness(50);
  setLED(COLOR_BOOTING);

  // Servos
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2);
  ESP32PWM::allocateTimer(3);

  for (int i = 0; i < 8; i++) {
    servos[i].setPeriodHertz(50);
    servos[i].attach(servoPins[i], 500, 2400);
    servos[i].write(90);
    Serial.print("  Servo "); Serial.print(i);
    Serial.print(" -> GPIO ");  Serial.println(servoPins[i]);
    delay(40);
  }
  Serial.println("[OK] All servos centered (90 degrees)");

  // 3-second pause so user can place the robot on the floor
  Serial.println("\nRobot is calibrating... Place on the floor (3 seconds)");
  delay(3000);

  // WiFi
  Serial.print("[..] Connecting to WiFi: "); Serial.println(WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  unsigned long t = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t < 20000) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("[OK] IP: "); Serial.println(WiFi.localIP());
    setLED(COLOR_READY);
  } else {
    Serial.println("[ERR] WiFi not connected — running offline (Serial only)");
    setLED(COLOR_NO_WIFI);
  }

  // HTTP routes
  server.on("/",       HTTP_GET,  handleRoot);
  server.on("/walk",   HTTP_POST, handleWalk);
  server.on("/back",   HTTP_POST, handleBack);
  server.on("/left",   HTTP_POST, handleLeft);
  server.on("/right",  HTTP_POST, handleRight);
  server.on("/run",    HTTP_POST, handleRun);
  server.on("/stand",  HTTP_POST, handleStand);
  server.on("/rest",   HTTP_POST, handleRest);
  server.on("/stop",   HTTP_POST, handleStop);
  server.on("/tune",   HTTP_POST, handleTune);
  server.on("/cmd",    HTTP_POST, handleCmd);
  server.onNotFound(handleNotFound);
  server.begin();

  Serial.println("\nSerial commands: w/s/a/d/e (walk/back/left/right/run), t (stand), r (rest), i (IP)");
  Serial.println();
}

// LOOP
void loop() {
  server.handleClient();

  // Serial fallback control
  if (Serial.available()) {
    char c = Serial.read();
    switch (c) {
      case 'w': walkForward(4);  break;
      case 's': walkBackward(4); break;
      case 'a': turnLeft(3);     break;
      case 'd': turnRight(3);    break;
      case 'e': runForward(6);   break;
      case 't': poseStand();     break;
      case 'r': poseRest();      break;
      case 'i': Serial.print("IP: "); Serial.println(WiFi.localIP()); break;
    }
  }

  // Periodic WiFi check / reconnect
  static unsigned long lastWifiCheck = 0;
  if (millis() - lastWifiCheck > 5000) {
    lastWifiCheck = millis();
    if (WiFi.status() != WL_CONNECTED) {
      WiFi.reconnect();
    }
  }
}
