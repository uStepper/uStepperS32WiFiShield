# Architecture — unified WiFi GUI and RS485 gateway

## Goals

1. One ESP32-C3 firmware serves the browser interface **and** bridges Modbus RTU to RS485.
2. The GUI and an external RS485 master never issue conflicting motor commands.
3. Smooth live targets and deterministic replay do not depend on WiFi or browser timing.
4. One binary: the web UI is embedded; settings and recordings survive OTA.
5. The existing S32 register map and ESPHome integration keep working.

## Hardware links

| Link | ESP32-C3 pins | Parameters | Role |
|---|---|---|---|
| S32 local link | GPIO20 RX / GPIO21 TX (UART0 remapped) | 500 kbaud, 8N1, slave ID 1 | ESP32 is sole Modbus master; S32 is slave |
| RS485 fieldbus | GPIO5 RX / GPIO6 TX / GPIO4 DE (UART1) | 9600–115200 baud, unit 1–247 | ESP32 is Modbus RTU slave |
| USB | USB-C native USB Serial/JTAG | 115200 console | logs, factory flashing |
| WiFi | ESP32-C3 2.4 GHz | AP + optional STA | browser UI, REST, WebSocket |

There is no byte-level forwarding between RS485 and the S32. Both sides are decoded Modbus transactions and the ESP32 is the only master on the S32 link. That is what makes concurrent access safe.

## Tasks and data flow

```text
Browser (embedded SPA)
   │ REST /api/*  +  WebSocket :81 (20 Hz status, 20 Hz stream)
   ▼
WebServer / WebSocketsServer
   │  commands, auth, OTA
   ▼
App scheduler (single loop) ─────────────── recording (20 Hz actual position)
   │  one Modbus master request at a time        │
   │  status cache + ownership/lease             ├─ playback feeder (look-ahead)
   ▼                                             └─ LittleFS jobs
S32 link (500 kbaud)  ◄──── compact blocks, stream, trajectory ────┐
                                                                   │
External RS485 master ──► RS485 slave handler ── proxy reads/writes┘
```

Key properties:

- **Single owner of the S32 UART.** The scheduler polls compact blocks (`0..7`, `70..78`, `110..118` at 50 ms; configuration and torque telemetry at 250 ms) and serialises all writes. HTTP handlers and the RS485 slave call the same `s32::Client`; they cannot interleave a transaction because the application is single-threaded and every call blocks until the Modbus reply or timeout.
- **Telemetry cache.** The UI consumes the scheduler's decoded `s32::State`. RS485 reads are forwarded to the S32 so the external master sees live values and write-after-read consistency; the local cache only feeds the UI.
- **Ownership.** Motion owners are `none`, `gui`, `playback` and `rs485`.
  - A GUI stream or replay sets its owner while active.
  - An external motion write is allowed only when no GUI stream/replay owns motion and the GUI is not inside a manual command; it then takes a 1.5 s lease (kept while the motor is moving).
  - GUI manual commands wait while an RS485 lease is active and the shaft is moving.
  - Stop/hold (register 23, brake mode 3) is accepted from any source and clears ownership, live stream and trajectory state.
  - Read requests are never blocked by ownership.
- **Stream watchdog.** A GUI stream writes registers `100..104` with a sequence heartbeat every 50 ms. If no heartbeat arrives for 300 ms (configurable 50–5000 ms), the S32 holds the current position (compliant stop, with hard-stop fallback on non-torque firmware) and reports stream status 2. The ESP32 stops sending after 220 ms without a browser update, so a closed tab or lost WebSocket also ends the stream.
- **Trajectory playback.** Recordings remain on the ESP32. Before playback the ESP32 arms the S32 buffer, writes the expected sample count and interval, preloads 40 samples (2 s at 20 Hz), starts, then feeds more whenever the fill level drops below 96/128. The S32 interpolates between buffered targets at 20 ms update granularity and reports underrun/error/completion. Playback uses relative offsets from the position at start, so it never jumps. Pause freezes the accumulator; resume continues.
- **Inputs.** The S32 debounces four pins and applies local hold/gate actions itself. Edge events increment per-input counters that the ESP32 polls; counter changes drive pause/resume and start/stop of the last job. Input configuration is persisted on the ESP32 and rewritten when the S32 link comes up.
- **Recordings.** Recording samples the S32's actual position at 20 Hz into a RAM buffer (max 2,400 samples), then serialises a versioned JSON document to LittleFS. Uploads are parsed and validated in RAM before being written. Jobs survive OTA and settings reset; factory flashing and "erase everything" remove them.
- **Provisioning.** The AP SSID and hostname derive from the ESP32 factory MAC via `esp_read_mac(ESP_MAC_WIFI_STA)` (not the packed eFuse value, whose byte order differs). Before setup the AP is open and every motion/control endpoint returns an error because `configured=false`. Setup requires a password of 8–63 characters and schedules an AP restart with WPA2. Settings and credentials are stored in NVS (`Preferences`, namespace `ustepper`). The session token is regenerated on every boot and is required for REST (`X-Auth`) and WebSocket (`?token=`).
- **Embedded UI.** `tools/embed_web.py` gzips HTML/CSS/JS and embeds fonts, logo and images as `const` arrays in `generated_web.h`. `WebServer` serves them with `Content-Encoding: gzip`; no LittleFS UI mount is needed. Assets total ~201 KB compressed.
- **Storage layout.** Custom partition table: NVS, OTA data, two 1.5 MiB application slots, a 896 KiB `spiffs` (LittleFS) data partition, and coredump. Application image is ~1.35 MiB, leaving ~160 KiB headroom per slot.
- **OTA.** The browser posts the `.bin` to `/api/ota`; the shield first requires a live S32 link and an acknowledged Stop/Hold (otherwise it refuses without writing), then `Update` writes the inactive slot, the handler reports success, and the device restarts after 900 ms. NVS and the data partition are untouched.
- **Factory flashing.** `uStepperWiFiFlasher.py` invokes esptool in-process with `--chip esp32c3`, writes the full 4 MB image at `0x0`, verifies the hash and resets. A wrong chip is rejected before writing.

## Design choices and trade-offs

| Choice | Reason | Trade-off |
|---|---|---|
| Semantic gateway instead of transparent byte bridge | Allows concurrent GUI and RS485 without bus collisions | An external master can receive `0x06` during GUI motion; no forwarding to third-party devices behind the S32 |
| Proxy RS485 reads instead of serving all from cache | Preserves register-level transparency and read-after-write | External polling consumes S32 link time; compact UI polling leaves ample headroom |
| Extended register block instead of a new protocol | Keeps Modbus RTU, existing map and ESPHome entities intact | Requires rebuilding the S32 sketch with the updated library for stream/replay/IO |
| 2-minute recording cap with JSON | Keeps upload parsing inside ESP32 RAM without streaming parser complexity | Longer motions need editing/concatenation; documented limit |
| 4 MB factory write via flasher | One artifact, predictable clean state | Factory flash erases settings/recordings (OTA does not) |
| Plain credentials in NVS | Required to re-establish WPA2 AP after reboot | Physical flash access exposes the password; device is a local bench product, not a hardened appliance |

## Safety and robustness details

- **Safe start-up.** The supplied S32 sketch calibrates TORQUE mode, zeros the position and leaves torque outputs **freewheeled**. No compliant hold is energised at power-up. The ESP32 setup mode never applies motion settings; it only releases the driver. Spring or Apply force must be selected explicitly, and enabling torque from freewheel preloads the current position (or zero torque) before outputs turn on.
- **Stop semantics.** Stop/Hold is synchronised even on non-TORQUE firmware: it clears operation mode so a legacy speed command cannot resume, re-arms one-shot moves, and aborts active trajectories. A non-zero register 23 or brake mode 3 written over RS485 is always forwarded, clears browser/replay ownership and tells the browser to release its control. Stop/Freewheel handlers return an error if the S32 does not acknowledge, and sequentially clear extended stream/trajectory before freewheeling so no watchdog can re-enable outputs.
- **Latched protection.** Torque fault bits 1, 2 and 8 are only released by Clear torque fault (register 51). `enableOutputs()` refuses to energise while they are latched, and `TorqueController::resume()` no longer clears faults or energises outputs when returning from step/dir to the torque path. `torqueReady` (register 66 bit0) remains visible in open/closed loop on a calibrated sketch so the operator can return to Spring/Force.
- **Setup mode and RS485.** The RS485 gateway ignores all traffic and remains silent while the shield is unconfigured, so an external master cannot move the motor before setup. Motion, freewheel, zero, outputs-enable and clear-fault writes over RS485 are all treated as motion ownership while the GUI/replay is active; only explicit stop/hold is always accepted.
- **OTA safety gate.** Browser OTA requires a responding S32 and a successful Stop/Hold before any flash write; otherwise the update is refused and the running slot stays intact.
- **Legacy limits.** Standard registers 8, 10, 12–15, 17/10 speed and 47/48 torque are bounded on the S32 as well (position ±36000°, speed to configured max, steps ±5,000,000, torque ±100%).
- **Local Hold input.** Action 1 is level-latched: it stops motion immediately on the S32, increments the event counter, rejects new streams/trajectories, and blocks GUI controls until the contact is released. The browser stops sending and requires a fresh press. Active-high inputs use a pull-down; active-low uses a pull-up.
- **Limits on the S32.** Extended targets are validated on every refresh: positions ±36,000°, speed clamped to configured maximum RPM, torque ±100%, trajectory samples ±36,000° and finite; invalid updates reject the stream rather than resending the old value. The ESP32 API applies the same position bound and refuses a relative move while another relative move is still executing; the S32 writes relative angle + mode atomically.
- **Trajectory completion.** Completing or underrunning a trajectory keeps the last target active without a legacy mode-change `stop(HARD)` on non-TORQUE firmware. Playback obeys the RS485 motion lease, rejects Hold inputs and gate conditions, and validates end-inclusive timing (`ceil(duration/50)+1`, at most 2,401 samples).
- **RS485 transmit does not stall motion.** Responses up to 255 bytes are queued into a 400-byte TX ring buffer and DE is released by a baud-based deadline pump, so a 9600-baud reply no longer blocks the loop for ~266 ms. S32 proxy reads remain synchronous and bounded by the 60 ms master timeout. WiFi scans are refused while motion, streaming or recording is active.
- **Settings persistence and validation.** Manual Kp/Kd/Ki values are persisted and restored instead of a stiffness preset. Factory reset stops and freewheels, restores every documented setting default and optionally erases recordings. Input and RS485 unit values are range-checked before narrowing casts; reserved input action bits are rejected.
- **Recording import.** Uploads over 90 kB are rejected before JSON parsing; timestamps must be integers within 0–120,000 ms and positions within ±36,000°. The library list reads only metadata (`durationMs`, `sampleCount`) with a filtered JSON parse, falling back to a full load for older files.

## Known limitations

- Recordings are position paths, not force recordings; replay feel depends on active stiffness/force limits.
- Replay repeat re-arms after completion rather than looping seamlessly inside the buffer.
- The S32 block does not expose physical homing (`moveToEnd`); the GUI offers Set zero rather than a homing sequence.
- Only S32 inputs D0, D1, D7 and D8 are exposed; claims in the manual depend on the S32 board revision keeping these pins available.
- Tracking recovery while torque outputs are off integrates the encoder using the shortest single-turn delta (±180°). Moving the shaft more than half a turn while outputs are off can leave the resumed coordinate off by whole revolutions; use Zero position after such manual handling.
- ESPHome remains a separate binary; the unified firmware has no MQTT/Home Assistant discovery.
- OTA updates the ESP32 only; the S32 is updated through its own USB bootloader.
- Password checking uses a fixed 400 ms delay on wrong password rather than per-source rate limiting; adequate for a local hotspot but not a public network service.
