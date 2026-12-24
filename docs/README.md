# Documentation index

| Document | Purpose |
|---|---|
| [`manual/uStepper_S32_WiFi_Software_Manual.pdf`](manual/uStepper_S32_WiFi_Software_Manual.pdf) | 12-page user and integrator manual (source in `manual/source/`) |
| [`product-sheets/original-style/`](product-sheets/original-style/) | Product sheet in the original uStepper visual style, with real product photos and real UI screenshots |
| [`product-sheets/redesign/`](product-sheets/redesign/) | Product sheet in the 2026 uStepper design system |
| [`architecture.md`](architecture.md) | Firmware architecture, ownership, stream/replay design, security, limitations |
| [`register-map.md`](register-map.md) | Standard S32 registers 0–69 and the extended profile 70–127 |
| [`web-api.md`](web-api.md) | Browser REST and WebSocket API and RS485 slave rules |
| [`recording-format.md`](recording-format.md) | Teach recording JSON format and playback semantics |
| [`flashing.md`](flashing.md) | Build, partition table, factory flash, OTA, S32 rebuild |
| [`testing.md`](testing.md) | Bench evidence, pass counts, defect fixes and the open UART blocker |
| [`release-notes-2.0.0.md`](release-notes-2.0.0.md) | Changes and upgrade notes |

All PDFs are generated from HTML/CSS with headless Chrome and finalised with author `Mogens Groth Nicolaisen`, creator `uStepper ApS`, document language `en-GB`, bookmarks and metadata. Rebuild with `python tools/build_documents.py --sync`.

Screenshots under `screenshots/` are captured from the shipped web application against a simulation; `device-control-offline.png` is a real-device capture showing the S32 link banner seen during the bench investigation.

Product copies are placed under `D:\Onedrive\Stuff\Projekter\uStepper\S-line\Accessories\Shields\WiFi\wifi32c3\documentation`, `...\product sheet\original-style-2026`, `...\product sheet\redesign-2026`, `...\firmware\2.0.0` and `...\flasher\2.0.0`.
