# uStepper S32 WiFi Shield firmware 2.0.0

This folder contains the complete ESP32-C3 firmware source used to build
`dist/firmware/uStepperWiFi-2.0.0-factory.bin` and
`dist/firmware/uStepperWiFi-2.0.0-ota.bin`.

| Path | Contents |
|---|---|
| `ustepper_wifi.ino`, `partitions.csv`, `src/` | ESP32-C3 Arduino sketch and firmware sources |
| `web/` | Web UI source (`index.html`, `styles.css`, `app.js`, fonts, logos) |
| `tools/build_firmware.py` | Embeds the web UI, compiles the sketch and writes factory/OTA images + `manifest.json` |
| `tools/embed_web.py` | Gzip-compresses web assets into `src/generated_web.h` |

## Build

Requirements: `arduino-cli` with `esp32:esp32` 3.2.0 (or compatible),
ArduinoJson 7, WebSockets 2.6+, Python 3.

```powershell
python firmware\ustepper_wifi\tools\build_firmware.py
```

The build writes the factory image, OTA image and `manifest.json` to
`dist\firmware` (or pass `--output <folder>`). It uses `web` as the web UI
source and regenerates `src/generated_web.h`.
