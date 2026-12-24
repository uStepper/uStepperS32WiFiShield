#!/usr/bin/env python3
"""First-time setup against a device hotspot (run via with_device_net.py)."""
from __future__ import annotations

import json
import os
import sys
from pathlib import Path

import requests

ROOT = Path(__file__).resolve().parents[2]
STATE = ROOT / ".build" / "bench_state.json"
PASSWORD = os.environ.get("DEVICE_PASSWORD", "BenchPass123!")
NAME = "Bench Motor"


def main() -> int:
    base = os.environ["DEVICE_BASE"]
    info = requests.get(base + "/api/info", timeout=5).json()
    print("info:", json.dumps(info))
    if info.get("needsSetup"):
        r = requests.post(base + "/api/setup", json={
            "name": NAME,
            "password": PASSWORD,
            "wifiSsid": "",
            "wifiPass": "",
        }, timeout=8)
        print("setup:", r.status_code, r.text)
        r.raise_for_status()
        data = r.json()
        STATE.parent.mkdir(parents=True, exist_ok=True)
        STATE.write_text(json.dumps({
            "token": data.get("token", ""),
            "password": PASSWORD,
            "apSsid": data.get("apSsid", info.get("apSsid", "")),
            "name": NAME,
        }, indent=2), encoding="utf-8")
    else:
        print("Already configured; nothing to do.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
