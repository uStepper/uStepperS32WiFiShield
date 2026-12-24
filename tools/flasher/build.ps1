# Build the standalone Windows flasher with the current factory image bundled.
# Requires: pip install esptool pyinstaller
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..\..")
$fw = (Resolve-Path (Join-Path $root "dist\firmware\uStepperWiFi-2.0.0-factory.bin")).Path
$py = (Resolve-Path (Join-Path $PSScriptRoot "uStepperWiFiFlasher.py")).Path
pyinstaller --noconfirm --onefile --windowed `
  --name uStepperWiFiFlasher `
  --distpath (Join-Path $root "dist") `
  --workpath (Join-Path $root ".build\pyinstaller") `
  --specpath (Join-Path $root ".build\pyinstaller") `
  --add-data "$fw;firmware" `
  --collect-all esptool `
  --hidden-import serial.tools.list_ports `
  $py
