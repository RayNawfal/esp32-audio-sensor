# ESP32-audio-sensor

A motion-activated audio player built on the ESP32. When the sensor detects movement, it plays audio files from a microSD card through a compact amplifier and speaker.


## Hardware

### Main parts

| Part | Model / specification | Notes |
|---|---|---|
| Board | ESP32-DevKitC V4 (WROOM-32D), CP2102 USB chip | Pin headers already soldered |
| Breadboard | MB-102, 830 points | Add a second one if it feels cramped |
| Motion sensor | HLK-LD2410B with its 1.27 mm connector cable | Alternative: RCWL-0516, which plugs straight into jumper wires. Not the PIR or HC-SR04 |
| Amplifier | MAX98357A | I2S |
| Speaker | 3-inch full-range, 4 Ω, 3–5 W | |
| SD module | Adafruit 4682 | **3.3 V only**, powered from the 3V3 pin |
| SD card | microSD, 4–32 GB | FAT32, from a known brand |
| Status LED | 5 mm, red or yellow | |
| Resistors | 150 Ω (0.25 W) and 220 Ω | For the Green/Blue and Red status LED |
| Capacitor | 100 µF electrolytic | Across the radar’s 5 V and GND |
| Capacitor | 470–1000 µF electrolytic | |

## Wiring diagram

![ESP32 wiring diagram](src/esp32_radar_audio_wiring_v2.svg)

## WiFi setup

Setup network (used only to connect the board to your WiFi):

- Network: `Speaker-Setup`
- Password: `speaker123`

1. Power on the ESP32 and join the setup network.
2. Open http://192.168.4.1 if the setup page doesn't appear.
3. Choose **Configure WiFi**, pick your 2.4 GHz network and enter its password.
4. Reconnect to your home WiFi.

The setup network closes after 3 minutes. Restart the board to reopen it.

## Web control

Open http://speaker.local to change the volume, play the next file, pause, resume or stop.

## Build (PlatformIO)

`platformio.ini` needs the `ld2410`, `ESP32-audioI2S` and `WiFiManager` libraries, plus `board_build.partitions = huge_app.csv`.