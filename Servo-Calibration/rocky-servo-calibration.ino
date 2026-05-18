#include <ESP32Servo.h>

// PINOUT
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

const char* servoNames[8] = {
  "R1 (Right Front Hip)",
  "R2 (Right Back Hip)",
  "L1 (Left Front Hip)",
  "L2 (Left Back Hip)",
  "R4 (Right Front Knee)",
  "R3 (Right Back Knee)",
  "L3 (Left Front Knee)",
  "L4 (Left Back Knee)"
};

// Per-servo trim corrections from 90 degrees (range -45 to +45)
int servoTrim[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };

// Currently selected servo for calibration
int selectedServo = 0;

// HELPERS
int clampAngle(int a) {
  if (a < 0)   return 0;
  if (a > 180) return 180;
  return a;
}

void applyServo(int idx) {
  int angle = clampAngle(90 + servoTrim[idx]);
  servos[idx].write(angle);
}

void applyAllServos() {
  for (int i = 0; i < 8; i++) applyServo(i);
}

void printSelection() {
  Serial.println();
  Serial.print("Selected: servo ");
  Serial.print(selectedServo);
  Serial.print(" - ");
  Serial.print(servoNames[selectedServo]);
  Serial.print(" (GPIO ");
  Serial.print(servoPins[selectedServo]);
  Serial.println(")");
  Serial.print("  Current trim: ");
  Serial.print(servoTrim[selectedServo] > 0 ? "+" : "");
  Serial.print(servoTrim[selectedServo]);
  Serial.print(" deg -> actual angle: ");
  Serial.print(clampAngle(90 + servoTrim[selectedServo]));
  Serial.println(" deg");
}

void printTrimArray() {
  Serial.println();
  Serial.println("--- CURRENT TRIM VALUES ---");
  for (int i = 0; i < 8; i++) {
    Serial.print("  [");
    Serial.print(i);
    Serial.print("] ");
    Serial.print(servoNames[i]);
    Serial.print("  trim=");
    if (servoTrim[i] >= 0) Serial.print("+");
    Serial.print(servoTrim[i]);
    Serial.print(" deg -> ");
    Serial.print(clampAngle(90 + servoTrim[i]));
    Serial.println(" deg");
  }
  Serial.println("---------------------------");
}

void printCodeToCopy() {
  Serial.println();
  Serial.println("=================================================");
  Serial.println(" COPY THIS LINE INTO YOUR FIRMWARE:");
  Serial.println("=================================================");
  Serial.println();
  Serial.print("int servoTrim[8] = { ");
  for (int i = 0; i < 8; i++) {
    Serial.print(servoTrim[i]);
    if (i < 7) Serial.print(", ");
  }
  Serial.println(" };");
  Serial.println();
  Serial.println("=================================================");
  Serial.println();
}

void adjustTrim(int delta) {
  int newTrim = servoTrim[selectedServo] + delta;
  if (newTrim > 45)  newTrim = 45;
  if (newTrim < -45) newTrim = -45;
  servoTrim[selectedServo] = newTrim;
  applyServo(selectedServo);

  Serial.print("  Servo ");
  Serial.print(selectedServo);
  Serial.print(" trim = ");
  if (newTrim > 0) Serial.print("+");
  Serial.print(newTrim);
  Serial.print(" deg  (actual angle: ");
  Serial.print(clampAngle(90 + newTrim));
  Serial.println(" deg)");
}

void resetAll() {
  for (int i = 0; i < 8; i++) servoTrim[i] = 0;
  applyAllServos();
  Serial.println();
  Serial.println("All trims reset to 0. Servos at clean 90 deg.");
}

void printHelp() {
  Serial.println();
  Serial.println("--- CALIBRATION COMMANDS ---");
  Serial.println("  0..7  -> select servo for calibration");
  Serial.println("  ]     -> +1 deg on selected servo");
  Serial.println("  [     -> -1 deg on selected servo");
  Serial.println("  }     -> +5 deg (coarse)");
  Serial.println("  {     -> -5 deg (coarse)");
  Serial.println();
  Serial.println("  p     -> print current trim values");
  Serial.println("  s     -> print ready-to-copy code line");
  Serial.println("  r     -> reset all trims to 0");
  Serial.println("  h     -> show this help");
  Serial.println("  c     -> center ALL servos to 90 (ignore trim)");
  Serial.println("  a     -> apply all trims (normal mode)");
  Serial.println("----------------------------");
}

void centerAll() {
  for (int i = 0; i < 8; i++) servos[i].write(90);
  Serial.println();
  Serial.println("All servos at clean 90 deg (no trim).");
  Serial.println("Useful for mounting horns. Press 'a' to restore trims.");
}

// SETUP
void setup() {
  Serial.begin(115200);
  delay(500);

  Serial.println();
  Serial.println("===========================================");
  Serial.println(" ROCKY — Servo Calibration");
  Serial.println("===========================================");

  // Allocate hardware PWM timers
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2);
  ESP32PWM::allocateTimer(3);

  // Attach servos
  for (int i = 0; i < 8; i++) {
    servos[i].setPeriodHertz(50);
    servos[i].attach(servoPins[i], 500, 2400);
    servos[i].write(90);
    Serial.print("  Servo ");
    Serial.print(i);
    Serial.print(" -> GPIO ");
    Serial.print(servoPins[i]);
    Serial.print(" (");
    Serial.print(servoNames[i]);
    Serial.println(")");
    delay(50);
  }

  Serial.println();
  Serial.println("[OK] All servos at clean 90 deg (physical neutral)");
  Serial.println();
  Serial.println("CALIBRATION WORKFLOW:");
  Serial.println("  1. Remove all servo horns (servos hold 90 deg)");
  Serial.println("  2. Mount horns so legs stand level");
  Serial.println("  3. If anything is still off, fine-tune via Serial");
  Serial.println("  4. Press 's' to save the trim array");

  printHelp();
  printSelection();
}

// LOOP
void loop() {
  if (!Serial.available()) return;

  char c = Serial.read();

  // Select servo by number
  if (c >= '0' && c <= '7') {
    selectedServo = c - '0';
    printSelection();
    return;
  }

  switch (c) {
    case ']': adjustTrim(+1);   break;
    case '[': adjustTrim(-1);   break;
    case '}': adjustTrim(+5);   break;
    case '{': adjustTrim(-5);   break;
    case 'p': printTrimArray(); break;
    case 's': printCodeToCopy();break;
    case 'r': resetAll();       break;
    case 'h': printHelp();      break;
    case 'c': centerAll();      break;
    case 'a': applyAllServos();
              Serial.println("Trims applied to all servos.");
              break;
    case '\r':
    case '\n':
      break;
    default:
      break;
  }
}
