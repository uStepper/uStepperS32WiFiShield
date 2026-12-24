#!/usr/bin/env python3
"""HTTP checks against the real shield while joined to its hotspot."""
from __future__ import annotations

import sys

import requests

from common import Device


def main() -> int:
    d = Device()
    r = d.public("GET", "/")
    print("index:", r.status_code, len(r.content), r.headers.get("Content-Type"))
    assert r.status_code == 200 and "uStepper S32 WiFi" in r.text
    r = d.public("GET", "/app.js")
    print("app.js:", r.status_code, len(r.content), "content-encoding:", r.headers.get("Content-Encoding"))
    assert r.status_code == 200 and ("function startStream" in r.text or "startLiveStream" in r.text)
    r = d.public("GET", "/styles.css")
    print("styles.css:", r.status_code, len(r.content), "content-encoding:", r.headers.get("Content-Encoding"))
    assert r.status_code == 200 and len(r.content) > 10000
    r = d.public("GET", "/assets/fonts/plex-sans-400.woff2")
    print("font:", r.status_code, len(r.content), r.headers.get("Content-Type"))
    assert r.status_code == 200 and len(r.content) > 10000
    r = d.public("GET", "/assets/logo-light.png")
    print("logo:", r.status_code, len(r.content), r.headers.get("Content-Type"))
    assert r.status_code == 200 and len(r.content) > 10000

    info = d.public("GET", "/api/info").json()
    print("info:", info)
    assert info["configured"] and info["apSsid"] == "uStepper-F64DF4"

    r = d.public("GET", "/api/status")
    print("unauthenticated status:", r.status_code)
    assert r.status_code == 401
    r = d.public("POST", "/api/login", json={"password": "wrong-password"})
    print("wrong password login:", r.status_code)
    assert r.status_code == 401
    assert d.login()
    st = d.status()
    print("authenticated status: version", st["ver" if False else "version"], "link_ok", st["link"]["ok"], "owner", st["motion"]["owner"])
    r = d.get("/api/jobs")
    print("jobs:", r.status_code, r.text[:160])
    assert r.status_code == 200
    print("DEVICE WEB CHECK PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
