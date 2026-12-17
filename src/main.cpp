#include <Arduino.h>
// ESP32 + HLK-LD2410C over serial: flash 3 times on MOVEMENT only
// Library: "ld2410" by ncmreynolds

#include <ld2410.h>

const int RADAR_RX_PIN = 16;              // to sensor TX
const int RADAR_TX_PIN = 17;              // to sensor RX
const int LED_PIN = 26;

// Tune these by watching the Serial Monitor
const int MAX_DISTANCE = 100;             // cm
const int MIN_ENERGY = 50;                // 0-100

const int FLASH_COUNT = 3;
const unsigned long FLASH_INTERVAL = 250;
const unsigned long RESET_TIME = 5000;    // pause after flashing
const unsigned long PRINT_INTERVAL = 500;

ld2410 radar;

enum State { READY, FLASHING, WAITING };
State state = READY;
unsigned long stateStart = 0;
unsigned long lastPrint = 0;

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);

  Serial1.begin(256000, SERIAL_8N1, RADAR_RX_PIN, RADAR_TX_PIN);
  delay(500);

  if (radar.begin(Serial1)) {
    Serial.println("Sensor connected. Ready");
  } else {
    Serial.println("Sensor not responding: check TX, RX and power");
  }
}

void loop() {
  radar.read();
  unsigned long now = millis();

  bool connected = radar.isConnected();
  bool moving = connected && radar.movingTargetDetected();
  int distance = moving ? radar.movingTargetDistance() : 0;
  int energy = moving ? radar.movingTargetEnergy() : 0;

  if (now - lastPrint >= PRINT_INTERVAL) {
    lastPrint = now;
    if (!connected) {
      Serial.println("No data from sensor");
    } else {
      Serial.print("Moving: ");
      if (moving) {
        Serial.print(distance);
        Serial.print(" cm, energy ");
        Serial.print(energy);
      } else {
        Serial.print("none");
      }
      Serial.print(" | Still: ");
      Serial.print(radar.stationaryTargetDetected() ? "yes (ignored)" : "no");
      Serial.println(state == READY ? " | ready" : " | busy");
    }
  }

  if (state == READY) {
    if (moving && distance <= MAX_DISTANCE && energy >= MIN_ENERGY) {
      Serial.println("Movement detected");
      state = FLASHING;
      stateStart = now;
    }
  } else if (state == FLASHING) {
    unsigned long step = (now - stateStart) / FLASH_INTERVAL;
    if (step < FLASH_COUNT * 2) {
      digitalWrite(LED_PIN, step % 2 == 0 ? HIGH : LOW);
    } else {
      digitalWrite(LED_PIN, LOW);
      state = WAITING;
      stateStart = now;
    }
  } else if (now - stateStart >= RESET_TIME) {
    state = READY;
    Serial.println("Ready");
  }
}