# S32 Modbus register reference

All tables use standard Modbus RTU holding registers: function 03 read, 06 write single, 16 write multiple, S32 slave ID 1, 500 kbaud on Serial2. 32-bit floats are little-endian word order — low word at the lower address.

## Standard block, registers 0–69

Unchanged from the existing uStepper S32 profile and ESPHome configuration.

| Address | Type | Meaning |
|---|---|---|
| 0–1 | float32 | Encoder angle moved, degrees, cumulative |
| 2–3 | float32 | Driver RPM |
| 4–5 | float32 | Encoder RPM |
| 6 | uint16 | Motor state: 0 reached, 1 moving |
| 7 | uint16 | Stall flag |
| 8–9 | float32 | Absolute target / compliant position target |
| 10–11 | float32 | Target RPM |
| 12–13 | float32 | Relative steps (legacy) |
| 14–15 | float32 | Relative angle, degrees |
| 16 | uint16 | Brake mode: 0 freewheel, 1 cool, 2 hard, 3 compliant hold |
| 17 | uint16 | Operation mode: 0 absolute, 1 speed, 2 rel steps, 3 rel angle, 4 direct-torque alias |
| 18–19 | float32 | Max acceleration, rev/s² |
| 20–21 | float32 | Max velocity, RPM |
| 22 | uint16 | Loop mode: 0 open, 1 closed, 2 compliant, 3 direct torque |
| 23 | uint16 | Stop/hold command (write non-zero, auto-clears) |
| 24 | uint16 | Running current, % |
| 30–31 | float32 | Compliance torque limit, % |
| 32–33 | float32 | Global torque limit, % |
| 34–35 | float32 | Yield band, degrees |
| 36 | uint16 | Response preset 1–5; 0 manual |
| 37–42 | float32 ×3 | Manual position Kp, Kd, Ki |
| 43–46 | float32 ×2 | Hold band enter, exit |
| 47–48 | float32 | Direct torque command, % |
| 49 | uint16 | Zero-position command |
| 50 | uint16 | Torque outputs enable (0/1) |
| 51 | uint16 | Clear torque fault command |
| 52–65 | float32 ×7 | Torque position, torque %, coil current A, full-scale A, effective yield band, target error, position velocity |
| 66 | uint16 | Torque status bits |
| 67 | uint16 | Torque fault bits |
| 68 | uint16 | Loop overrun count |
| 69 | uint16 | Electrical calibration fault code |

## Extended block, registers 70–127 (profile version 2)

Added by the updated `src/utils/ModbusUtils.*`. A profile-1 sketch answers the probe at address 70 with exception `0x02`.

| Address | Access | Type | Meaning |
|---|---|---|---|
| 70 | R | uint16 | Profile version = 2 |
| 71 | R | uint16 | Capabilities: bit0 torque, bit1 stream, bit2 trajectory, bit3 I/O, bit4 stream modes |
| 72 | R | uint16 | Stream status: 0 idle, 1 active, 2 timeout-held, 3 rejected |
| 73 | R | uint16 | Stream epoch, increments on each accepted start |
| 74 | R | uint16 | Last result: 0 ok, 1 invalid, 2 unavailable, 3 busy, 4 gate closed, 5 hold input active |
| 75 | R | uint16 | Last opcode: 1 stream, 2 trajectory, 3 input |
| 76 | R | uint16 | Debounced active input levels, bit per input |
| 78 | R/W | uint16 | Stream watchdog timeout, 50–5000 ms (default 300) |
| 90, 92, 94, 96 | R/W | uint16 | Input 0–3 configuration (D0, D1, D7, D8) |
| 91, 93, 95, 97 | R | uint16 | Input 0–3 event counter, increments on active edge for pause/replay actions |
| 100–101 | R/W | float32 | Stream target |
| 102 | R/W | uint16 | Stream control: 0 stop, 1 position, 2 speed, 3 torque |
| 104 | W | uint16 | Stream sequence; increment every update to refresh the watchdog |
| 110 | W | uint16 | Trajectory command (one-shot, auto-clears): 1 arm/clear, 2 start, 3 pause, 4 resume, 5 abort |
| 111 | R | uint16 | Trajectory state: 0 idle, 1 armed, 2 playing, 3 paused, 4 completed, 5 underrun, 6 error |
| 112 | R | uint16 | Buffered sample count |
| 113 | R | uint16 | Buffer capacity = 128 |
| 114 | R/W | uint16 | Expected total samples; write after arm, before start |
| 115 | R | uint16 | Consumed samples |
| 116 | R | uint16 | Underrun count |
| 117 | R | uint16 | Last trajectory error (same code set as result) |
| 118 | R/W | uint16 | Sample interval, 10–1000 ms (default 50) |
| 120–121 | W | float32 | Trajectory sample position |
| 122 | W | uint16 | Trajectory sample sequence; a changed value enqueues the sample while armed or playing |
| 123 | — | uint16 | Reserved |

### Input configuration word

| Bits | Meaning |
|---|---|
| 0 | Enable |
| 1 | Active low (contact to GND with internal pull-up) |
| 2–4 | Action: 0 none, 1 hold locally, 2 pause/resume event, 3 start/stop replay event, 4 condition gate |
| 5–6 | Reserved, write 0 |
| 7–15 | Debounce in milliseconds (0–511) |

`cfg = 1 | (activeLow << 1) | (action << 2) | (debounce << 7)`.

### Stream protocol

1. Select the motion with the standard registers first (loop 22 and operation 17), e.g. compliant position for Spring mode.
2. Write registers `100..104` with `[target_lo, target_hi, control, 0, seq++]`.
3. Repeat at the desired rate (the GUI uses 20 Hz) while the target is held. The sequence must change on every update; it refreshes the 300 ms watchdog even when the value is unchanged.
4. Write control 0 at 102 (or let the watchdog expire) to hold. A stop/hold through register 23 also ends the stream.

The S32 checks mode compatibility: control 3 requires compliant-capable firmware in direct-torque loop; controls 1/2 are rejected in direct-torque loop. Rejections set stream status 3 and last result 2/3/4/5. Targets are validated on every refresh: non-finite or out-of-range values reject the stream instead of reapplying the previous target. Position targets are clamped to ±36000°, speed commands to the configured maximum velocity, and torque commands to ±100%. When a stream or trajectory applies a position, register 8 is kept coherent with the applied target so the legacy mode-0 handler cannot snap back after completion.

### Trajectory protocol

1. Write 110 = 1 (arm). This clears the queue, consumed/underrun counters, total, and captures the current sample-window sequence so old data is not enqueued.
2. Write 114 = total sample count and 118 = interval in ms.
3. Write samples to `120..123`: `[pos_lo, pos_hi, seq++, 0]`. Samples may be sent while armed, playing or paused, up to capacity; positions must be finite and within ±36000°, otherwise the sample is rejected with result 1. Use 128-sample capacity with a healthy look-ahead.
4. Write 110 = 2 (start) when at least one sample is queued. The first sample is applied immediately; the next samples are linearly interpolated and consumed every interval.
5. Read 111, 112, 115, 116, 117 for state and diagnostics. 4 = completed and holding, 5 = ran dry and holding last target, 6 = error.
6. Pause/resume with 110 = 3/4; abort with 110 = 5 (holds current position). Completion does not stop the drive; it keeps the final target in the active position mode.

The ESP32 feeder prefills 40 samples, low-water marks at 96/128, feeds up to 8 samples per 50 ms tick when below low-water, and handles 0.5×–2× by scaling interval. Repeat re-arms after completion.

### Inputs

Enabled active-low inputs use the internal pull-up; active-high inputs use the internal pull-down, so an unconnected pin is inactive in both modes. State is debounced and exposed in register 76. On an active edge or active level:

- action 1 is a latched hold while the contact stays active: it stops stream/trajectory, holds the current position (without re-enabling torque outputs that were freewheeled), increments the input event counter and rejects new streams/trajectories with result 5. Releasing the contact clears the latch; a new command is required to move again;
- actions 2 and 3 increment the per-input event counter (odd registers) without touching motor state;
- action 4 is a condition gate: while the debounced input is inactive, motion starts are refused and an active stream/trajectory is stopped and held locally.

Pin mapping in the S32 variant: D0 = digital 0, D1 = digital 1, D7 = digital 7, D8 = digital 8. Only these four are exposed.

## Implementation notes

- `MODBUS_REG_COUNT` is 128. Registers 70–127 are initialised at `modbusEnable`; the legacy map and state machine are unchanged.
- A profile probe that returns illegal-address exception marks the S32 as v1 in the ESP32 client; it is not counted as a link failure.
- Standard ESPHome `FP32_R` is low-word-first, matching both blocks.
- Torque fault bits 1, 2 and 8 are latched protection trips. `enableOutputs()` refuses to re-energise while they are set; only the explicit Clear-fault command (register 51) releases them. Register 66 bit0 (`torqueReady`) remains set while a calibrated TORQUE sketch runs in open/closed loop, so the host can switch back to Spring/Force without resetting.
- Leaving torque outputs freewheeled does not auto-enable them on a stream watchdog or input hold. Only an explicit output-enable or Stop/Hold action re-energises compliant hold, and enabling from freewheel preloads the current position (or zero torque in direct-torque mode) to avoid a jump.
- A successful explicit stop resets legacy one-shot command tracking, so the same relative move can be repeated after a stop. Starting a trajectory or stream does not force a stop at completion; the final target stays active.
