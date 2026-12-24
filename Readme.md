# uStepper S32 WiFi Shield — software 2.0

Firmware for the **ESP32-C3 WiFi Shield** on a **uStepper S32**:

- one local browser interface for motion, compliant control, teach/replay, inputs and settings;
- one transparent **Modbus RTU slave on RS485** exposing the S32 register map;
- one ESP32 binary containing the GUI, API, Modbus gateway and storage (no filesystem upload);
- a factory flasher, browser OTA, and a backwards-compatible **S32 extended register block**.

The ESPHome / Home Assistant configuration remains a separate build. See [firmware/ustepper_wifi](firmware/ustepper_wifi) for the combined build and [examples/ESPHome](examples/ESPHome) for the smart-home build.

## Quick start

1. Put the shield on the uStepper S32 and power the S32. The S32 must run a Modbus RTU sketch on Serial2 (D4/D5) at **500 kbaud**, slave ID 1 — for example `uStepperS32code/examples/03_Applications/ModbusSlaveCompliantPosition`.
2. On first boot join the open hotspot `uStepper-XXXXXX` (the suffix is the last three bytes of the ESP32 MAC) and open <http://192.168.4.1>.
3. Name the device and choose a password (8–63 characters). The hotspot restarts with WPA2 using that password; rejoin it and log in.
4. Choose **Hold position**, **Spring to position**, **Turn continuously** or **Apply force**. The supplied S32 sketch boots de-energised in freewheel; no torque is applied until Spring or Force is selected. Start with the default Gentle stiffness and 20% spring force.

The hotspot and mDNS name (`ustepper-xxxxxx.local`) are unique per shield. An optional 2.4 GHz home network can be added under Settings; the local hotspot stays available.

## Deliverables

| Path | What it is |
|---|---|
| `dist/firmware/uStepperWiFi-2.0.0-factory.bin` | Complete 4 MB factory image, flash at `0x0` |
| `dist/firmware/uStepperWiFi-2.0.0-ota.bin` | Application image for browser OTA |
| `dist/firmware/manifest.json` | Version, sizes and SHA-256 |
| `tools/flasher/uStepperWiFiFlasher.py` | Factory flasher (GUI and CLI) |
| `docs/manual/uStepper_S32_WiFi_Software_Manual.pdf` | 12-page software manual |
| `docs/product-sheets/original-style/` | Original-style product sheet, source and PDF |
| `docs/product-sheets/redesign/` | 2026 design-system product sheet, source and PDF |
| `docs/architecture.md` | Firmware architecture, ownership and data flow |
| `docs/register-map.md` | Extended S32 register block (70–127) |
| `docs/web-api.md` | Browser REST and WebSocket API |
| `docs/recording-format.md` | `.json` teach recording format |
| `docs/testing.md` | Test results and bench evidence |
| `docs/flashing.md` | Build, factory flash, OTA and recovery |
| `docs/release-notes-2.0.0.md` | Changes since the three-example layout |

The matching deliverables are also copied to the product folder at `D:\Onedrive\Stuff\Projekter\uStepper\S-line\Accessories\Shields\WiFi\wifi32c3`.

## Firmware behaviour in brief

- **Control:** Hold position, Spring to position (compliant TORQUE), Turn continuously, Apply force. Live position targets are streamed at 20 Hz; speed and force are hold-to-run. S32 watchdog holds the last position if the stream disappears.
- **Record & replay:** up to 2 minutes / 2,400 samples at 20 Hz, stored as named JSON motions in LittleFS. Replay is buffered on the S32 (128-sample FIFO, 2-second prefill), starts from the current position as offsets, supports 0.5×–2×, pause/resume and repeat.
- **Triggers:** four S32 pins D0, D1, D7, D8 with active-low contact-to-GND wiring, debounce and actions: local hold, pause/resume replay, start/stop replay, or run-only-while-closed gate.
- **RS485 bridge:** Modbus RTU slave, unit ID 1–247, 9600–115200 baud, function codes 03/06/16, registers 0–127. External motion writes return exception `0x06` while the GUI stream or replay owns motion; reads and stop/hold pass. Local S32 link is 500 kbaud.
- **Storage and update:** embedded web UI (gzip, 200 KB), settings and recordings in a separate `spiffs` data partition, two 1.5 MiB OTA application slots.
- **Security:** open hotspot only before setup with motor commands refused; WPA2/admin password afterwards; per-boot session token for REST/WebSocket; setup and login endpoints rate-limit wrong passwords by a short delay.

## Build

Requirements: `arduino-cli` with `esp32:esp32` 3.2.0 or compatible, ArduinoJson 7, WebSockets 2.6+, Python 3, Chrome/Edge for documents.

```powershell
python tools/build_firmware.py
```

The build embeds `firmware/ustepper_wifi/web` into `src/generated_web.h`, compiles for `esp32c3` with custom OTA partitions, and writes the factory/OTA images and manifest to `dist/firmware`. There is no filesystem image.

S32 library with the extended block: `D:\Onedrive\Dokumenter\GitHub\uStepperS32code` on branch `feature/compliancesupport`. Compile a Modbus sketch against that folder (for example with `arduino-cli compile --library <path-to-uStepperS32code>`).

## Test

```powershell
# Host-side UI tests with a realistic mock (no network switch, no hardware)
cd tools/ui-tests
npm install
node test-ui.mjs

# S32 profile/stream/trajectory/inputs over USB Modbus (COM4, free motor)
python tools/bench/test_s32_profile.py --port COM4

# Device tests: wrapper joins the shield hotspot, runs the child, restores home WiFi
python tools/bench/with_device_net.py --ssid uStepper-F64DF4 --password <password> -- python tools/bench/test_device_web.py
python tools/bench/with_device_net.py --ssid uStepper-F64DF4 --password <password> -- python tools/bench/test_rs485.py
python tools/ui-tests/device-smoke.mjs   # run through the wrapper
```

See [docs/testing.md](docs/testing.md) for what passed, what could not be completed on the bench, and the raw results.

## Repository layout

```text
firmware/ustepper_wifi/       unified ESP32-C3 firmware + web UI
firmware/rs485_test_master/   second-shield RS485 master used by the bench tests
tools/build_firmware.py       embed UI + compile + factory/OTA artifacts
tools/flasher/                product-specific factory flasher
tools/bench/                  bench scripts and network wrapper
tools/ui-tests/               mock server + Playwright UI tests
tools/embed_web.py            web asset compressor (gzip into a C++ header)
docs/                         manual, product sheets, architecture and test report
examples/                     legacy examples and ESPHome configuration
```
