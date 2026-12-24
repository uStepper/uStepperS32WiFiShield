#!/usr/bin/env python3
from __future__ import annotations

import json
import sys
import time

import requests

from common import Device, load_state, save_state


def main() -> int:
    d = Device()
    r = d.public("POST", "/api/login", json={"password": d.state.get("password", "")})
    print("login:", r.status_code, r.text[:200])
    if r.status_code != 200:
        return 1
    token = r.json()["token"]
    for i in range(6):
        r = d.s.get(d.base + "/api/status", headers={"X-Auth": token}, timeout=8)
        print(f"status[{i}]:", r.status_code, (r.text[:220] if r.status_code != 200 else json.dumps({k: r.json().get(k) for k in ("ts", "version")}) + f" link_ok={r.json().get('link',{}).get('ok')}"))
        time.sleep(0.6)
    return 0


if __name__ == "__main__":
    sys.exit(main())
