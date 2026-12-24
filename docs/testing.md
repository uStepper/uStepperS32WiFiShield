# Test report — firmware 2.0.0

Date: 2026-12-24. Bench: uStepper S32 on COM4, ESP32-C3 WiFi Shield on COM28, second WiFi Shield used as RS485 master on COM71, Windows 11 laptop with a 2.4/5 GHz WiFi adapter. Home network is restored automatically after every hotspot test by `tools/bench/with_device_net.py`.

## Summary

| Area | Result | Evidence |
|---|---|---|
| Web UI behaviour (mock backend, real Chrome) | **Pass** | `tools/ui-tests/test-ui.mjs` — 31 assertions, no browser errors |
| Web UI on the real shield | **Pass** | `device-smoke.mjs` — login, status shape, offline-link banner, identity, no JS errors |
| Hotspot setup, WPA2 switch, auth | **Pass** | `test_device_web.py`, setup and login flows |
| Embedded asset serving, gzip, OTA/non-OTA partition | **Pass** | `test_device_web.py`; boot log on 1.41 MB image |
| RS485 slave framing, CRC, unit ID, enable/disable, exceptions | **Pass** | `test_rs485.py` — 9/9 on the final firmware, including non-blocking TX queue |
| RS485 silent in open setup mode | **Pass** | `test_rs485_setup.py` — valid FC03 for unit 1 timed out while the device was unconfigured; enabled immediately after setup |
| S32 profile 2 register behaviour, live stream, watchdog, stop, buffered trajectory, input | **Pass before review fixes; final rerun blocked** | `test_s32_profile.py` — 24/24 on the pre-review code. Final fixes compile (72,888 bytes), but the motor-moving rerun could not be completed because TORQUE calibration then failed with fault code 2 on this shaft (see safety incident). Not claimed as revalidated on the final S32 code |
| Factory image flash at 0x0, verify, reboot | **Pass** | bundled `dist/uStepperWiFiFlasher.exe --port COM28 --yes`; hash verified, shield returned with open setup hotspot |
| Browser OTA upload, settings + recording persistence | **Pass before final OTA stop-gate; not rerun** | `test_ota.py` passed on the build before the review added the requirement for a live S32 + acknowledged Stop/Hold. On this bench the S32 link is unavailable, so the final gate cannot be exercised here; it compiles and is code-reviewed. The gate refuses upload without touching the running slot; OTA must be rechecked once the UART link is working |
| End-to-end GUI → ESP32 → S32 UART → motor | **Blocked on bench hardware** | Internal S32 UART link did not exchange bytes in minimal tests (see below); motor tests were additionally paused after the vibration incident and TORQUE calibration failure |
| RS485 → S32 successful read/write | **Blocked on bench hardware** | Same internal UART link; exception path and protocol handling passed |

## Bench blocker: internal S32 UART

Observed with minimal sketches independent of the firmware:

- S32 COM4 + ESP32 COM28 both enumerate and flash normally.
- A bare S32 sketch sending `S32HELLO` every 500 ms on Serial2 (115200, D4/D5) produced a reply count on COM4 but no bytes on ESP32 UART0/UART1 configured for GPIO20/21, in either RX/TX orientation.
- A bare ESP32 sketch sending `PINGPING` on GPIO21 (and GPIO20) at 115200 produced `ECHOALIVE count=0` on a bare S32 echo sketch.
- The product schematic labels show D4/D5 on the S32 header as RXD0/TXD0 connected to ESP32 IO20/IO21, matching the firmware pin mapping. The existing ESPHome image also showed repeated Modbus timeouts before reflashing.

This points to the stacked UART connection on this specific bench unit (seating, header pin or assembly), not protocol configuration. To finish the remaining hardware-in-the-loop checks: reseat the shield on both S32 headers or inspect D4/D5 continuity, then run `test_basic.py` (must show `link.ok=true` and `v2=true`) and re-run `test_rs485.py` with the S32 link up. The existing scripts automatically switch from the exception check to the successful-read check when `link.ok` is true.

## Safety incident and final S32 test status

During final bench use the operator reported violent vibration/noise while the S32 was in an active compliant hold. A minimal safe-idle sketch was immediately uploaded to COM4 that calls `stop(FREEWHEELBRAKE)` repeatedly; the motor stopped and was left freewheeled.

The root cause was not conclusively isolated. Contributing design risks were clear and are fixed: the production sketch previously energised a compliant hold at power-up with 40% spring force and response level 3, and mode/output transitions did not always preload the current position or keep latched faults/Stop semantics safe. The final sketch now boots freewheeled with Gentle / 20% defaults, roots the position before re-enabling outputs, refuses re-enable on latched faults, and validates/clamps targets.

After repeated resets during this investigation, TORQUE calibration on this motor then returned fault code 2 (did not settle on opposite sides) on every attempt. That means no further motor-moving tests were performed with the final S32 code. COM4 was left running the safe-idle freewheel sketch; the final production sketch was compiled successfully (72,320 bytes) and is ready to flash once the shaft is free, the mechanism is checked, and calibration succeeds. The existing S32 profile test remains 24/24 on the pre-review code; it was not revalidated end-to-end on the final code.

## S32 profile test — 24/24 (pre-review code)

`python tools/bench/test_s32_profile.py --port COM4` against `uStepperS32code/tools/usb_modbus_bench` (same library code, Modbus RTU on USB CDC at 115200). Motor unloaded/free, small slow motions (±10° at 30 RPM, 20 rev/s², 25% compliance torque).

Checks passed:

- profile version 2, capability bits torque/stream/trajectory/I/O/stream-modes, 300 ms default watchdog;
- torque calibration ready, status bits, loop mode 2 accepted, outputs enabled, max-velocity write applied;
- standard register-8 position move reaches target;
- live stream accepted, moves the shaft, sequence heartbeat refreshes the watchdog, missing heartbeat times out (status 2, control 0) and the shaft holds;
- standard stop command clears an active stream, holds the current position and the reported drift after settling is < 0.8°;
- trajectory arm/total/interval/prebuffer fills to exactly 40 samples (no stale sample after arm); 60-sample cosine path completes with consumed = 60 and underruns = 0, final position within 2.5° after settling;
- input D0 enabled active-high read the internal pull-up as active; disabling cleared the bit. (After review, active-high inputs use a pull-down so an open pin is inactive; the test was updated to assert both open states are inactive but has not been rerun on the final code);
- the test returns the shaft to its starting position.

Two functional defects were found and fixed during this test (additional independent-review fixes are listed in `release-notes-2.0.0.md`):

1. Samples written while the trajectory was already playing were ignored, causing an underrun at sample 41. Enqueueing now accepts armed, playing and paused states.
2. After trajectory completion the legacy TORQUE mode-0 handler re-applied the stale register-8 target and pulled the shaft back to the start. Position applications from the extended engine now keep register 8 coherent. An off-by-one prefill (41 instead of 40) from the old sample-window sequence after arm was also fixed by capturing the current sequence at arm and continuing from it in the feeder.

## RS485 bridge test — 9/9

Second WiFi Shield on COM71 running `firmware/rs485_test_master` (9600 8N1, pins 5/6/DE4), wired A/B/GND to the shield on the S32. With the S32 link down, a valid FC03 returns `01 83 0B` (gateway target failed), proving the frame traversed the RS485 transceiver, slave parser, S32 master path and response CRC. The 9/9 run was repeated on the final firmware after the review fixes, including the queued/timed driver-enable transmit path.

Passed: FC03 error mapping, bad-CRC frame dropped and counted, wrong unit ID ignored, FC06 error mapping, rx/tx counters, unit ID change 1→5 and restore, bridge disable and re-enable.

Not exercised on hardware because of the internal UART blocker: successful forwarded FC03/FC06/FC16 values and the 0x06 slave-busy arbitration path with a live S32. The parsing, motion-register classification and forwarding code are covered by code review and the API/ownership unit-level logic; they should be included in the first HIL run after the UART issue is resolved.

## Device network/HTTP tests

- First-boot open hotspot `uStepper-F64DF4`; setup renamed the device, set WPA2 password and scheduled AP restart; WPA2 association succeeded; wrong password login = 401; correct login = 200.
- Public info exposes the MAC-derived AP name and hostname; `/api/status` without token = 401; status fields match the spec; `/api/jobs` returns `[]` initially.
- `/`, `/app.js`, `/styles.css` served; JS and CSS have `Content-Encoding: gzip` and decode correctly; woff2 font and PNG logo served with correct MIME.
- Real-browser device smoke: login, app shell, real link-offline banner, settings identity and no browser errors.
- Factory flasher test: full 4 MB image written at 0x460800, hash verified, board restarted into open setup; subsequent setup succeeded.
- OTA: before the final safety gate, a 1.4 MB app image upload returned 200; the device restarted and briefly left the Windows WiFi association, so the test re-issued the hotspot association, logged in again and confirmed configuration and imported recording were present. The final firmware now refuses OTA unless the S32 link is live and Stop/Hold is acknowledged; that gate still needs HIL verification on a unit with a working S32 UART.

## UI mock tests

`tools/ui-tests/test-ui.mjs` starts `mock_server.py` (real web assets, REST mock, WebSocket mock on port 81, realistic status) and drives real Chrome headless. It ran 31 assertions with no browser errors. It checks:

- login gate, device name, 20 Hz status, spring mode;
- a real pointer drag on the position slider produces repeated control-1 stream messages, a speed slider drag produces non-zero control-2 and a control-0 release, hold-to-turn buttons send reverse control-2 and stop, force slider sends control-3 and stop;
- relative move, zero, record/stop-and-save with imported name, library update, timeline polyline, upload import, play/pause/resume/stop, trigger input save encoding, tuning submit, network scan + SSID fill, RS485 form, mobile layout without horizontal overflow;
- zero uncaught page errors.

The mock screenshots in `docs/screenshots/` are used in the manual and product sheets; they show the shipped HTML/CSS/JS with simulated telemetry, not real motor data. The real-device smoke screenshot `device-control-offline.png` was captured resulting from the UART blocker.

## Not tested / residual risk

- End-to-end GUI and RS485 forwarding with a responding S32 (internal UART blocker on this bench).
- Final review-fix S32 code with a moving motor: TORQUE calibration fault 2 prevented the rerun; the start-up freewheel, preload-on-enable, latched Hold, non-TORQUE Stop, fault-latch and trajectory-completion fixes are compiled and code-reviewed but need the 25-check profile test repeated once the shaft calibrates cleanly.
- GUI Stop/Freewheel error propagation, RS485 stop-clears-browser-stream, RS485 motion-write ownership blocking and the second-review fixes (fault-safe `resume()`, RS485 silence in setup mode is tested, non-stop safety-register blocking, OTA stop gate) were not all exercised with a live S32/stream because the internal link was unavailable; they are covered by static review and bench protocol tests where possible.
- Final S32 changes (fault-safe resume, tracking/coordinate preservation, no auto re-zero, legacy command bounds) compile (72,888 bytes); moving-motor validation remains pending calibration on a free shaft.
- Known inherent limit of tracking recovery: if the shaft moves more than ±180° while torque outputs are off, the encoder delta is ambiguous and the resumed coordinate can be off by whole revolutions. Use Zero position after such handling.
- WiFi station join and mDNS resolution on a real home network (AP and optional station path implemented; only AP was tested).
- Physical button closure on D0/D1/D7/D8 (register/input read path tested by driving an internal pull-up high; wiring is documented as dry contact to GND only).
- OTA rollback after a deliberately corrupt image and power loss during flash.
- Long-duration soak beyond the short bench runs.
- The S32 input actions 2/3 event counters and gate action were code-reviewed and exercised only via register-level state tests, not with a physical switch.
