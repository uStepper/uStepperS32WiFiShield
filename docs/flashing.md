# Build, flash and update

## One binary, no filesystem upload

The browser application, fonts and logo are embedded in the firmware by `tools/embed_web.py` as gzip-compressed arrays in `src/generated_web.h`. The firmware writes settings to NVS and recordings to the separate `spiffs` LittleFS data partition. There is no `data/` upload step.

`python tools/build_firmware.py` performs the whole build:

1. embeds `firmware/ustepper_wifi/web`;
2. compiles the sketch for `esp32:esp32:esp32c3` with the custom partition table;
3. checks that the application fits the 1.5 MiB OTA slot;
4. copies the factory and OTA images to `dist/firmware/` and writes `manifest.json` with SHA-256 hashes.

Build requirements: `arduino-cli` (tested 1.5.1) with `esp32:esp32` 3.2.0, libraries ArduinoJson 7 and WebSockets 2.6+, Python 3, and Chrome only for rebuilding PDFs. FQBN used:

```text
esp32:esp32:esp32c3:CDCOnBoot=cdc,FlashSize=4M,PartitionScheme=custom,FlashMode=dio,FlashFreq=80,UploadSpeed=921600
```

## Partition table

`firmware/ustepper_wifi/partitions.csv` (4 MB flash):

| Name | Type | Offset | Size | Use |
|---|---|---|---|---|
| `nvs` | data / nvs | 0x9000 | 0x5000 | settings, password, station WiFi, input config |
| `otadata` | data / ota | 0xe000 | 0x2000 | boot slot selection |
| `app0` | app / ota_0 | 0x10000 | 0x180000 | 1.5 MiB OTA slot |
| `app1` | app / ota_1 | 0x190000 | 0x180000 | 1.5 MiB OTA slot |
| `spiffs` | data / spiffs | 0x310000 | 0xE0000 | LittleFS `/jobs` |
| `coredump` | data / coredump | 0x3F0000 | 0x10000 | crash dump |

The application image is about 1.35 MiB, leaving about 160 KiB in each slot. The embedded web assets account for about 201 KB compressed.

## Factory approach (first install and recovery)

### GUI or CLI flasher

`tools/flasher/uStepperWiFiFlasher.py` (and the built `dist/uStepperWiFiFlasher.exe` when built with `tools/flasher/build.ps1`) bundles the factory image and esptool.

- GUI: choose the COM port, keep the preselected factory image, press **Flash firmware**.
- CLI: `uStepperWiFiFlasher.exe --port COM28 --yes` or `python tools/flasher/uStepperWiFiFlasher.py --port COM28 --yes`.

The command passes `--chip esp32c3` to esptool, writes the full 4 MB merged image at `0x0` with DIO/80 MHz/4 MB settings, verifies the hash, and resets the board. A non-ESP32-C3 target is rejected before any write. **Factory flashing erases settings and saved motions.**

If the port does not answer: hold **BOOT**, press and release **RESET**, release **BOOT**, then retry on the selected COM port.

### Equivalent raw esptool command

```powershell
esptool --chip esp32c3 --port COMx --baud 460800 write-flash -z `
  --flash-mode dio --flash-freq 80m --flash-size 4MB `
  0x0 dist/firmware/uStepperWiFi-2.0.0-factory.bin
```

## Browser OTA (keeps settings and recordings)

1. Join the configured shield hotspot (or reach it over home WiFi) and log in.
2. Settings → **Update over WiFi (.bin)** → select `dist/firmware/uStepperWiFi-2.0.0-ota.bin`.
3. Confirm. The shield requires a responding S32 link and an acknowledged Stop/Hold (the upload is refused if the S32 cannot be stopped). It then writes the inactive OTA slot, verifies it and restarts after about 0.9 s. NVS and the LittleFS data partition are untouched. Use the USB factory flasher if the S32 link is unavailable.
4. Rejoin/reload; the boot-time session token has changed, so log in again. The device name, password, motion settings, input configuration and recordings remain.

A failed upload leaves the running slot intact. If an uploaded image does not start, use the factory flasher over USB.

## S32 firmware

The extended register block lives in the uStepper S32 library at `src/utils/ModbusUtils.{h,cpp}`. Rebuild a Modbus sketch with the updated library and flash the S32 through its own USB port (COM4 on the bench, HID bootloader or DFU as configured). Production examples call `modbusEnable(&stepper, 1, 500000)` and need no application changes to expose the extended block. `ModbusSlaveCompliantPosition` calibrates TORQUE mode, then boots de-energised in **freewheel** with Gentle stiffness and 20% spring force defaults; choosing Spring or Apply force in the GUI is what enables torque outputs. `ModbusSlave` boots in NORMAL mode and exposes the extended stream/trajectory block without torque capability.

The S32 configuration is volatile. The shield persists motion/input settings — including manual Kp/Kd/Ki — and writes them back on each link-up; settings written by another master after that are not persisted by the shield. In setup mode (unconfigured), the shield never applies motion settings and only releases the driver.

## Document rebuild

`python tools/build_documents.py` renders the manual and both product sheets with headless Chrome, sets PDF metadata and bookmarks with the uStepper finalizer, and copies the deliverables to the product folder. The generated PDFs are tracked under `docs/`; raw photo masters are only in the product folder.
