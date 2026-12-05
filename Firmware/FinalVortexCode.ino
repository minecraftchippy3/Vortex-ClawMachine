
#include <Stepper.h>

// ==========================================
// 1. CLAW / LINEAR ACTUATOR (TB6612FNG)
// ==========================================

const int PWMA = 23;
const int AIN1 = 22;
const int AIN2 = 21;
const int BUTTON_PIN = 12;

// Actuator Timing Settings
const unsigned long FULL_STROKE_MS  = 3000;
const unsigned long EXTEND_TIME_MS  = FULL_STROKE_MS / 3;
const unsigned long RETRACT_TIME_MS = EXTEND_TIME_MS + 500;


// ==========================================
// 2. WINCH / LOWERING MOTOR (28BYJ-48)
// ==========================================

// Pin order matches your working Stepper.h test
// IN1=14, IN3=26, IN2=27, IN4=25

const int WINCH_STEPS_PER_REV = 2048;
const int WINCH_RPM = 12;

// Adjust winch travel distance here
// 2048 steps = approximately 1 revolution
const long WINCH_DROP_STEPS = 10240;

Stepper myStepper(
  WINCH_STEPS_PER_REV,
  14, 26, 27, 25
);

// Reversed directions
const int LOWER_DIR = 1;
const int RAISE_DIR = -1;


// ==========================================
// 3. X/Y STEPPER MOTORS & JOYSTICK
// ==========================================

// Stepper 1 - X Axis
const int STEP_PIN_1 = 16;
const int DIR_PIN_1  = 4;

// Stepper 2 - Y Axis
const int STEP_PIN_2 = 0;
const int DIR_PIN_2  = 2;

// Joystick
const int JOY_UP    = 34;
const int JOY_DOWN  = 35;
const int JOY_LEFT  = 32;
const int JOY_RIGHT = 33;


// ==========================================
// 4. INDEPENDENT STEPPER SPEED SETTINGS
// ==========================================

// STEPPER 1 - X AXIS

const unsigned long STEPPER1_START_INTERVAL_US = 1600;
const unsigned long STEPPER1_MAX_INTERVAL_US   = 250;
const unsigned long STEPPER1_RAMP_DURATION_MS  = 400;


// STEPPER 2 - Y AXIS

const unsigned long STEPPER2_START_INTERVAL_US = 2400;
const unsigned long STEPPER2_MAX_INTERVAL_US   = 100;
const unsigned long STEPPER2_RAMP_DURATION_MS  = 800;


// Current speed intervals
unsigned long currentInterval1 = STEPPER1_START_INTERVAL_US;
unsigned long currentInterval2 = STEPPER2_START_INTERVAL_US;

// Step timing
unsigned long lastStep1Time = 0;
unsigned long lastStep2Time = 0;

// Ramp timing
unsigned long move1StartTime = 0;
unsigned long move2StartTime = 0;

// Direction tracking
int lastDir1 = 0;
int lastDir2 = 0;


// ==========================================
// 5. CLAW SEQUENCE STATE MACHINE
// ==========================================

enum ClawState {
  CLAW_IDLE,
  CLAW_LOWERING,
  CLAW_CLOSING,
  CLAW_RAISING,
  CLAW_HOLDING,
  CLAW_RELEASING,
  CLAW_WAIT_RELEASE
};

ClawState clawState = CLAW_IDLE;

unsigned long clawStateStartTime = 0;
unsigned long lastDebounceTime = 0;

const unsigned long DEBOUNCE_DELAY_MS = 50;


// ==========================================
// 6. ACTUATOR HELPER FUNCTIONS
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
// 7. WINCH HELPER FUNCTION
// ==========================================

void startWinchMove(long steps, int direction) {

  Serial.println("Winch movement started...");

  myStepper.step(steps * direction);

  Serial.println("Winch movement complete.");
}


// ==========================================
// 8. X/Y STEPPER MOTOR HANDLER
// ==========================================

void updateSteppers() {

  unsigned long currentMicros = micros();
  unsigned long currentMillis = millis();

  bool moveUp    = (digitalRead(JOY_UP) == LOW);
  bool moveDown  = (digitalRead(JOY_DOWN) == LOW);
  bool moveLeft  = (digitalRead(JOY_LEFT) == LOW);
  bool moveRight = (digitalRead(JOY_RIGHT) == LOW);


  // ==========================================
  // STEPPER 1 - X AXIS
  // ==========================================

  if (moveLeft || moveRight) {

    int dir1 = moveRight ? 1 : -1;

    if (dir1 != lastDir1) {

      move1StartTime = currentMillis;
      lastDir1 = dir1;
    }

    unsigned long elapsed1 = currentMillis - move1StartTime;

    if (elapsed1 < STEPPER1_RAMP_DURATION_MS) {

      currentInterval1 = map(
        elapsed1,
        0,
        STEPPER1_RAMP_DURATION_MS,
        STEPPER1_START_INTERVAL_US,
        STEPPER1_MAX_INTERVAL_US
      );

    } else {

      currentInterval1 = STEPPER1_MAX_INTERVAL_US;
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
    currentInterval1 = STEPPER1_START_INTERVAL_US;
  }


  // ==========================================
  // STEPPER 2 - Y AXIS
  // ==========================================

  if (moveUp || moveDown) {

    int dir2 = moveUp ? 1 : -1;

    if (dir2 != lastDir2) {

      move2StartTime = currentMillis;
      lastDir2 = dir2;
    }

    unsigned long elapsed2 = currentMillis - move2StartTime;

    if (elapsed2 < STEPPER2_RAMP_DURATION_MS) {

      currentInterval2 = map(
        elapsed2,
        0,
        STEPPER2_RAMP_DURATION_MS,
        STEPPER2_START_INTERVAL_US,
        STEPPER2_MAX_INTERVAL_US
      );

    } else {

      currentInterval2 = STEPPER2_MAX_INTERVAL_US;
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
    currentInterval2 = STEPPER2_START_INTERVAL_US;
  }
}


// ==========================================
// 9. CLAW / WINCH SEQUENCE
//
// FIRST BUTTON PRESS:
// Lower -> Close -> Raise -> HOLD CLOSED
//
// SECOND BUTTON PRESS:
// Open claw -> Release object
// ==========================================

void updateClawSequence() {

  unsigned long currentMillis = millis();

  bool buttonPressed = (digitalRead(BUTTON_PIN) == LOW);

  switch (clawState) {


    // --------------------------------------
    // IDLE - WAIT FOR FIRST BUTTON PRESS
    // --------------------------------------

    case CLAW_IDLE:

      if (buttonPressed) {

        if (lastDebounceTime == 0) {

          lastDebounceTime = currentMillis;

        } else if (
          currentMillis - lastDebounceTime >= DEBOUNCE_DELAY_MS
        ) {

          lastDebounceTime = 0;

          Serial.println("1. Button pressed! Lowering winch...");

          clawState = CLAW_LOWERING;
        }

      } else {

        lastDebounceTime = 0;
      }

      break;


    // --------------------------------------
    // LOWER WINCH
    // --------------------------------------

    case CLAW_LOWERING:

      startWinchMove(WINCH_DROP_STEPS, LOWER_DIR);

      Serial.println("2. Winch lowered. Closing claw...");

      retractActuator(255);

      clawStateStartTime = millis();

      clawState = CLAW_CLOSING;

      break;


    // --------------------------------------
    // CLOSE CLAW
    // --------------------------------------

    case CLAW_CLOSING:

      if (currentMillis - clawStateStartTime >= RETRACT_TIME_MS) {

        stopActuator();

        Serial.println("3. Claw closed. Raising winch...");

        clawState = CLAW_RAISING;
      }

      break;


    // --------------------------------------
    // RAISE WINCH
    // --------------------------------------

    case CLAW_RAISING:

      startWinchMove(WINCH_DROP_STEPS, RAISE_DIR);

      Serial.println("4. Winch raised. Object secured!");

      // IMPORTANT:
      // Do NOT open the claw here.
      // Keep it fully closed to hold the object.

      stopActuator();

      clawState = CLAW_HOLDING;

      break;


    // --------------------------------------
    // HOLD OBJECT
    // --------------------------------------

    case CLAW_HOLDING:

      // Claw remains closed.
      // Wait for second button press.

      if (buttonPressed) {

        if (lastDebounceTime == 0) {

          lastDebounceTime = currentMillis;

        } else if (
          currentMillis - lastDebounceTime >= DEBOUNCE_DELAY_MS
        ) {

          lastDebounceTime = 0;

          Serial.println("5. Second press! Releasing object...");

          extendActuator(255);

          clawStateStartTime = currentMillis;

          clawState = CLAW_RELEASING;
        }

      } else {

        lastDebounceTime = 0;
      }

      break;


    // --------------------------------------
    // OPEN CLAW / RELEASE OBJECT
    // --------------------------------------

    case CLAW_RELEASING:

      if (currentMillis - clawStateStartTime >= EXTEND_TIME_MS) {

        stopActuator();

        Serial.println("6. Object released!");

        clawState = CLAW_WAIT_RELEASE;
      }

      break;


    // --------------------------------------
    // WAIT FOR BUTTON RELEASE
    // --------------------------------------

    case CLAW_WAIT_RELEASE:

      if (!buttonPressed) {

        Serial.println("Ready for next grab.");

        clawState = CLAW_IDLE;
      }

      break;
  }
}


// ==========================================
// 10. SETUP
// ==========================================

void setup() {

  Serial.begin(115200);

  // Actuator
  pinMode(PWMA, OUTPUT);
  pinMode(AIN1, OUTPUT);
  pinMode(AIN2, OUTPUT);

  pinMode(BUTTON_PIN, INPUT_PULLUP);


  // Winch
  myStepper.setSpeed(WINCH_RPM);


  // NEMA 11 Steppers
  pinMode(STEP_PIN_1, OUTPUT);
  pinMode(DIR_PIN_1, OUTPUT);

  pinMode(STEP_PIN_2, OUTPUT);
  pinMode(DIR_PIN_2, OUTPUT);

  digitalWrite(STEP_PIN_1, LOW);
  digitalWrite(STEP_PIN_2, LOW);


  // Joystick
  pinMode(JOY_UP, INPUT);
  pinMode(JOY_DOWN, INPUT);

  pinMode(JOY_LEFT, INPUT_PULLUP);
  pinMode(JOY_RIGHT, INPUT_PULLUP);


  stopActuator();

  Serial.println("System Starting...");

  delay(500);


  // Home claw to closed position
  Serial.println("Homing claw to closed...");

  retractActuator(255);

  delay(FULL_STROKE_MS);

  stopActuator();

  delay(300);


  // Open claw to starting position
  Serial.println("Opening claw to normal 1/3 extended position...");

  extendActuator(255);

  delay(EXTEND_TIME_MS);

  stopActuator();


  Serial.println("Ready! Joystick and Claw Sequence active.");
}


// ==========================================
// 11. MAIN LOOP
// ==========================================

void loop() {

  updateSteppers();

  updateClawSequence();

}

// END OF SKETCH
