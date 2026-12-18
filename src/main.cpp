#include <Arduino.h>
// ESP32 + HLK-LD2410B over serial: flash 3 times on MOVEMENT only,
// and play a random WAV file from the SD card until it finishes.
// Libraries: "ld2410" by ncmreynolds
//            "ESP32-audioI2S" by schreibfaul1 (install from GitHub as ZIP)

#include <ld2410.h>
#include <SPI.h>
#include <SD.h>
#include <Audio.h>

const int RADAR_RX_PIN = 16;              // to sensor TX
const int RADAR_TX_PIN = 17;              // to sensor RX
const int LED_PIN = 26;                   // GREEN LED: ready (steady) / flashes on movement

// ---- added for audio ----
const int BLUE_LED_PIN = 33;              // BLUE LED: audio playing
const int SD_CS = 5;
const int SD_SCK = 18;
const int SD_MISO = 19;
const int SD_MOSI = 23;
const int I2S_BCLK = 27;                  // MAX98357A BCLK
const int I2S_LRC = 21;                   // MAX98357A LRC
const int I2S_DOUT = 32;                  // MAX98357A DIN
const int AUDIO_VOLUME = 12;              // 0-21, raise slowly
const int MAX_WAV_FILES = 50;
// -------------------------

// Tune these by watching the Serial Monitor
const int MAX_DISTANCE = 100;             // cm
const int MIN_ENERGY = 50;                // 0-100

const int FLASH_COUNT = 3;
const unsigned long FLASH_INTERVAL = 250;
const unsigned long RESET_TIME = 5000;    // pause after flashing
const unsigned long PRINT_INTERVAL = 500;

ld2410 radar;
Audio audio;

String wavFiles[MAX_WAV_FILES];
int wavCount = 0;
int lastWavIndex = -1;

enum State { READY, FLASHING, WAITING };
State state = READY;
unsigned long stateStart = 0;
unsigned long lastPrint = 0;

// Collect every .wav in the SD root (ignores hidden files like ._name.wav)
void scanWavFiles() {
  wavCount = 0;
  File root = SD.open("/");
  if (!root) {
    Serial.println("Cannot open SD root");
    return;
  }
  File f = root.openNextFile();
  while (f && wavCount < MAX_WAV_FILES) {
    String name = f.name();
    String base = name.substring(name.lastIndexOf('/') + 1);
    String lower = base;
    lower.toLowerCase();
    if (!f.isDirectory() && !base.startsWith(".") && lower.endsWith(".wav")) {
      wavFiles[wavCount++] = "/" + base;
    }
    f.close();
    f = root.openNextFile();
  }
  root.close();
  Serial.print("WAV files found: ");
  Serial.println(wavCount);
}

// Pick a random file, never the same one twice in a row (when there are 2+)
bool playRandomWav() {
  if (wavCount == 0) {
    Serial.println("No WAV files to play");
    return false;
  }
  int index;
  do {
    index = random(wavCount);
  } while (wavCount > 1 && index == lastWavIndex);
  lastWavIndex = index;

  Serial.print("Playing: ");
  Serial.println(wavFiles[index]);
  return audio.connecttoFS(SD, wavFiles[index].c_str());
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, LOW);
  pinMode(BLUE_LED_PIN, OUTPUT);
  digitalWrite(BLUE_LED_PIN, LOW);
  randomSeed(esp_random());

  Serial1.begin(256000, SERIAL_8N1, RADAR_RX_PIN, RADAR_TX_PIN);
  delay(500);

  if (radar.begin(Serial1)) {
    Serial.println("Sensor connected. Ready");
  } else {
    Serial.println("Sensor not responding: check TX, RX and power");
  }

  // Audio: SD card on the VSPI pins, amplifier on I2S
  SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  if (SD.begin(SD_CS, SPI, 16000000)) {
    scanWavFiles();
  } else {
    Serial.println("SD card failed: check wiring, 3V3 power and FAT32 format");
  }
  audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
  audio.setVolume(AUDIO_VOLUME);

  digitalWrite(LED_PIN, HIGH);            // green on = ready to detect
}

void loop() {
  audio.loop();                           // must run as often as possible
  digitalWrite(BLUE_LED_PIN, audio.isRunning() ? HIGH : LOW);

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
      playRandomWav();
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
  } else if (now - stateStart >= RESET_TIME && !audio.isRunning()) {
    // back to ready only after the pause AND the audio has finished
    state = READY;
    digitalWrite(LED_PIN, HIGH);
    Serial.println("Ready");
  }
}