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
register map and recording format. It has full-text search and a dark mode.

| I want to. | Read |
|---|---|
| Flash the shield and make the first move | [Flashing](https://ustepper.com/docs/usteppers32wifi/html/getting-started/flashing.html) &middot; [Getting started](https://ustepper.com/docs/usteppers32wifi/html/getting-started/index.html) &middot; [First motion](https://ustepper.com/docs/usteppers32wifi/html/getting-started/first-motion.html) |
| Use the shield with Home Assistant (single firmware) | [Home Assistant integration](https://ustepper.com/docs/usteppers32wifi/html/getting-started/ha-integration.html) |
| Understand loop, motion and brake modes and homing | [Control modes](https://ustepper.com/docs/usteppers32wifi/html/concepts/control-modes.html) &middot; [Safety & limits](https://ustepper.com/docs/usteppers32wifi/html/concepts/safety.html) |
| Record a path and replay it | [Teach & replay](https://ustepper.com/docs/usteppers32wifi/html/concepts/recording-and-replay.html) &middot; [Record & replay guide](https://ustepper.com/docs/usteppers32wifi/html/guides/record-and-replay.html) |
| Wire a switch to D0/D1/D7/D8 | [Inputs & triggers](https://ustepper.com/docs/usteppers32wifi/html/concepts/inputs.html) &middot; [Configure inputs](https://ustepper.com/docs/usteppers32wifi/html/guides/configure-inputs.html) |
| Connect a Modbus master over RS485 | [RS485 gateway](https://ustepper.com/docs/usteppers32wifi/html/concepts/rs485-gateway.html) &middot; [Modbus over RS485](https://ustepper.com/docs/usteppers32wifi/html/guides/rs485.html) &middot; [Register map](https://ustepper.com/docs/usteppers32wifi/html/reference/register-map.html) |
| Use the REST/WebSocket API | [Web API & WebSocket](https://ustepper.com/docs/usteppers32wifi/html/reference/web-api.html) |
| Tune limits and gains | [Tuning & diagnostics](https://ustepper.com/docs/usteppers32wifi/html/guides/tuning.html) &middot; [Settings & defaults](https://ustepper.com/docs/usteppers32wifi/html/reference/defaults.html) |
| Update the shield over WiFi | [Update over WiFi](https://ustepper.com/docs/usteppers32wifi/html/guides/ota.html) |
| Fix a problem | [Troubleshooting](https://ustepper.com/docs/usteppers32wifi/html/troubleshooting.html) |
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
5. **Make a move.** Choose **Loop mode**, **Motion mode** and **Brake mode**.
   The options match the S32 register map and Home Assistant integration:
   Open loop, Closed loop, Compliant, Direct torque; Absolute Angle, Speed,
   Relative Angle; Freewheel, Cool brake, Hard brake, Compliant stop. The
   supplied S32 sketch boots de-energised in Freewheel. Select Compliant or
   Direct torque to energise the torque controller, starting with the default
   Gentle stiffness and 20% spring force.

An optional 2.4 GHz home network can be added under Settings; the local hotspot
and the unique mDNS name (`ustepper-xxxxxx.local`) stay available.

## Prebuilt release files

Everything needed to flash a shield is in `dist/`:

| File | What it is |
|---|---|
| `dist/uStepperWiFiFlasher.exe` | Windows GUI/CLI factory flasher. Bundles the factory image and esptool. |
| `dist/firmware/uStepperWiFi-2.0.0-factory.bin` | Complete 4 MB factory image for flashing at `0x0` (also usable with Espressif Flash Download Tool). |
| `dist/firmware/uStepperWiFi-2.0.0-ota.bin` | Application image for the browser OTA update (Settings -> Update over WiFi). |
| `dist/firmware/manifest.json` | Version, sizes and SHA-256 checksums of the release images. |

Command-line use of the flasher:

```powershell
dist\uStepperWiFiFlasher.exe --port COM28 --yes
```

If the port does not answer: hold **BOOT**, press and release **RESET**, release
**BOOT**, then retry. Factory flashing replaces settings and saved motions; a
browser OTA update keeps them.

Home Assistant uses the **same unified firmware** through the custom
integration [uStepper/ha-usteppers32wifi](https://github.com/uStepper/ha-usteppers32wifi)
(join the shield to your home WiFi and add the integration by host and admin
password). See the
[Home Assistant integration page](https://ustepper.com/docs/usteppers32wifi/html/getting-started/ha-integration.html)
for details.

The legacy `examples/` folder and ESPHome build are not part of this feature
branch; they remain available in git history on `main`.

## Firmware behaviour in brief

- **Control:** consistent Loop mode (Open loop, Closed loop, Compliant, Direct
  torque), Motion mode (Absolute Angle, Speed, Relative Angle) and Brake mode
  (Freewheel, Cool brake, Hard brake, Compliant stop). The spring-return speed
  lever scales linearly from reverse to forward and stops on release. Angle
  targets and relative moves use separate controls. Hard brake uses the Run
  current. Stop applies the selected brake mode. StallGuard homing uses the
  direction, velocity, threshold and timeout settings and restores the previous
  loop mode afterwards.
- **Record & replay:** up to 2 minutes / 2,400 samples at 20 Hz, stored as named
  JSON motions in LittleFS. Replay is buffered on the S32 (128-sample FIFO,
  2-second prefill), starts from the current position as offsets, supports
  0.5x-2x, pause/resume and repeat.
- **Triggers:** four S32 pins D0, D1, D7, D8 with active-low contact-to-GND
  wiring, debounce and actions: local hold, pause/resume replay, start/stop
  replay, or run-only-while-closed gate.
- **RS485 bridge:** Modbus RTU slave, unit ID 1-247, 9600-115200 baud, function
  codes 03/06/16, registers 0-127. External motion writes return exception
  `0x06` while the GUI stream, replay, homing or an active manual command owns
  motion. Reads, Stop and homing abort pass. Local S32 link is 500 kbaud.
  An accepted RS485 motion write takes a 1.5 s lease (kept while the shaft
  moves); GUI and Home Assistant manual commands wait for it. Stop always wins
  from any source and releases browser live control. The GUI, Home Assistant
  and RS485 master are last-writer-wins within these ownership rules; no source
  reserves the motor permanently.
- **Telemetry and handover:** **Moving** follows real shaft displacement,
  significant filtered velocity, active motion or a clearly non-zero compliant
  target error with dwell, ignoring tiny compliant-hold corrections; **Velocity**
  uses a low-pass filter and hysteresis zero band. The GUI or Home Assistant
  status therefore stays on Compliant at 0 RPM while holding. A mode/target/Stop
  command from Home Assistant stops a running browser stream and tells the
  browser to release its hold; losing the WebSocket or hiding the tab also stops
  a stream.
- **Storage and update:** embedded web UI (gzip, ~200 KB), settings and
  recordings in a separate `spiffs` data partition, two 1.5 MiB OTA application
  slots.
- **Security:** open hotspot only before setup with motor commands refused;
  WPA2/admin password afterwards; per-boot session token for REST/WebSocket;
  setup and login endpoints rate-limit wrong passwords by a short delay.

## Repository layout

```text
dist/                           prebuilt flasher, factory/OTA firmware and manifest
firmware/ustepper_wifi/         unified ESP32-C3 firmware source
firmware/ustepper_wifi/web/     embedded web UI source and assets
firmware/ustepper_wifi/tools/   firmware and web-asset build scripts
flasher/                        Windows factory flasher source and build script
```

The firmware can be rebuilt from source with
`python firmware\ustepper_wifi\tools\build_firmware.py` (see
`firmware/ustepper_wifi/README.md`); the flasher build is described in
`flasher/README.md`. Manual sources are maintained outside this repository.
