#!/usr/bin/env python3
"""Render the manual and both product sheets, finalise metadata and optionally
sync deliverables to the product folder on OneDrive."""
from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
PRODUCT = Path(r"D:\Onedrive\Stuff\Projekter\uStepper\S-line\Accessories\Shields\WiFi\wifi32c3")
CHROMES = [
    r"C:\Program Files\Google\Chrome\Application\chrome.exe",
    r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
    r"C:\Program Files\Microsoft\Edge\Application\msedge.exe",
]

TOC_MANUAL = [
    [1, "Cover", 1], [1, "Start here", 2], [1, "Four motions, plain names", 3],
    [1, "Drag a target, feel the spring", 4], [1, "Capture a path, play it back smoothly", 5],
    [1, "Make a switch part of the motion", 6], [1, "Keep it inside what the machine can do", 7],
    [1, "One hotspot per shield", 8], [1, "Your existing Modbus master sees the S32", 9],
    [1, "Extended profile, registers 70–127", 10], [1, "One image to upload, one button to update", 11],
    [1, "Know what the stop does", 12],
]
TOC_ORIGINAL = [[1, "Cover", 1], [1, "More interface. Less hassle.", 2], [1, "One S32. Three ways to connect.", 3], [1, "Get connected", 4]]
TOC_REDESIGN = [[1, "Cover", 1], [1, "Control that speaks your language", 2], [1, "Your Modbus master sees the S32. As-is.", 3], [1, "Four steps. No app.", 4]]


def find_chrome() -> str:
    for c in CHROMES:
        if Path(c).exists():
            return c
    raise SystemExit("Chrome or Edge not found")


def render(chrome: str, html: Path, pdf: Path) -> None:
    pdf.parent.mkdir(parents=True, exist_ok=True)
    url = "file:///" + html.as_posix()
    subprocess.run([
        chrome, "--headless=new", "--disable-gpu", "--no-sandbox",
        "--no-pdf-header-footer", "--allow-file-access-from-files",
        "--run-all-compositor-stages-before-draw", "--virtual-time-budget=5000",
        f"--print-to-pdf={pdf}", url,
    ], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def finalize(pdf: Path, title: str, subject: str, keywords: str, toc: list) -> None:
    toc_path = pdf.with_suffix(".toc.json")
    toc_path.write_text(json.dumps(toc, ensure_ascii=False), encoding="utf-8")
    try:
        subprocess.run([
            sys.executable, str(ROOT / "tools" / "finalize_pdf.py"),
            "--pdf", str(pdf), "--title", title, "--subject", subject,
            "--keywords", keywords, "--toc", str(toc_path),
        ], check=True)
    finally:
        toc_path.unlink(missing_ok=True)


def sync_product_folder() -> None:
    if not PRODUCT.parent.exists():
        print("Product folder not available; skipping sync.")
        return
    doc = PRODUCT / "documentation"
    tech = doc / "technical"
    tech.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(DOCS / "manual" / "uStepper_S32_WiFi_Software_Manual.pdf", doc / "uStepper_S32_WiFi_Software_Manual.pdf")
    for name in ["README.md", "architecture.md", "register-map.md", "web-api.md", "recording-format.md", "testing.md", "flashing.md", "release-notes-2.0.0.md"]:
        src = DOCS / name
        if src.exists():
            shutil.copyfile(src, tech / name)
    for sub, target, pdf in [
        ("original-style", "original-style-2026", "uStepper_S32_WiFi_Shield_Product_Sheet_Original_Design.pdf"),
        ("redesign", "redesign-2026", "uStepper_S32_WiFi_Shield_Product_Sheet_2026.pdf"),
    ]:
        dst = PRODUCT / "product sheet" / target
        dst.mkdir(parents=True, exist_ok=True)
        shutil.copytree(DOCS / "product-sheets" / sub, dst, dirs_exist_ok=True)
        print(f"Synced {dst}")
    shots = PRODUCT / "screenshots"
    shots.mkdir(exist_ok=True)
    for p in (DOCS / "screenshots").glob("*.png"):
        shutil.copyfile(p, shots / p.name)
    fw_dst = PRODUCT / "firmware" / "2.0.0"
    fw_dst.mkdir(parents=True, exist_ok=True)
    for p in (ROOT / "dist" / "firmware").glob("*"):
        if p.is_file():
            shutil.copyfile(p, fw_dst / p.name)
    exe = ROOT / "dist" / "uStepperWiFiFlasher.exe"
    if exe.is_file():
        flasher_dst = PRODUCT / "flasher" / "2.0.0"
        flasher_dst.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(exe, flasher_dst / exe.name)
    print(f"Synced documentation to {doc}")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--sync", action="store_true", help="copy deliverables into the OneDrive product folder")
    parser.add_argument("--skip-manual", action="store_true")
    parser.add_argument("--skip-sheets", action="store_true")
    args = parser.parse_args()
    chrome = find_chrome()

    if not args.skip_manual:
        src = DOCS / "manual" / "source"
        pdf = DOCS / "manual" / "uStepper_S32_WiFi_Software_Manual.pdf"
        render(chrome, src / "manual.html", pdf)
        finalize(pdf, "uStepper S32 WiFi Shield — Software Manual",
                 "Browser control, teach and replay, S32 inputs, RS485 Modbus bridge and firmware update",
                 "uStepper, S32, WiFi Shield, ESP32-C3, Modbus RTU, RS485, compliant control, software manual", TOC_MANUAL)
        print("Manual:", pdf)
    if not args.skip_sheets:
        src = DOCS / "product-sheets" / "original-style"
        pdf = src / "uStepper_S32_WiFi_Shield_Product_Sheet_Original_Design.pdf"
        render(chrome, src / "product-sheet.html", pdf)
        finalize(pdf, "uStepper S32 WiFi Shield — Product Sheet (Original Design)",
                 "Browser control and RS485 bridge in one firmware — original-style product sheet",
                 "uStepper, S32, WiFi Shield, RS485, Modbus RTU, product sheet", TOC_ORIGINAL)
        print("Original-style sheet:", pdf)
        src = DOCS / "product-sheets" / "redesign"
        pdf = src / "uStepper_S32_WiFi_Shield_Product_Sheet_2026.pdf"
        render(chrome, src / "product-sheet.html", pdf)
        finalize(pdf, "uStepper S32 WiFi Shield — Product Sheet (2026 Redesign)",
                 "Browser control and RS485 bridge in one firmware — uStepper design system 2026 product sheet",
                 "uStepper, S32, WiFi Shield, RS485, Modbus RTU, product sheet", TOC_REDESIGN)
        print("Redesign sheet:", pdf)
    if args.sync:
        sync_product_folder()


if __name__ == "__main__":
    main()
