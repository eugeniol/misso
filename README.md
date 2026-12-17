# misso

A 4-voice polyphonic MIDI synth on an ESP32-C3, built with [Mozzi 2](https://sensorium.github.io/Mozzi/),
played from an Arturia MiniLab 3.

**Web page:** https://eugeniol.github.io/misso/ (build sheet: layout, schematics, parts, build order)
and the [config app](https://eugeniol.github.io/misso/config.html) for knob assignments and presets.

## What it does

- 2 oscillators per voice (sine / triangle / saw / square), each with its own resonant low-pass filter
- ADSR, filter envelope, velocity brightness, key tracking, LFO (5 shapes), vibrato, glide, poly / mono / legato
- Tape-style echo with tempo sync (MIDI clock or tap)
- 808-style synthesized drum kit on MIDI channel 10 (General MIDI note map)
- Up to 16 presets (Hofner bass, electric piano, Wurlitzer, organ, Mellotron flute, ...), saved on the board
- 128x64 I2C OLED showing the control you move and a status screen
- Every control assignment and preset lives in JSON files in `data/`, no code changes needed

## Hardware

| Part | Pins |
|---|---|
| ESP32-C3 SuperMini | |
| PCM5102A I2S DAC | BCK GPIO5, LCK GPIO6, DIN GPIO7, SCK to GND, VIN 5 V |
| MIDI in: TRS jack -> 6N137 optocoupler | GPIO20 (UART1 RX) |
| OLED SSD1306 / SH1106, I2C 0x3C | SDA GPIO0, SCL GPIO1 |
| Amp (HW-104 / PAM8403) + speaker | from the DAC's L/R through 10 kΩ; the DAC's jack is the line out |

No DAC? The firmware can still put PWM audio on GPIO4 instead (build with `-DAUDIO_I2S=0`;
it needs an RC low-pass, about 220 Ω and 100 nF, then a DC-blocking capacitor before the amp).
The build sheet covers the DAC build only.

USB keyboards work too: `midi_bridge.py` forwards MIDI from the computer over USB serial.

## Build and flash

Arduino core `esp32:esp32@4.0.0`, library Mozzi 2, U8g2, ArduinoJson.

```sh
FQBN=esp32:esp32:esp32c3:CDCOnBoot=cdc
arduino-cli compile --fqbn $FQBN --build-path build .
# PWM audio instead of the DAC:
#   arduino-cli compile --fqbn $FQBN --build-path build --build-property "compiler.cpp.extra_flags=-DAUDIO_I2S=0" .
arduino-cli upload -p /dev/cu.usbmodemXXXX --fqbn $FQBN --input-dir build .

python3 check_data.py   # check data/*.json against the firmware
./upload_fs.sh          # write data/ to the board's flash (keeps your saved sounds)
```

## Files

| | |
|---|---|
| `misso.ino` | the synth: voices, filters, envelopes, LFO, echo, MIDI, display |
| `i2s_out.h` | output to the PCM5102A with the ESP-IDF `i2s_std` driver |
| `drums.h` | the 808-style kit |
| `params.h`, `conf.h`, `surface.h` | parameters, presets and settings, control surface |
| `data/` | `surface.json` (MiniLab mapping), `presets.json`, `conf.json`, `available.json` (catalog of everything assignable) |
| `web/` | config app (Preact + Vite, builds to one HTML file) |
| `midi_bridge.py`, `knobs.py` | USB MIDI bridge and live dashboard |
| `board.html` | build sheet (the source of `docs/index.html`) |
| `docs/` | GitHub Pages site |
