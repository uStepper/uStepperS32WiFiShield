# uStepper S32 WiFi Shield

The uStepper S32 WiFi Shield (ESP32-C3) adds a local browser interface and a
transparent RS485 Modbus RTU gateway to the uStepper S32 in one embedded
firmware (version 2.0.0). The browser UI, teach/replay engine, local S32
inputs, RS485 bridge, factory flasher and S32 extended register profile are
covered by the manual.

**[uStepper S32 WiFi Shield Manual](https://ustepper.com/docs/usteppers32wifi/html/index.html)** &middot;
[Getting started](https://ustepper.com/docs/usteppers32wifi/html/getting-started/index.html) &middot;
[First motion](https://ustepper.com/docs/usteppers32wifi/html/getting-started/first-motion.html) &middot;
[Modbus register map](https://ustepper.com/docs/usteppers32wifi/html/reference/register-map.html) &middot;
[Web API](https://ustepper.com/docs/usteppers32wifi/html/reference/web-api.html)

## Documentation

The [uStepper S32 WiFi Shield Manual](https://ustepper.com/docs/usteppers32wifi/html/index.html)
is the single home for concepts, how-to guides, the web API, the Modbus
register map, recording format and test report. It has full-text search and a
dark mode.

| I want to. | Read |
|---|---|
| Install the firmware and make the first move | [Getting started](https://ustepper.com/docs/usteppers32wifi/html/getting-started/index.html) &middot; [First motion](https://ustepper.com/docs/usteppers32wifi/html/getting-started/first-motion.html) |
| Flash over USB or recover a shield | [Flash firmware](https://ustepper.com/docs/usteppers32wifi/html/getting-started/flashing.html) |
| Rebuild the firmware and web UI | [Build from source](https://ustepper.com/docs/usteppers32wifi/html/getting-started/build.html) |
| Understand the four motion cards and Stop/Hold | [Control modes](https://ustepper.com/docs/usteppers32wifi/html/concepts/control-modes.html) &middot; [Safety & limits](https://ustepper.com/docs/usteppers32wifi/html/concepts/safety.html) |
| Record a path and replay it | [Teach & replay](https://ustepper.com/docs/usteppers32wifi/html/concepts/recording-and-replay.html) &middot; [Record & replay guide](https://ustepper.com/docs/usteppers32wifi/html/guides/record-and-replay.html) |
| Wire a switch to D0/D1/D7/D8 | [Inputs & triggers](https://ustepper.com/docs/usteppers32wifi/html/concepts/inputs.html) &middot; [Configure inputs](https://ustepper.com/docs/usteppers32wifi/html/guides/configure-inputs.html) |
| Connect a Modbus master over RS485 | [RS485 gateway](https://ustepper.com/docs/usteppers32wifi/html/concepts/rs485-gateway.html) &middot; [Modbus over RS485](https://ustepper.com/docs/usteppers32wifi/html/guides/rs485.html) &middot; [Register map](https://ustepper.com/docs/usteppers32wifi/html/reference/register-map.html) |
| Use the REST/WebSocket API | [Web API & WebSocket](https://ustepper.com/docs/usteppers32wifi/html/reference/web-api.html) |
| Tune limits and gains | [Tuning & diagnostics](https://ustepper.com/docs/usteppers32wifi/html/guides/tuning.html) &middot; [Settings & defaults](https://ustepper.com/docs/usteppers32wifi/html/reference/defaults.html) |
| Update the shield over WiFi | [Update over WiFi](https://ustepper.com/docs/usteppers32wifi/html/guides/ota.html) |
| Fix a problem | [Troubleshooting](https://ustepper.com/docs/usteppers32wifi/html/troubleshooting.html) &middot; [Test report](https://ustepper.com/docs/usteppers32wifi/html/reference/testing.html) |
| See what changed in 2.0.0 | [Release notes](https://ustepper.com/docs/usteppers32wifi/html/releases.html) |

The manual is a static website built from MkDocs sources in the product folder
(`wifi32c3/manual`, built to `wifi32c3/site`). The product folder also holds the
web UI source (`webdata`), product sheets, screenshots and generated documents;
they are deliberately not part of this repository.

## Quick start

1. Put the shield on the uStepper S32 and power the S32. The S32 must run a
   Modbus RTU sketch on Serial2 (D4/D5) at **500 kbaud**, slave ID 1 - for
   example `uStepperS32code/examples/03_Applications/ModbusSlaveCompliantPosition`.
2. On first boot join the open hotspot `uStepper-XXXXXX` (the suffix is the
   last three bytes of the ESP32 MAC) and open <http://192.168.4.1>.
3. Name the device and choose a password (8-63 characters). The hotspot
   restarts with WPA2 using that password; rejoin it and log in.
4. Choose **Hold position**, **Spring to position**, **Turn continuously** or
   **Apply force**. The supplied S32 sketch boots de-energised in freewheel; no
   torque is applied until Spring or Force is selected. Start with the default
   Gentle stiffness and 20% spring force.

The hotspot and mDNS name (`ustepper-xxxxxx.local`) are unique per shield. An
optional 2.4 GHz home network can be added under Settings; the local hotspot
stays available.

## Deliverables

| Path | What it is |
|---|---|
| `dist/firmware/uStepperWiFi-2.0.0-factory.bin` | Complete 4 MB factory image, flash at `0x0` (build artifact, not checked in) |
| `dist/firmware/uStepperWiFi-2.0.0-ota.bin` | Application image for browser OTA (build artifact, not checked in) |
| `dist/firmware/manifest.json` | Version, sizes and SHA-256 of the release images |
| `tools/flasher/uStepperWiFiFlasher.py` | Factory flasher (GUI and CLI) |
| `firmware/ustepper_wifi/` | Unified ESP32-C3 firmware and embedded web UI header |
| `firmware/rs485_test_master/` | Second-shield RS485 master used by the bench tests |
| `examples/ESPHome/ustepper.yaml` | Separate ESPHome / Home Assistant build |
| `examples/WiFiGUI/`, `examples/uartbridge/` | Legacy 1.x examples kept for reference |

The binaries are built locally with `tools/build_firmware.py`; the flasher
executable is built with `tools/flasher/build.ps1`. Copies of the release
artifacts live in the product folder under `wifi32c3/firmware/2.0.0` and
`wifi32c3/flasher/2.0.0`.

## Firmware behaviour in brief

- **Control:** Hold position, Spring to position (compliant TORQUE), Turn
  continuously, Apply force. Live position targets are streamed at 20 Hz; speed
  and force are hold-to-run. S32 watchdog holds the last position if the stream
  disappears.
- **Record & replay:** up to 2 minutes / 2,400 samples at 20 Hz, stored as named
  JSON motions in LittleFS. Replay is buffered on the S32 (128-sample FIFO,
  2-second prefill), starts from the current position as offsets, supports
  0.5x-2x, pause/resume and repeat.
- **Triggers:** four S32 pins D0, D1, D7, D8 with active-low contact-to-GND
  wiring, debounce and actions: local hold, pause/resume replay, start/stop
  replay, or run-only-while-closed gate.
- **RS485 bridge:** Modbus RTU slave, unit ID 1-247, 9600-115200 baud, function
  codes 03/06/16, registers 0-127. External motion writes return exception
  `0x06` while the GUI stream or replay owns motion; reads and stop/hold pass.
  Local S32 link is 500 kbaud.
- **Storage and update:** embedded web UI (gzip, ~200 KB), settings and
  recordings in a separate `spiffs` data partition, two 1.5 MiB OTA application
  slots.
- **Security:** open hotspot only before setup with motor commands refused;
  WPA2/admin password afterwards; per-boot session token for REST/WebSocket;
  setup and login endpoints rate-limit wrong passwords by a short delay.

## Repository layout

```text
firmware/ustepper_wifi/       unified ESP32-C3 firmware (embedded web UI header in src/)
firmware/rs485_test_master/   second-shield RS485 master used by the bench tests
tools/build_firmware.py       embed UI + compile + factory/OTA artifacts
tools/embed_web.py            web asset compressor (gzip into a C++ header)
tools/flasher/                product-specific factory flasher
tools/bench/                  bench scripts and network wrapper
tools/ui-tests/               mock server + Playwright UI tests
examples/                     legacy examples and ESPHome configuration
dist/firmware/manifest.json   release image metadata
```

## Build

Requirements: `arduino-cli` with `esp32:esp32` 3.2.0 or compatible, ArduinoJson
7, WebSockets 2.6+, Python 3.

```powershell
python tools/build_firmware.py
```

The build embeds the web UI source from `wifi32c3/webdata` (or the `--web`
path) into `firmware/ustepper_wifi/src/generated_web.h`, compiles for `esp32c3`
with custom OTA partitions, and writes the factory/OTA images and manifest to
`dist/firmware`. There is no filesystem image.

S32 library with the extended block: `D:\Onedrive\Dokumenter\GitHub\uStepperS32code`
on branch `feature/compliancesupport`. Compile a Modbus sketch against that
folder (for example with
`arduino-cli compile --library <path-to-uStepperS32code>`).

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
python tools/bench/with_device_net.py --ssid uStepper-F64DF4 --password <password> -- node tools/ui-tests/device-smoke.mjs
```

See the [Test report](https://ustepper.com/docs/usteppers32wifi/html/reference/testing.html)
for what passed, what could not be completed on the bench, and the raw results.
