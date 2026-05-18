/*
 * ═══════════════════════════════════════════════════════════════════
 *  Servo pinout:
 *    Index │ GPIO │ Joint
 *      0   │  15  │ R1 — Right Front Hip
 *      1   │  16  │ R2 — Right Back Hip
 *      2   │   8  │ L1 — Left Front Hip
 *      3   │   6  │ L2 — Left Back Hip
 *      4   │  18  │ R4 — Right Front Knee
 *      5   │   4  │ R3 — Right Back Knee
 *      6   │   5  │ L3 — Left Front Knee
 *      7   │   7  │ L4 — Left Back Knee
 *
 *  Library: ESP32Servo by Kevin Harrington
 * ═══════════════════════════════════════════════════════════════════
 */

#include <ESP32Servo.h>

Servo servos[8];

// Calibrated servo pins
const int servoPins[8] = {
  15, // 0: Right Front Hip (R1)
  16, // 1: Right Back Hip (R2)
   8, // 2: Left Front Hip (L1)
   6, // 3: Left Back Hip (L2)
  18, // 4: Right Front Knee (R4)
   4, // 5: Right Back Knee (R3)
   5, // 6: Left Front Knee (L3)
   7  // 7: Left Back Knee (L4)
};

// Current and target servo angles for smooth interpolation
int currentPos[8] = {90, 90, 90, 90, 90, 90, 90, 90};
int targetPos[8]  = {90, 90, 90, 90, 90, 90, 90, 90};

// SMOOTH MOVEMENT (LINEAR INTERPOLATION)
void moveSmoothly(int durationMs) {
  int steps = 15;
  int delayPerStep = durationMs / steps;
  float stepSize[8];

  for (int i = 0; i < 8; i++) {
    stepSize[i] = (targetPos[i] - currentPos[i]) / (float)steps;
  }

  for (int s = 1; s <= steps; s++) {
    for (int i = 0; i < 8; i++) {
      int angle = currentPos[i] + (stepSize[i] * s);
      servos[i].write(angle);
    }
    delay(delayPerStep);
  }

  for (int i = 0; i < 8; i++) {
    currentPos[i] = targetPos[i];
  }
}

// SETUP 
void setup() {
  Serial.begin(115200);

  ESP32PWM::allocateTimer(0); ESP32PWM::allocateTimer(1);
  ESP32PWM::allocateTimer(2); ESP32PWM::allocateTimer(3);

  // Start in neutral standing pose
  for (int i = 0; i < 8; i++) {
    servos[i].setPeriodHertz(50);
    servos[i].attach(servoPins[i], 500, 2400);
    servos[i].write(90);
  }

  Serial.println(F("Rocky is calibrating... Place it on the floor."));

  // 3-second pause to place the robot on the ground
  delay(3000);
  Serial.println(F("STARTING INFINITE FORWARD WALK"));
}

// INFINITE FORWARD WALK LOOP 
void loop() {
  // Gait parameters
  int stand  = 90;
  int lift   = 115;
  int stride = 30;

  // Forward direction kinematics
  int fwdR = 90 + stride;
  int bwdR = 90 - stride;
  int fwdL = 90 - stride;
  int bwdL = 90 + stride;

  // Phase 1 - Diagonal A lifts knees AND swings hips forward
  targetPos[6] = lift;
  targetPos[5] = lift;
  targetPos[4] = stand;
  targetPos[7] = stand;

  targetPos[2] = fwdL;
  targetPos[1] = fwdR;
  targetPos[0] = bwdR;
  targetPos[3] = bwdL;
  moveSmoothly(250);

  // Phase 2 - Diagonal A plants knees
  targetPos[6] = stand;
  targetPos[5] = stand;
  moveSmoothly(100);

  // Phase 3 -Diagonal B lifts knees AND swings hips forward
  targetPos[4] = lift;
  targetPos[7] = lift;
  targetPos[6] = stand;
  targetPos[5] = stand;

  targetPos[0] = fwdR;
  targetPos[3] = fwdL;
  targetPos[2] = bwdL;
  targetPos[1] = bwdR;
  moveSmoothly(250);

  // Phase 4 - Diagonal B plants knees
  targetPos[4] = stand;
  targetPos[7] = stand;
  moveSmoothly(100);

  // Loop restarts automatically with Phase 1
}
