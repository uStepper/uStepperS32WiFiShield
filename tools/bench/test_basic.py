#!/usr/bin/env python3
"""Basic device/link check while connected through the protected hotspot."""
from __future__ import annotations

import json
import sys

from common import Device


def main() -> int:
    d = Device()
    st = d.status()
    print("version:", st.get("version"), "name:", st["info"]["name"], "configured:", st["info"]["configured"])
    print("network:", {k: st["network"][k] for k in ("apSsid", "apIp", "mac", "hostname", "apPasswordSet", "stationConnected")})
    print("link:", st["link"])
    print("loopMode:", st["motion"]["loopMode"], "opMode:", st["motion"]["opMode"], "torqueCapable:", st["motion"]["torqueCapable"], "torqueReady:", st["motion"]["torqueReady"], "calFault:", st["motion"]["calFault"])
    print("position:", st["motion"]["position"], "maxVelocity:", st["motion"]["maxVelocity"], "maxAcceleration:", st["motion"]["maxAcceleration"])
    print("caps:", hex(st["link"]["caps"]), "streamCapable:", st["motion"]["streamCapable"], "trajectoryCapable:", st["motion"]["trajectoryCapable"], "ioCapable:", st["motion"]["ioCapable"])
    print("rs485:", st["rs485"])
    assert st["info"]["configured"] is True
    assert st["network"]["apPasswordSet"] is True
    assert st["network"]["apSsid"].startswith("uStepper-") and st["network"]["apSsid"] != "uStepper-000000"
    assert st["link"]["ok"] is True, "S32 link is not up"
    assert st["link"]["v2"] is True, "S32 extended profile not detected"
    assert st["motion"]["trajectoryCapable"] is True
    assert st["motion"]["ioCapable"] is True
    print("BASIC CHECK PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
