# uStepper S32 WiFi Shield flasher

`uStepperWiFiFlasher.py` writes the complete 4 MB factory image to an ESP32-C3 at address `0x0`, verifies the hash and restarts the shield.

## GUI

Run `dist/uStepperWiFiFlasher.exe` (or `python tools/flasher/uStepperWiFiFlasher.py`). Select the shield's COM port; the bundled factory image is preselected. Press **Flash firmware**.

If the port does not answer: hold **BOOT**, press and release **RESET**, release **BOOT**, then try again.

Factory flashing replaces settings and saved motions. Use Settings → Update over WiFi to keep them.

## Command line

```powershell
dist\uStepperWiFiFlasher.exe --port COM28 --yes
dist\uStepperWiFiFlasher.exe --port COM28 --firmware path\to\image.bin --yes
```

Exit code 0 means esptool reported a verified hash.

## Build

```powershell
pip install esptool pyinstaller
powershell -ExecutionPolicy Bypass -File tools\flasher\build.ps1
```

The build bundles the latest `dist/firmware/*-factory.bin` as the default image and collects esptool inside the single executable. A non-ESP32-C3 target is rejected by esptool before any flash write.
