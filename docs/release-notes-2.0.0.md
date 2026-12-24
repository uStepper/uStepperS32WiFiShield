# Release notes — 2.0.0

## Highlights

- **Unified firmware:** browser interface and RS485 Modbus gateway share one ESP32-C3 image and one S32 command scheduler. The separate `uartbridge` build is no longer needed for RS485 use.
- **Single binary:** web UI, fonts and logo are embedded and gzip-compressed. No LittleFS data upload, no two-step Arduino upload. Factory image at 0x0 and browser OTA image are produced by one build script.
- **Modbus GUI:** the browser talks to the S32 through Modbus RTU profile 2 rather than G-code. Compact block polling gives 20 Hz telemetry; live targets are streamed to the S32 with a sequence heartbeat and watchdog.
- **Plain-language motion:** Hold position, Spring to position, Turn continuously, Apply force; Stiffness and Maximum spring force; hold-to-run speed/force; persistent Hold/Stop with Space shortcut.
- **Teach & replay redesigned:** 20 Hz measured-position recordings, named motions, timeline preview, upload/download JSON, 0.5×–2× buffered playback from the S32 (128-sample FIFO, 40-sample prefill), pause/resume, repeat, underrun reporting.
- **Local S32 inputs:** D0, D1, D7, D8 with pull-up, debounce, hold-local, pause/resume replay, start/stop replay, and run-only-while-closed gate.
- **Networking:** unique MAC-based AP `uStepper-XXXXXX`, open setup only before configuration with motion refused, WPA2/admin password afterwards, optional home WiFi + mDNS, per-boot session token, login portal.
- **RS485 transparency:** external master sees the S32 map (03/06/16, registers 0–127) at configurable unit ID and baud; motion writes during GUI/replay ownership return standard slave-busy 0x06; reads and stops pass.
- **Factory flasher:** product-specific GUI/CLI around esptool that requires an ESP32-C3, writes the full image at 0x0, verifies and restarts.
- **Documentation and product sheets:** 12-page software manual, original-style sheet and 2026 redesign sheet using real product photos and actual UI screenshots.

## S32 library changes (uStepperS32code, branch feature/compliancesupport)

- `MODBUS_REG_COUNT` increased to 128; registers 0–69 unchanged.
- Extended block 70–127: capabilities, stream status/epoch/result/opcode, stream target/control/sequence/timeout, four input configs + event counters, trajectory control/state/fill/capacity/total/consumed/underruns/error/interval/sample window.
- `ModbusUtils::initExtended`, `handleExtended`, `clearExtendedMotion`; stream, trajectory and local input state machine in `ModbusUtils.cpp`.
- Bug fixes found in bench testing: enqueueing samples during playback, stale sample-window sequence at arm, and keeping register 8 coherent when extended position targets finish so the legacy TORQUE mode-0 handler does not snap back.
- Bench-only USB Modbus sketch `tools/usb_modbus_bench` for register/profile testing without the shield UART; production example `ModbusSlaveCompliantPosition` unchanged.

## Fixed relative to the old examples

- RS485 bridge uses hardware UART1 on the ESP32-C3 instead of `SoftwareSerial`, with checksum/address/function validation and proper driver-enable timing.
- GUI no longer depends on G-code parsing or per-sketch custom S32 commands.
- Last screenshot/slider state cannot keep the motor running after a tab close: gateway stale timeout plus S32 watchdog.
- Settings and recordings are separated from application firmware and survive OTA.
- AP suffix is derived from the factory MAC in correct byte order (initial implementation used the packed eFuse value and produced a non-unique vendor prefix).

## Upgrade notes

- Flash the ESP32 with the factory image or new OTA image. A factory flash resets settings/recordings; OTA keeps them.
- Rebuild the S32 sketch with the updated uStepperS32 library to unlock stream/replay/inputs. Existing profile-1 Modbus sketches still work with reduced features.
- The legacy `examples/WiFiGUI` G-code application and `examples/uartbridge` remain in the repository for reference; they are not part of the 2.0 firmware.
- ESPHome / Home Assistant build remains separate at `examples/ESPHome/ustepper.yaml`.

## Safety and review fixes

An independent review pass found and corrected these before release:

- Stop/Hold now also works on non-TORQUE firmware (speed mode cannot resume), and clears legacy one-shot command tracking for repeats.
- The supplied S32 sketch boots in freewheel with Gentle stiffness / 20% spring force; Spring or Force must be selected explicitly. Enabling torque preloads the current position (or zero torque) so there is no start-up jump.
- Local Hold input is level-latched on the S32, blocks new streams/trajectories until release, and notifies the browser to stop sending. Active-high inputs use pull-downs.
- RS485 stop/hold writes (register 23 or brake mode 3, FC06 or FC16) always pass, clear GUI/replay ownership and instruct the browser to release. RS485 responses are queued with a baud-timed DE release instead of blocking the loop.
- Leaving TORQUE mode no longer hides `torqueReady`; freewheel is not undone by stream/trajectory watchdogs or an input hold; latched torque faults are only cleared by the explicit Clear-fault command.
- Factory reset stops and freewheels, restores all documented defaults and optionally deletes recordings. Setup mode only releases the driver and never applies motion settings.
- Extended stream/trajectory targets are validated/clamped on the S32; playback obeys the RS485 lease and gate/Hold conditions; trajectory completion does not hard-stop on non-TORQUE firmware.
- Manual gains are persisted; recording import is size/range bounded (90 kB, 0–120 s, ±36,000°) with endpoint-inclusive playback grid; library listing uses metadata; recording overflow clears after save.
- Flasher GUI port selection bug fixed; input/RS485 validation and keyboard/accessibility details improved.

A third review pass fixed two S32 regressions from the second pass: freewheel is now tracked by an explicit state flag instead of the default-zero brake register (so direct-torque release and Hold still enter compliant hold), and re-entering compliant mode preserves encoder tracking so the preloaded position does not jump. Ordinary output enables now discard stale targets/PID history while preserving the absolute zero reference: if tracking exists, the encoder delta accumulated while outputs were off is integrated into the existing counts, and the current position is held. Only the immediate loop-mode switch into compliant preserves the preloaded tracking. Faulted/refused enables, freewheel and protection trips clear the pending flag. Unconfigured RS485 now drains stale RX bytes, and OTA upload chunks are ignored after an early error.

A second review pass closed the remaining high-severity paths: `TorqueController::resume()` no longer clears faults or energises outputs; returning to compliant mode enables outputs only through the checked path after preloading position; non-stop RS485 safety writes (brake/freewheel, zero, outputs enable, clear fault) are blocked while the GUI/replay owns motion; the RS485 gateway is silent in open setup mode; OTA requires a live S32 and acknowledged Stop/Hold; stop/abort write failures are propagated; legacy registers share the same position/speed/torque bounds; and the RS485 driver-enable pump is serviced during login/playback delays and before scans. UI keyboard focus handling and the `outputEnable` telemetry index were corrected. Manual, register and API docs were updated accordingly.

## Verified and open items

See `docs/testing.md`. Core UI, auth, embedded assets, RS485 framing, S32 profile behaviour, factory flash and OTA persistence were exercised. End-to-end motion from the browser through the bench unit's internal S32 UART could not be completed because that UART link did not exchange bytes even with minimal echo sketches; that hardware connection needs to be reseated/checked and the existing `test_basic.py` + `test_rs485.py` rerun.
