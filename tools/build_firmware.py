#!/usr/bin/env python3
"""Build the unified WiFi shield firmware and release artifacts.

One command embeds the web UI, compiles the ESP32-C3 firmware, and writes:
  dist/firmware/uStepperWiFi-<version>-factory.bin  (flash at 0x0)
  dist/firmware/uStepperWiFi-<version>-ota.bin      (browser OTA)
  dist/firmware/manifest.json

Requires arduino-cli with the esp32 core installed and the WebSockets and
ArduinoJson libraries available.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SKETCH = ROOT / "firmware" / "ustepper_wifi"
WEB = SKETCH / "web"
PRODUCT_WEB = Path(r"D:\Onedrive\Stuff\Projekter\uStepper\S-line\Accessories\Shields\WiFi\wifi32c3\webdata")
FQBN = (
    "esp32:esp32:esp32c3:CDCOnBoot=cdc,FlashSize=4M,PartitionScheme=custom,"
    "FlashMode=dio,FlashFreq=80,UploadSpeed=921600"
)


def run(cmd: list[str]) -> None:
    print(">", " ".join(cmd))
    subprocess.run(cmd, check=True, cwd=ROOT)


def version() -> str:
    text = (SKETCH / "src" / "config.h").read_text(encoding="utf-8")
    m = re.search(r'#define FW_VERSION "([^"]+)"', text)
    if not m:
        raise SystemExit("FW_VERSION not found in config.h")
    return m.group(1)


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--skip-embed", action="store_true")
    parser.add_argument("--web", type=Path, default=None,
                        help="web UI source folder (default: firmware/ustepper_wifi/web if present, otherwise the product-folder webdata)")
    parser.add_argument("--output", type=Path, default=ROOT / "dist" / "firmware")
    args = parser.parse_args()

    if args.web is not None:
        web = args.web
    elif WEB.is_dir():
        web = WEB
    else:
        web = PRODUCT_WEB
    if not args.skip_embed and not web.is_dir():
        raise SystemExit(f"Web UI source not found: {web}. Pass --web <path-to-webdata> or use --skip-embed.")

    build_dir = ROOT / ".build" / "esp32"
    out_dir = ROOT / ".build" / "esp32-out"
    # A clean output folder guarantees stale binaries are never published.
    out_dir.mkdir(parents=True, exist_ok=True)
    for stale in out_dir.iterdir():
        if stale.is_file():
            stale.unlink()

    if not args.skip_embed:
        run([
            sys.executable, "tools/embed_web.py",
            "--web", str(web),
            "--out", str(SKETCH / "src" / "generated_web.h"),
        ])

    run([
        "arduino-cli", "compile",
        "--fqbn", FQBN,
        "--build-path", str(build_dir),
        "--output-dir", str(out_dir),
        str(SKETCH),
    ])

    ver = version()
    outputs = sorted(out_dir.glob("*.bin"))
    merged = next((p for p in outputs if p.name.endswith(".merged.bin")), None)
    app = next((p for p in outputs if p.name.endswith(".ino.bin")), None)
    if not merged or not app:
        raise SystemExit(f"Expected merged and app binaries in {out_dir}, found {[p.name for p in outputs]}")

    # Validate the custom partition layout: app must fit in each OTA slot.
    if app.stat().st_size > 0x180000:
        raise SystemExit(f"Application image {app.stat().st_size} exceeds the 1.5 MiB OTA slot")
    if merged.stat().st_size != 4 * 1024 * 1024:
        raise SystemExit(f"Factory image has unexpected size {merged.stat().st_size}")

    args.output.mkdir(parents=True, exist_ok=True)
    factory_out = args.output / f"uStepperWiFi-{ver}-factory.bin"
    ota_out = args.output / f"uStepperWiFi-{ver}-ota.bin"
    shutil.copyfile(merged, factory_out)
    shutil.copyfile(app, ota_out)

    manifest = {
        "product": "uStepper S32 WiFi Shield",
        "version": ver,
        "build": {
            "platform": "esp32:esp32:esp32c3",
            "fqbn": FQBN,
            "partition_table": "firmware/ustepper_wifi/partitions.csv",
        },
        "factory": {
            "file": factory_out.name,
            "offset": "0x0",
            "size": factory_out.stat().st_size,
            "sha256": sha256(factory_out),
        },
        "ota": {
            "file": ota_out.name,
            "size": ota_out.stat().st_size,
            "sha256": sha256(ota_out),
        },
    }
    (args.output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8", newline="\n")

    print(f"Factory image: {factory_out} ({factory_out.stat().st_size} bytes, sha256 {manifest['factory']['sha256'][:16]})")
    print(f"OTA image:     {ota_out} ({ota_out.stat().st_size} bytes, sha256 {manifest['ota']['sha256'][:16]})")
    print(f"App slot:      {app.stat().st_size} / 1572864 bytes used")


if __name__ == "__main__":
    main()
