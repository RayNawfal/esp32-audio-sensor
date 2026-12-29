#include <Arduino.h>
// ESP32 + HLK-LD2410B over serial: flash 3 times on MOVEMENT only,
// and play a random WAV file from the SD card until it finishes.
// Web control on your local network: http://speaker.local (or the printed IP)
// Libraries: "ld2410" by ncmreynolds
//            "ESP32-audioI2S" by schreibfaul1 (install from GitHub as ZIP)
//            "WiFiManager" by tzapu
//            WiFi, WebServer, ESPmDNS, Preferences come with the ESP32 core

#include <ld2410.h>
#include <SPI.h>
#include <SD.h>
#include <Audio.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFiManager.h>

// ---- WiFi: entered from your phone, not typed here ----
const char* SETUP_AP = "Speaker-setup";   // temporary network for setup
const char* SETUP_PASS = "speaker123";    // at least 8 characters
const char* HOSTNAME = "speaker";         // gives http://speaker.local

const int RADAR_RX_PIN = 16;              // to sensor TX
const int RADAR_TX_PIN = 17;              // to sensor RX
const int LED_PIN = 26;                   // GREEN LED: ready (steady) / flashes on movement

// ---- audio ----
const int BLUE_LED_PIN = 33;              // BLUE LED: audio playing
const int SD_CS = 5;
const int SD_SCK = 18;
const int SD_MISO = 19;
const int SD_MOSI = 23;
const int I2S_BCLK = 27;                  // MAX98357A BCLK
const int I2S_LRC = 21;                   // MAX98357A LRC
const int I2S_DOUT = 32;                  // MAX98357A DIN
const int DEFAULT_VOLUME = 12;            // 0-21, used until changed on the web page
const int MAX_WAV_FILES = 50;

// Tune these by watching the Serial Monitor
const int MAX_DISTANCE = 100;             // cm
const int MIN_ENERGY = 50;                // 0-100

const int FLASH_COUNT = 3;
const unsigned long FLASH_INTERVAL = 250;
const unsigned long RESET_TIME = 5000;    // pause after flashing
const unsigned long PRINT_INTERVAL = 500;
const unsigned long MAX_PAUSE = 60000;    // a forgotten pause is dropped after this

ld2410 radar;
Audio audio;
WebServer server(80);
Preferences prefs;
WiFiManager wm;
unsigned long lastRetry = 0;

String wavFiles[MAX_WAV_FILES];
int wavCount = 0;
int lastWavIndex = -1;
int volume = DEFAULT_VOLUME;
bool paused = false;
unsigned long pauseStart = 0;
bool webStarted = false;

enum State { READY, FLASHING, WAITING };
State state = READY;
unsigned long stateStart = 0;
unsigned long lastPrint = 0;

// ---------------- web page ----------------
const char PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Speaker</title>
<style>
:root{color-scheme:dark}
body{background:#121418;color:#e8eaed;font-family:system-ui,sans-serif;max-width:24rem;margin:auto;padding:1.5rem}
button,input{width:100%;font-size:1.1rem}
button{padding:.9rem;margin-top:.6rem;background:#2a2f38;color:#e8eaed;border:1px solid #4a515e;border-radius:8px}
button:disabled{opacity:.45}
#now{min-height:3em;overflow-wrap:anywhere}
</style></head><body>
<h1>Speaker</h1>
<p id="now" aria-live="polite">Connecting...</p>
<label for="vol">Volume <b id="vv"></b></label>
<input id="vol" type="range" min="0" max="21">
<button id="pp" onclick="send('/pause')">Pause</button>
<button onclick="send('/next')">Play next file</button>
<button onclick="send('/stop')">Stop until next movement</button>
<script>
const $=id=>document.getElementById(id);
let dragging=false;
function show(s){
  let t=s.paused?'Paused: '+s.file:s.playing?'Playing: '+s.file:s.ready?'Ready for movement':'Resetting';
  $('now').textContent=t;
  $('pp').textContent=s.paused?'Resume':'Pause';
  $('pp').disabled=!s.paused&&!s.playing;
  if(!dragging){$('vol').value=s.volume;$('vv').textContent=s.volume;}
}
async function send(url,method='POST'){
  try{show(await (await fetch(url,{method})).json());}
  catch(e){$('now').textContent='Cannot reach the device. Check your WiFi.';}
}
$('vol').oninput=e=>{dragging=true;$('vv').textContent=e.target.value;};
$('vol').onchange=async e=>{await send('/volume?v='+e.target.value);dragging=false;};
async function poll(){await send('/status','GET');setTimeout(poll,2000);}
poll();
</script></body></html>
)HTML";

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

bool playWav(int index) {
  lastWavIndex = index;
  paused = false;
  Serial.print("Playing: ");
  Serial.println(wavFiles[index]);
  return audio.connecttoFS(SD, wavFiles[index].c_str());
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
  return playWav(index);
}

// Hold off the sensor for RESET_TIME (used after web actions)
void startWaiting() {
  state = WAITING;
  stateStart = millis();
  digitalWrite(LED_PIN, LOW);
}

void stopAudio() {
  audio.stopSong();
  paused = false;
  startWaiting();                         // so it doesn't retrigger instantly
}

// ---------------- web handlers ----------------
void sendStatus() {
  String file = lastWavIndex >= 0 ? wavFiles[lastWavIndex].substring(1) : "";
  file.replace("\\", "\\\\");
  file.replace("\"", "\\\"");

  String json = "{\"volume\":" + String(volume) +
                ",\"playing\":" + (audio.isRunning() ? "true" : "false") +
                ",\"paused\":" + (paused ? "true" : "false") +
                ",\"ready\":" + (state == READY ? "true" : "false") +
                ",\"file\":\"" + file + "\"}";
  server.send(200, "application/json", json);
}

void handleVolume() {
  if (server.hasArg("v")) {
    volume = constrain(server.arg("v").toInt(), 0, 21);
    audio.setVolume(volume);
    prefs.putInt("volume", volume);       // remembered after power off
  }
  sendStatus();
}

void handlePause() {
  if (paused || audio.isRunning()) {
    if (audio.pauseResume()) {
      paused = !paused;
      pauseStart = millis();
    }
  }
  sendStatus();
}

// Next file in SD card order, wrapping round at the end
void handleNext() {
  if (wavCount > 0) {
    playWav((lastWavIndex + 1) % wavCount);
    startWaiting();
  }
  sendStatus();
}

void handleStop() {
  stopAudio();
  sendStatus();
}

void setupWeb() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  wm.setHostname(HOSTNAME);
  wm.setConfigPortalBlocking(false);      // motion detection keeps running
  wm.setConnectTimeout(20);
  wm.setSaveConnectTimeout(20);
  wm.setConfigPortalTimeout(180);         // setup network closes after 3 minutes
  // wm.resetSettings();   // TEMPORARY: delete after WiFi setup, then upload again
  wm.autoConnect(SETUP_AP, SETUP_PASS);   // saved network, else opens setup
  WiFi.setSleep(false);                   // faster page response

  server.on("/", HTTP_GET, []() { server.send_P(200, "text/html", PAGE); });
  server.on("/status", HTTP_GET, sendStatus);
  server.on("/volume", HTTP_POST, handleVolume);
  server.on("/pause", HTTP_POST, handlePause);
  server.on("/next", HTTP_POST, handleNext);
  server.on("/stop", HTTP_POST, handleStop);
}

// The setup portal and our page both use port 80, so ours starts afterwards
void serviceWeb() {
  wm.process();
  if (webStarted) {
    server.handleClient();
  }
  if (wm.getConfigPortalActive()) return;

  if (WiFi.status() == WL_CONNECTED) {
    if (!webStarted) {
      webStarted = true;
      server.begin();
      MDNS.begin(HOSTNAME);
      Serial.print("Web control: http://speaker.local or http://");
      Serial.println(WiFi.localIP());
    }
  } else if (millis() - lastRetry >= 30000) {
    lastRetry = millis();                 // e.g. router was still booting
    WiFi.mode(WIFI_STA);
    WiFi.begin();                         // uses the saved network
  }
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
  prefs.begin("radar", false);
  volume = prefs.getInt("volume", DEFAULT_VOLUME);
  audio.setPinout(I2S_BCLK, I2S_LRC, I2S_DOUT);
  audio.setVolume(volume);

  setupWeb();

  digitalWrite(LED_PIN, HIGH);            // green on = ready to detect
}

void loop() {
  audio.loop();                           // must run as often as possible
  serviceWeb();
  digitalWrite(BLUE_LED_PIN, audio.isRunning() ? HIGH : LOW);

  radar.read();
  unsigned long now = millis();

  if (paused && now - pauseStart >= MAX_PAUSE) {
    stopAudio();
  }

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

  now = millis();                         // stopAudio() may have reset stateStart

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
  } else if (now - stateStart >= RESET_TIME && !audio.isRunning() && !paused) {
    // back to ready only after the pause AND the audio has finished
    state = READY;
    digitalWrite(LED_PIN, HIGH);
    Serial.println("Ready");
  }
}
