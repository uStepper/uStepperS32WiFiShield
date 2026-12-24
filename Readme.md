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
| Flash the shield and make the first move | [Flashing](https://ustepper.com/docs/usteppers32wifi/html/getting-started/flashing.html) &middot; [Getting started](https://ustepper.com/docs/usteppers32wifi/html/getting-started/index.html) &middot; [First motion](https://ustepper.com/docs/usteppers32wifi/html/getting-started/first-motion.html) |
| Use the shield with Home Assistant (single firmware) | [Home Assistant integration](https://ustepper.com/docs/usteppers32wifi/html/getting-started/ha-integration.html) |
| Use the separate ESPHome / Home Assistant build | [ESPHome / Home Assistant](https://ustepper.com/docs/usteppers32wifi/html/getting-started/esphome.html) |
| Understand the four motion cards and Stop/Hold | [Control modes](https://ustepper.com/docs/usteppers32wifi/html/concepts/control-modes.html) &middot; [Safety & limits](https://ustepper.com/docs/usteppers32wifi/html/concepts/safety.html) |
| Record a path and replay it | [Teach & replay](https://ustepper.com/docs/usteppers32wifi/html/concepts/recording-and-replay.html) &middot; [Record & replay guide](https://ustepper.com/docs/usteppers32wifi/html/guides/record-and-replay.html) |
| Wire a switch to D0/D1/D7/D8 | [Inputs & triggers](https://ustepper.com/docs/usteppers32wifi/html/concepts/inputs.html) &middot; [Configure inputs](https://ustepper.com/docs/usteppers32wifi/html/guides/configure-inputs.html) |
| Connect a Modbus master over RS485 | [RS485 gateway](https://ustepper.com/docs/usteppers32wifi/html/concepts/rs485-gateway.html) &middot; [Modbus over RS485](https://ustepper.com/docs/usteppers32wifi/html/guides/rs485.html) &middot; [Register map](https://ustepper.com/docs/usteppers32wifi/html/reference/register-map.html) |
| Use the REST/WebSocket API | [Web API & WebSocket](https://ustepper.com/docs/usteppers32wifi/html/reference/web-api.html) |
| Tune limits and gains | [Tuning & diagnostics](https://ustepper.com/docs/usteppers32wifi/html/guides/tuning.html) &middot; [Settings & defaults](https://ustepper.com/docs/usteppers32wifi/html/reference/defaults.html) |
| Update the shield over WiFi | [Update over WiFi](https://ustepper.com/docs/usteppers32wifi/html/guides/ota.html) |
| Fix a problem | [Troubleshooting](https://ustepper.com/docs/usteppers32wifi/html/troubleshooting.html) &middot; [Test report](https://ustepper.com/docs/usteppers32wifi/html/reference/testing.html) |
| See what changed in 2.0.0 | [Release notes](https://ustepper.com/docs/usteppers32wifi/html/releases.html) |

## Quick start

1. **Flash the shield** (new shield, or to reset it to factory defaults).
   Download `dist/uStepperWiFiFlasher.exe`, connect the shield over USB-C,
   choose its COM port and press **Flash firmware**. The flasher is a Windows
   executable; no Python or other tools need to be installed.
2. **Run a Modbus RTU sketch on the S32.** Put the shield on the uStepper S32
   and power the S32. The S32 must run a Modbus RTU sketch on Serial2 (D4/D5)
   at **500 kbaud**, slave ID 1 - for example
   `uStepperS32code/examples/03_Applications/ModbusSlaveCompliantPosition`.
3. **Connect to the shield.** On first boot join the open hotspot
   `uStepper-XXXXXX` (the suffix is the last three bytes of the ESP32 MAC) and
   open <http://192.168.4.1>.
4. **Name it and choose a password** (8-63 characters). The hotspot restarts
   with WPA2 using that password; rejoin it and log in.
5. **Make a move.** Choose **Hold position**, **Spring to position**, **Turn
   continuously** or **Apply force**. The supplied S32 sketch boots de-energised
   in freewheel; no torque is applied until Spring or Force is selected. Start
   with the default Gentle stiffness and 20% spring force.

An optional 2.4 GHz home network can be added under Settings; the local hotspot
and the unique mDNS name (`ustepper-xxxxxx.local`) stay available.

## Prebuilt release files

Everything needed to flash a shield is in `dist/`:

| File | What it is |
|---|---|
| `dist/uStepperWiFiFlasher.exe` | Windows GUI/CLI factory flasher. Bundles the factory image and esptool. |
| `dist/firmware/uStepperWiFi-2.0.0-factory.bin` | Complete 4 MB factory image for flashing at `0x0` (also usable with Espressif Flash Download Tool). |
| `dist/firmware/uStepperWiFi-2.0.0-ota.bin` | Application image for the browser OTA update (Settings -> Update over WiFi). |
| `dist/firmware/uStepperWiFi-2.0.0-esphome.bin` | Prebuilt separate ESPHome / Home Assistant image (flash at `0x0`; do not mix with the unified firmware). |
| `dist/firmware/ustepper.yaml` | ESPHome configuration for Home Assistant (also in `examples/ESPHome/ustepper.yaml`). |
| `dist/firmware/manifest.json` | Version, sizes and SHA-256 checksums of the release images. |

Command-line use of the flasher:

```powershell
dist\uStepperWiFiFlasher.exe --port COM28 --yes
```

If the port does not answer: hold **BOOT**, press and release **RESET**, release
**BOOT**, then retry. Factory flashing replaces settings and saved motions; a
browser OTA update keeps them.

Home Assistant can use the **same unified firmware** through the separate
custom integration [uStepper/ha-usteppers32wifi](https://github.com/uStepper/ha-usteppers32wifi)
(join the shield to your home WiFi and add the integration by host and admin
password). The ESPHome build remains available separately as `ustepper.yaml`
and `uStepperWiFi-2.0.0-esphome.bin`; see the
[Home Assistant integration page](https://ustepper.com/docs/usteppers32wifi/html/getting-started/ha-integration.html)
and the
[ESPHome / Home Assistant page](https://ustepper.com/docs/usteppers32wifi/html/getting-started/esphome.html)
for details.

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
dist/                          prebuilt flasher, factory/OTA firmware and manifest
firmware/ustepper_wifi/        unified ESP32-C3 firmware source (embedded web UI header in src/)
examples/ESPHome/             separate ESPHome / Home Assistant config and prebuilt image
examples/WiFiGUI/              legacy 1.x WiFi GUI example
examples/uartbridge/           legacy 1.x UART bridge example
```

The web UI source, manual sources and test/build work files are maintained
outside this repository; the build and bench tools are not required for normal
use of the shield.
