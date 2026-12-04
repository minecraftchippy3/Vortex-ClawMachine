// ==========================================
// 1. CLAW / LINEAR ACTUATOR (TB6612FNG)
// ==========================================
const int PWMA = 23;       // Speed control (PWM)
const int AIN1 = 22;       // Direction pin 1
const int AIN2 = 21;       // Direction pin 2
const int BUTTON_PIN = 12; // Connect button between GPIO 12 and GND

// Actuator Timing Settings
const unsigned long FULL_STROKE_MS  = 3000;
const unsigned long EXTEND_TIME_MS  = FULL_STROKE_MS / 3;   // 1/3 extension (open position = 1000 ms)
const unsigned long RETRACT_TIME_MS = EXTEND_TIME_MS + 500; // Retract slightly longer to hit home stop (1500 ms)

// ==========================================
// 2. WINCH / LOWERING MOTOR (28BYJ-48 + ULN2003)
// ==========================================
// Physical pins: IN1=14, IN2=27, IN3=26, IN4=25
const int WINCH_IN1 = 14;
const int WINCH_IN2 = 27;
const int WINCH_IN3 = 26;
const int WINCH_IN4 = 25;

// Winch Settings (Reliable 10 RPM torque, 10 full turns deep)
const int WINCH_STEPS_PER_REV = 2048;
const int WINCH_RPM           = 10;    // Maximum reliable speed for 28BYJ-48
const long WINCH_DROP_STEPS   = 20480; // 10 full turns

// Direction swap: If it raises first instead of lowering, flip these two values (1 and -1)
const int LOWER_DIR = 1;
const int RAISE_DIR = -1;

// Automatically calculates microseconds per step (~2929 us at 10 RPM)
const unsigned long WINCH_STEP_INTERVAL_US = 60000000UL / ((unsigned long)WINCH_STEPS_PER_REV * WINCH_RPM);
unsigned long lastWinchStepTime = 0;
long winchStepsRemaining = 0;
int winchCurrentDir = 0;
int winchPhase = 0;

// Non-blocking State Machine for Full Claw Sequence
enum ClawState {
  CLAW_IDLE,
  CLAW_LOWERING,
  CLAW_CLOSING,
  CLAW_RAISING,
  CLAW_OPENING,
  CLAW_WAIT_RELEASE
};

ClawState clawState = CLAW_IDLE;
unsigned long clawStateStartTime = 0;
unsigned long lastDebounceTime = 0;
const unsigned long DEBOUNCE_DELAY_MS = 50;

// ==========================================
// 3. X/Y STEPPER MOTORS & JOYSTICK
// ==========================================
// Stepper 1 pins (X-Axis: Left/Right)
const int STEP_PIN_1 = 16;
const int DIR_PIN_1  = 4;

// Stepper 2 pins (Y-Axis: Up/Down)
// Note: Consider moving from 0 & 2 to 17 & 5 if boot issues occur
const int STEP_PIN_2 = 0;
const int DIR_PIN_2  = 2;

// Joystick pins (Assuming switches connect pin to GND when pressed)
const int JOY_UP    = 34; // Needs external 10k pull-up resistor to 3.3V
const int JOY_DOWN  = 35; // Needs external 10k pull-up resistor to 3.3V
const int JOY_LEFT  = 32;
const int JOY_RIGHT = 33;

// Speed & Acceleration Ramp Settings (microseconds between steps - lower = faster)
const unsigned long START_INTERVAL_US = 1600; // Starting speed (safe launch speed)
const unsigned long MIN_INTERVAL_US   = 89;   // Top speed (18x faster)
const unsigned long RAMP_DURATION_MS  = 400;  // Time to reach full speed (400 ms)

unsigned long currentInterval1 = START_INTERVAL_US;
unsigned long currentInterval2 = START_INTERVAL_US;
unsigned long lastStep1Time    = 0;
unsigned long lastStep2Time    = 0;
unsigned long move1StartTime   = 0;
unsigned long move2StartTime   = 0;
int lastDir1 = 0;
int lastDir2 = 0;

// ==========================================
// ACTUATOR HELPER FUNCTIONS
// ==========================================
void extendActuator(int speed) {
  digitalWrite(AIN1, HIGH);
  digitalWrite(AIN2, LOW);
  analogWrite(PWMA, constrain(speed, 0, 255));
}

void retractActuator(int speed) {
  digitalWrite(AIN1, LOW);
  digitalWrite(AIN2, HIGH);
  analogWrite(PWMA, constrain(speed, 0, 255));
}

void stopActuator() {
  digitalWrite(AIN1, LOW);
  digitalWrite(AIN2, LOW);
  analogWrite(PWMA, 0);
}

// ==========================================
// NON-BLOCKING 28BYJ-48 WINCH HANDLERS
// ==========================================
void releaseWinchCoils() {
  digitalWrite(WINCH_IN1, LOW);
  digitalWrite(WINCH_IN2, LOW);
  digitalWrite(WINCH_IN3, LOW);
  digitalWrite(WINCH_IN4, LOW);
}

void stepWinchPhase(int phase) {
  switch (phase) {
    case 0:
      digitalWrite(WINCH_IN1, HIGH);
      digitalWrite(WINCH_IN2, LOW);
      digitalWrite(WINCH_IN3, HIGH);
      digitalWrite(WINCH_IN4, LOW);
      break;
    case 1:
      digitalWrite(WINCH_IN1, LOW);
      digitalWrite(WINCH_IN2, HIGH);
      digitalWrite(WINCH_IN3, HIGH);
      digitalWrite(WINCH_IN4, LOW);
      break;
    case 2:
      digitalWrite(WINCH_IN1, LOW);
      digitalWrite(WINCH_IN2, HIGH);
      digitalWrite(WINCH_IN3, LOW);
      digitalWrite(WINCH_IN4, HIGH);
      break;
    case 3:
      digitalWrite(WINCH_IN1, HIGH);
      digitalWrite(WINCH_IN2, LOW);
      digitalWrite(WINCH_IN3, LOW);
      digitalWrite(WINCH_IN4, HIGH);
      break;
  }
}

void startWinchMove(long steps, int direction) {
  winchStepsRemaining = steps;
  winchCurrentDir = direction;
  lastWinchStepTime = micros();
}

void updateWinch() {
  if (winchStepsRemaining <= 0) return;

  unsigned long currentMicros = micros();
  if (currentMicros - lastWinchStepTime >= WINCH_STEP_INTERVAL_US) {
    lastWinchStepTime = currentMicros;

    winchPhase = (winchPhase + winchCurrentDir + 4) % 4;
    stepWinchPhase(winchPhase);

    winchStepsRemaining--;
    if (winchStepsRemaining == 0) {
      releaseWinchCoils();
    }
  }
}

// ==========================================
// X/Y STEPPER MOTOR HANDLER (With Speed Ramp)
// ==========================================
void updateSteppers() {
  unsigned long currentMicros = micros();
  unsigned long currentMillis = millis();

  bool moveUp    = (digitalRead(JOY_UP) == LOW);
  bool moveDown  = (digitalRead(JOY_DOWN) == LOW);
  bool moveLeft  = (digitalRead(JOY_LEFT) == LOW);
  bool moveRight = (digitalRead(JOY_RIGHT) == LOW);

  int dir1 = 0;
  if (moveRight && !moveLeft) dir1 = 1;
  else if (moveLeft && !moveRight) dir1 = -1;

  if (dir1 != 0) {
    if (dir1 != lastDir1) {
      move1StartTime = currentMillis;
      currentInterval1 = START_INTERVAL_US;
      lastDir1 = dir1;
    }

    unsigned long elapsed1 = currentMillis - move1StartTime;
    if (elapsed1 < RAMP_DURATION_MS) {
      currentInterval1 = map(elapsed1, 0, RAMP_DURATION_MS, START_INTERVAL_US, MIN_INTERVAL_US);
    } else {
      currentInterval1 = MIN_INTERVAL_US;
    }

    digitalWrite(DIR_PIN_1, (dir1 == 1) ? HIGH : LOW);

    if (currentMicros - lastStep1Time >= currentInterval1) {
      lastStep1Time = currentMicros;
      digitalWrite(STEP_PIN_1, HIGH);
      delayMicroseconds(5);
      digitalWrite(STEP_PIN_1, LOW);
    }
  } else {
    lastDir1 = 0;
    currentInterval1 = START_INTERVAL_US;
  }

  int dir2 = 0;
  if (moveUp && !moveDown) dir2 = 1;
  else if (moveDown && !moveUp) dir2 = -1;

  if (dir2 != 0) {
    if (dir2 != lastDir2) {
      move2StartTime = currentMillis;
      currentInterval2 = START_INTERVAL_US;
      lastDir2 = dir2;
    }

    unsigned long elapsed2 = currentMillis - move2StartTime;
    if (elapsed2 < RAMP_DURATION_MS) {
      currentInterval2 = map(elapsed2, 0, RAMP_DURATION_MS, START_INTERVAL_US, MIN_INTERVAL_US);
    } else {
      currentInterval2 = MIN_INTERVAL_US;
    }

    digitalWrite(DIR_PIN_2, (dir2 == 1) ? HIGH : LOW);

    if (currentMicros - lastStep2Time >= currentInterval2) {
      lastStep2Time = currentMicros;
      digitalWrite(STEP_PIN_2, HIGH);
      delayMicroseconds(5);
      digitalWrite(STEP_PIN_2, LOW);
    }
  } else {
    lastDir2 = 0;
    currentInterval2 = START_INTERVAL_US;
  }
}

// ==========================================
// CLAW SEQUENCE STATE MACHINE HANDLER
// Sequence: Lower -> Close -> Raise -> Open
// ==========================================
void updateClawSequence() {
  unsigned long currentMillis = millis();
  bool buttonPressed = (digitalRead(BUTTON_PIN) == LOW);

  switch (clawState) {
    case CLAW_IDLE:
      if (buttonPressed) {
        if (lastDebounceTime == 0) {
          lastDebounceTime = currentMillis;
        } else if (currentMillis - lastDebounceTime >= DEBOUNCE_DELAY_MS) {
          Serial.println("1. Button pressed! Lowering claw...");
          startWinchMove(WINCH_DROP_STEPS, LOWER_DIR);
          lastDebounceTime = 0;
          clawState = CLAW_LOWERING;
        }
      } else {
        lastDebounceTime = 0;
      }
      break;

    case CLAW_LOWERING:
      if (winchStepsRemaining == 0) {
        Serial.println("2. Reached bottom. Closing claw...");
        retractActuator(255);
        clawStateStartTime = currentMillis;
        clawState = CLAW_CLOSING;
      }
      break;

    case CLAW_CLOSING:
      if (currentMillis - clawStateStartTime >= RETRACT_TIME_MS) {
        stopActuator();
        Serial.println("3. Claw closed! Raising claw back up...");
        startWinchMove(WINCH_DROP_STEPS, RAISE_DIR);
        clawState = CLAW_RAISING;
      }
      break;

    case CLAW_RAISING:
      if (winchStepsRemaining == 0) {
        Serial.println("4. Reached top. Opening claw...");
        extendActuator(255);
        clawStateStartTime = currentMillis;
        clawState = CLAW_OPENING;
      }
      break;

    case CLAW_OPENING:
      if (currentMillis - clawStateStartTime >= EXTEND_TIME_MS) {
        stopActuator();
        Serial.println("5. Claw open! Waiting for button release...");
        clawState = CLAW_WAIT_RELEASE;
      }
      break;

    case CLAW_WAIT_RELEASE:
      if (!buttonPressed) {
        Serial.println("Ready for next grab.");
        clawState = CLAW_IDLE;
      }
      break;
  }
}

// ==========================================
// SETUP & MAIN LOOP
// ==========================================
void setup() {
  Serial.begin(115200);

  pinMode(PWMA, OUTPUT);
  pinMode(AIN1, OUTPUT);
  pinMode(AIN2, OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);

  pinMode(WINCH_IN1, OUTPUT);
  pinMode(WINCH_IN2, OUTPUT);
  pinMode(WINCH_IN3, OUTPUT);
  pinMode(WINCH_IN4, OUTPUT);
  releaseWinchCoils();

  pinMode(STEP_PIN_1, OUTPUT);
  pinMode(DIR_PIN_1, OUTPUT);
  pinMode(STEP_PIN_2, OUTPUT);
  pinMode(DIR_PIN_2, OUTPUT);

  pinMode(JOY_UP, INPUT);
    pinMode(JOY_DOWN, INPUT);
    pinMode(JOY_LEFT, INPUT_PULLUP);
    pinMode(JOY_RIGHT, INPUT_PULLUP);
    stopActuator();
    Serial.println("System Starting...");
    delay(500);
    Serial.println("Homing claw to closed...");
    retractActuator(255);
    delay(FULL_STROKE_MS);
    stopActuator();
    delay(300);
    Serial.println("Opening claw to normal 1/3 extended position...");
    extendActuator(255);
    delay(EXTEND_TIME_MS);
    stopActuator();
    Serial.println("Ready! Joystick and Claw Sequence active.");
    }
  void loop() {
  updateSteppers();
  updateWinch();
  updateClawSequence();
  }
// END OF SKETCH