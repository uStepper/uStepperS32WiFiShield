#!/usr/bin/env python3
"""OTA upload + persistence check against the real shield."""
from __future__ import annotations

import json
import os
import subprocess
import sys
import time
from pathlib import Path

from common import Device, ROOT, STATE, load_state, save_state

OTA = ROOT / "dist" / "firmware" / "uStepperWiFi-2.0.0-ota.bin"


def main() -> int:
    d = Device()
    st = d.status()
    print("before:", st["version"], "name", st["info"]["name"])
    job = {
        "format": "ustepper.motion", "version": 1, "name": "OTA persistence test",
        "sampleRateHz": 20, "units": "deg", "samples": [[0, 0.0], [50, 1.0], [100, 2.0]],
    }
    r = d.s.post(d.base + "/api/jobs/import", data=json.dumps(job),
                 headers={"X-Auth": d.token, "Content-Type": "application/json"}, timeout=10)
    print("import:", r.status_code, r.text[:160])
    assert r.status_code == 200, r.text
    job_id = r.json()["id"]

    assert OTA.is_file(), f"missing {OTA}"
    before = d.s.get(d.base + "/api/info", timeout=5).json()
    print("uploading OTA", OTA.name, OTA.stat().st_size, "bytes")
    with OTA.open("rb") as f:
        r = d.s.post(d.base + "/api/ota", headers={"X-Auth": d.token}, files={"firmware": (OTA.name, f, "application/octet-stream")}, timeout=60)
    print("ota response:", r.status_code, r.text[:200])
    assert r.status_code == 200, r.text

    # Wait for reboot and a fresh session token. Windows may roam back to the
    # home network while the hotspot restarts, so re-issue the association.
    time.sleep(4.0)
    ssid = os.environ.get("DEVICE_SSID") or load_state().get("apSsid", "")
    if ssid:
        subprocess.run(["netsh", "wlan", "connect", f"name=US-Bench-{ssid}-wpa2", f"ssid={ssid}"],
                       capture_output=True, text=True)
        time.sleep(2.0)
    deadline = time.time() + 25
    ok = False
    while time.time() < deadline:
        time.sleep(1.0)
        try:
            info = d.s.get(d.base + "/api/info", timeout=2).json()
            if info.get("version") == "2.0.0":
                # token changes after reboot; login explicitly
                if d.login():
                    st2 = d.status()
                    if st2.get("version") == "2.0.0":
                        ok = True
                        break
        except Exception:
            pass
    if not ok:
        print("FAIL: device did not come back after OTA")
        return 1
    st2 = d.status()
    print("after:", st2["version"], "name", st2["info"]["name"], "configured", st2["info"]["configured"])
    jobs = d.get("/api/jobs").json().get("jobs", [])
    print("jobs after OTA:", [(j["id"], j["name"]) for j in jobs])
    assert any(j["id"] == job_id for j in jobs), "recording did not survive OTA"
    assert st2["info"]["configured"] is True, "settings did not survive OTA"
    # cleanup test job
    d.post("/api/jobs/delete", {"id": job_id})
    print("OTA CHECK PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
