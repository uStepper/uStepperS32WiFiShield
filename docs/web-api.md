# Web API

Base: `http://192.168.4.1` (or the station IP / `ustepper-xxxxxx.local`). All payloads are JSON unless noted. Status codes use HTTP semantics; errors are `{"ok":false,"error":"message"}`.

## Public endpoints

| Method | Path | Body | Notes |
|---|---|---|---|
| GET | `/api/info` | — | `configured`, `needsSetup`, `name`, `apSsid`, `hostname`, `apIp`, `version`, `product`, `mac`, `apPasswordSet` |
| POST | `/api/setup` | `{name, password, wifiSsid?, wifiPass?}` | Only when unconfigured. Password 8–63 chars. AP restarts with WPA2 after ~1.4 s. Returns `{ok, token, apSsid, restartingAp}` |
| POST | `/api/login` | `{password}` | Returns `{ok, token}`; a wrong password waits 400 ms, then 401 |
| GET | `/` and static assets | — | Embedded SPA. Text assets are served gzip-compressed (`Content-Encoding: gzip`) |

## Authentication

Authenticated calls send `X-Auth: <token>`. The token is generated at boot (32 hex chars) and changes after every reboot/OTA. The WebSocket uses port 81 at `/ws?token=<token>`; an invalid token is disconnected immediately.

## Status and live stream

| Method | Path | Body | Notes |
|---|---|---|---|
| GET | `/api/status` | — | Full status document (see below) |
| POST | `/api/stream` | `{control, value}` | REST fallback for live targets: control 0 stop, 1 position deg, 2 speed RPM, 3 torque % |
| WS | `ws://host:81/ws?token=…` | — | Sends the same status object as `/api/status` at 20 Hz while at least one client is connected |
| WS text | `{"type":"stream","control":1,"value":24.0}` | — | 20 Hz live target. `control:0` explicitly stops. Errors are sent as `{"type":"error","message":"…"}` |
| WS text | `{"type":"ping"}` | — | Accepted no-op |

A position stream that stops updating is ended by the ESP32 after 220 ms and held by the S32 watchdog; speed and torque streams are stopped explicitly. WS clients must send `type:"stream"` with updated values (or the same value) at least every ~220 ms while holding a control.

### Status document (shape)

```json
{
  "ts": 123456, "version": "2.0.0", "product": "uStepper S32 WiFi",
  "info": {"configured": true, "name": "Hallway actuator", "apSsid": "uStepper-F64DF4", "hostname": "ustepper-f64df4.local", "apIp": "192.168.4.1"},
  "network": {"apPasswordSet": true, "apClients": 1, "stationConnected": false, "stationIp": "", "stationSsid": "", "mac": "D8:3B:DA:F6:4D:F4"},
  "link": {"ok": true, "v2": true, "profile": 2, "caps": 31, "ageMs": 4, "okCount": 0, "errors": 0, "timeouts": 0, "lastException": 0},
  "motion": {
    "position": 11.37, "velocityRpm": 1.4, "driverRpm": 1.4, "encoderRpm": 1.4, "moving": false,
    "loopMode": 2, "loopName": "compliant", "opMode": 0, "brakeMode": 2,
    "maxVelocity": 500, "maxAcceleration": 100, "runCurrent": 70,
    "targetAngle": 12.0, "torque": 35.0, "targetError": 0.63, "current": 0.42, "fullScaleCurrent": 1.7,
    "effectiveYieldBand": 2.0, "complianceTorque": 40.0, "torqueLimit": 100.0, "yieldBand": 2.0,
    "stiffness": 3, "kp": 0.35, "kd": 0.02, "ki": 0.0,
    "torqueCapable": true, "torqueReady": true, "outputsEnabled": true, "torqueFault": 0, "calFault": 0,
    "streamCapable": true, "trajectoryCapable": true, "ioCapable": true,
    "stream": {"active": false, "control": 0, "status": 0, "epoch": 0, "value": 0},
    "traj": {"active": false, "state": 0, "fill": 0, "capacity": 128, "total": 0, "consumed": 0, "underruns": 0, "lastError": 0, "sampleMs": 50},
    "owner": "none", "rs485Lease": false, "gatesSatisfied": true,
    "inputs": [{"index": 0, "pin": "D0", "enabled": false, "activeLow": true, "action": 0, "debounceMs": 30, "active": false, "counter": 0}]
  },
  "recording": {"active": false, "count": 0, "startedMs": 0, "overflow": false, "error": ""},
  "playback": {"active": false, "paused": false, "jobId": "", "total": 0, "consumed": 0, "speed": 1.0, "repeat": false, "error": "", "lastJobId": ""},
  "rs485": {"enabled": true, "baud": 9600, "unit": 1, "framesRx": 0, "framesTx": 0, "exceptions": 0, "crcErrors": 0, "timeouts": 0, "lastActivityMs": 0}
}
```

`motion.owner` is one of `none`, `gui`, `playback`, `rs485`. `stream.active` is the gateway's stream state; `stream.status` is the S32's (0 idle, 1 active, 2 timeout, 3 rejected). `traj.state` mirrors the S32 (0 idle, 1 armed, 2 playing, 3 paused, 4 completed, 5 underrun, 6 error).

## Manual control

| Method | Path | Body | Notes |
|---|---|---|---|
| POST | `/api/control/mode` | `{mode}` | `hold`, `spring`, `speed`, `force`, `free`. Writes S32 loop/operation registers, enables torque outputs for TORQUE modes. Spring/force require `torqueReady`. Replayed/refused while replay active; waits for an RS485 motion lease |
| POST | `/api/control/move` | `{value, relative}` | Absolute degrees or relative degrees. Selects a position loop automatically only if currently in direct torque |
| POST | `/api/control/stop` | `{}` | Ends stream/replay and sends S32 stop/hold (register 23) |
| POST | `/api/control/free` | `{}` | Freewheel / outputs released |
| POST | `/api/control/zero` | `{}` | One-shot zero position; refuses during motion |
| POST | `/api/control/clear-fault` | `{}` | Clears latched torque faults |
| POST | `/api/config` | partial object | Any of `maxVelocity` 1–1000, `maxAcceleration` 1–330, `runCurrent` 1–100, `stiffness` 1–5, `complianceTorque` 0–100, `torqueLimit` 0–100, `yieldBand` 0.05–30, `kp` 0.01–20, `kd` 0–5, `ki` 0–50. All persisted on the ESP32. Manual gains are stored separately and restored instead of the preset; sending `stiffness` returns to preset mode |
| POST | `/api/input` | `{index, cfg}` | `index` 0–3; `cfg` bit layout in `register-map.md`. Persisted and reapplied at link-up |

## Recordings and playback

| Method | Path | Body | Notes |
|---|---|---|---|
| POST | `/api/recording/start` | `{}` | Requires S32 link, no active replay. Samples actual position at 20 Hz |
| POST | `/api/recording/stop` | `{name}` | Saves buffered samples; returns `{ok, id}` |
| GET | `/api/jobs` | — | `{ok, jobs:[{id, name, created, durationMs, sampleCount, sampleRateHz}]}` |
| GET | `/api/jobs/get?id=…` | — | Recording JSON |
| GET | `/api/jobs/download?id=…` | — | Same JSON with `Content-Disposition: attachment` |
| POST | `/api/jobs/import` | recording JSON as raw body | Validates, assigns a fresh id, saves. Max 2,400 samples, 20 Hz |
| POST | `/api/jobs/delete` | `{id}` | Deletes the recording |
| POST | `/api/playback/start` | `{id, speed, repeat}` | `speed` 0.25–2.0. Requires S32 trajectory capability and all gate inputs active. Refuses while recording |
| POST | `/api/playback/pause` | `{}` | Freezes the S32 trajectory accumulator |
| POST | `/api/playback/resume` | `{}` | Continues from the same sample |
| POST | `/api/playback/stop` | `{}` | Aborts the S32 trajectory and holds position |

Playback always runs in a position mode (Spring/compliant when ready, otherwise closed loop) and converts the recording to offsets from the position at start. The first sample maps to the current position. Replay errors are reported in `playback.error` and cleared on the next start.

## Network, fieldbus and maintenance

| Method | Path | Body | Notes |
|---|---|---|---|
| POST | `/api/network` | `{name?, password?, wifiSsid?, wifiPass?}` | Empty `password` keeps the current one. A password/network change schedules a hotspot restart after ~0.7 s; the response returns first |
| GET | `/api/network/scan` | — | Blocking 2.4 GHz scan; returns up to 20 networks `{ssid, rssi, secure}` |
| POST | `/api/rs485` | `{enabled, baud, unit}` | `baud` 9600/19200/38400/57600/115200; `unit` 1–247. Reinitialises UART1/DE immediately and resets counters |
| POST | `/api/factory-reset` | `{eraseJobs}` | Stops motion and freewheels first, then restores default settings: unconfigured, empty password/home WiFi, RS485 enabled at 9600/unit 1, motion limits 500 RPM / 100 rev/s², stiffness 2, spring force 20%, torque limit 100%, yield band 2°, preset gains and all inputs disabled. Optionally deletes recordings; restarts after ~0.6 s into open setup |
| POST | `/api/ota` | multipart, file field `firmware` | App-only `.bin`. Must carry `X-Auth`. Requires a responding S32 and an acknowledged Stop/Hold; otherwise the upload is refused without touching the running slot. On success writes the inactive OTA slot, verifies, returns `{ok, restarting:true}`, restarts after ~0.9 s. Settings/data partition untouched |

## RS485 slave protocol

- Address/unit: configured unit ID (default 1); frames for other IDs and bad CRC are ignored silently.
- Function codes: 03 read holding, 06 write single, 16 write multiple.
- Address range: 0–127. Read count 1–125, write count 1–123; out-of-range requests return exception 2, invalid counts 3.
- All reads and writes are proxied synchronously through the local S32 master. If the S32 returns an exception, that exception is returned; if the S32 times out, exception `0x0B` (gateway target failed) is returned.
- Motion writes (registers 8–17, 22–23, 47–51, 100–104, 110–123) are accepted only when no GUI stream/replay owns motion and no GUI manual command is active; otherwise exception `0x06`. This includes brake/freewheel (16), zero (49), torque outputs enable (50) and clear-fault (51), so an external master cannot release, re-arm or zero the axis during a live GUI motion. A non-zero register 23 (stop/hold) or brake mode 3 is always accepted, in FC06 or FC16, and clears the ESP32 stream/replay owner; the GUI is told to release its control.
- The gateway is silent in open setup mode (device unconfigured); an external master receives no response until setup is completed. Writes are blocked again immediately if the device is factory reset.
- Legacy registers 8 (absolute target ±36000°), 10 (RPM clamped to configured max), 12/13 (steps ±5,000,000), 14/15 (relative ±36000°) and 47/48 (torque ±100%) are bounded on the S32 too, so legacy masters cannot bypass the speed/position limits.
- Invalid or out-of-range stream/trajectory targets are rejected on the S32. Position targets are limited to ±36000°, speed streams to the configured maximum velocity, torque streams to ±100%, and trajectory samples must be within ±36000°.
- A latched Hold input (`action = 1`, contact active) rejects stream and trajectory starts; release the contact before sending new motion.
- Changing RS485 settings reinitialises the UART and resets bridge counters. WiFi scanning is refused while motion, live streaming or recording is active.
- The bridge can be disabled in Settings; it then ignores all traffic and leaves the port idle. In open setup mode (unconfigured) it is silent as well; a valid owner password/setup is required before any RS485 transaction is answered.
