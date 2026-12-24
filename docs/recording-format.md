# Teach recording format

Recordings are plain JSON files with a fixed, versioned schema. They are stored on the shield as `/jobs/<8 hex id>.json` in LittleFS, downloaded and uploaded from the Record & replay page, and validated before use.

## Schema

```json
{
  "format": "ustepper.motion",
  "version": 1,
  "name": "Pick and return",
  "created": "2026-12-24T10:00:00Z",
  "sampleRateHz": 20,
  "units": "deg",
  "durationMs": 6000,
  "sampleCount": 121,
  "samples": [
    [0, -20.000],
    [50, -19.800],
    [100, -19.210]
  ]
}
```

| Field | Type | Rules |
|---|---|---|
| `format` | string | Must be `ustepper.motion` |
| `version` | integer | Must be `1` |
| `name` | string | Trimmed, max 40 characters, fallback `Imported motion`; `created` is optional (empty when the shield has no wall-clock time) |
| `sampleRateHz` | integer | Must be `20` |
| `units` | string | `deg` (documentation field; positions are degrees) |
| `durationMs` / `sampleCount` | integer | Written by the shield as metadata for faster library listing; optional on upload |
| `samples` | array of `[t_ms, position_deg]` | 1–2,400 entries; integer timestamps 0–120,000 ms, non-decreasing; finite positions within ±36,000° |

On import the first timestamp is subtracted from all samples, so a file starting at any time replays identically. Sample timestamps are interpolation anchors, not required to be exactly 50 ms apart; playback resamples the path onto a fixed 20 Hz grid by linear interpolation. The number of playback samples is `ceil(duration_ms / 50) + 1` (endpoint-inclusive), capped at 2,401. Uploads larger than 90 kB are rejected before JSON parsing. Speed only changes the S32 sample interval (50 ms / speed, clamped 10–1000 ms), not the path shape.

## Recording behaviour

- The shield records the measured S32 position in the active coordinate frame at 20 Hz. Timestamps are aligned to the 50 ms grid from the recording start.
- Maximum length is 2,400 samples = 120 s. When the limit is reached, capture stops and the UI asks you to press **Stop & save**; samples are retained in RAM until then.
- An empty recording cannot be saved. If the S32 link is lost during recording, sampling pauses (no synthetic positions are inserted); samples resume when the link returns.
- The linked motion is the position path only. Motor current, torque and hand-applied force are not recorded.

## Playback behaviour

- The firmware loads the job from LittleFS, validates it with the same rules, and starts from the current shaft position. Every target is `position_at_start + (sample_position − first_sample_position)`, so a replay never jumps to a stored absolute coordinate.
- Playback selects a position mode: Spring/compliant when TORQUE is ready, otherwise closed-loop position. The playhead is driven by a buffered trajectory in the S32; the ESP32 prefills 40 samples and refills below 96/128 occupancy.
- Pause freezes the S32 sample accumulator; resume continues the same path. Stop aborts the trajectory and holds the current position. Repeat re-arms after completion and starts again from the then-current position.
- The S32 reports completion, underrun and error states. Underruns (buffer ran dry before the next sample time) are counted and shown; a clean replay should keep `underruns = 0`.

## Examples

Minimal 1-second motion, 21 samples, moving from 0° to 10°:

```json
{"format":"ustepper.motion","version":1,"name":"Ramp 10 deg","sampleRateHz":20,"units":"deg",
 "samples":[[0,0],[50,0.5],[100,1.0],[150,1.5],[200,2.0],[250,2.5],[300,3.0],[350,3.5],[400,4.0],[450,4.5],
 [500,5.0],[550,5.5],[600,6.0],[650,6.5],[700,7.0],[750,7.5],[800,8.0],[850,8.5],[900,9.0],[950,9.5],[1000,10.0]]}
```

A file with non-uniform anchors is accepted; for example `[[0,0],[200,5],[1000,5]]` advances to 5° over 200 ms and then holds until 1 s.
