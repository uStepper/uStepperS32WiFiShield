#!/usr/bin/env python3
"""Run a command while joined to a device hotspot, then always restore internet.

Usage:
  python tools/bench/with_device_net.py --ssid "uStepper-F64DF4" --password "secret" -- \
      python tools/bench/my_check.py

The child command receives DEVICE_BASE=http://192.168.4.1. The wrapper creates or
updates a Windows WLAN profile for the hotspot, joins it, waits for the local
address, runs the child with a timeout, and reconnects the home WiFi in a
finally block. It waits until the home network is reachable before returning.
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
import time
import xml.sax.saxutils as sx

HOME_SSID = os.environ.get("USTEPPER_HOME_WIFI", "My Wi-Fi Network")
HOME_GATEWAY = os.environ.get("USTEPPER_HOME_GATEWAY", "192.168.1.1")


def netsh(*args: str) -> subprocess.CompletedProcess:
    return subprocess.run(["netsh", "wlan", *args], capture_output=True, text=True)


def wifi_state() -> tuple[str, str]:
    out = netsh("show", "interfaces").stdout
    state = ""
    ssid = ""
    for line in out.splitlines():
        if ":" not in line:
            continue
        k, v = line.split(":", 1)
        k = k.strip().lower()
        v = v.strip()
        if k in ("state", "status") and not state:
            state = v
        if k == "ssid" and not ssid:
            ssid = v
    return state, ssid


def profile_xml(name: str, ssid: str, password: str) -> str:
    auth = "WPA2PSK" if password else "open"
    enc = "AES" if password else "none"
    security = (
        f"<authEncryption><authentication>{auth}</authentication>"
        f"<encryption>{enc}</encryption><useOneX>false</useOneX></authEncryption>"
    )
    if password:
        security += f"<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial>{sx.escape(password)}</keyMaterial></sharedKey>"
    else:
        security += "<sharedKey><keyType>passPhrase</keyType><protected>false</protected><keyMaterial></keyMaterial></sharedKey>"
    return f"""<?xml version="1.0"?>
<WLANProfile xmlns="http://www.microsoft.com/networking/WLAN/profile/v1">
  <name>{sx.escape(name)}</name>
  <SSIDConfig><SSID><name>{sx.escape(ssid)}</name></SSID></SSIDConfig>
  <connectionType>ESS</connectionType>
  <connectionMode>manual</connectionMode>
  <MSM><security>{security}</security></MSM>
</WLANProfile>
"""


def add_profile(name: str, ssid: str, password: str) -> None:
    fd, path = tempfile.mkstemp(suffix=".xml", text=True)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            f.write(profile_xml(name, ssid, password))
        r = netsh("add", "profile", f"filename={path}", "user=current")
        if r.returncode != 0:
            raise RuntimeError(f"add profile failed: {r.stdout} {r.stderr}")
    finally:
        try:
            os.unlink(path)
        except OSError:
            pass


def connect(name: str, ssid: str) -> None:
    r = netsh("connect", f"name={name}", f"ssid={ssid}")
    if r.returncode != 0:
        raise RuntimeError(f"connect failed: {r.stdout} {r.stderr}")


def wait_for_ssid(ssid: str, seconds: float = 15.0) -> bool:
    end = time.time() + seconds
    while time.time() < end:
        state, current = wifi_state()
        if state.lower() == "connected" and current == ssid:
            return True
        time.sleep(0.5)
    return False


def wait_for_http(host: str = "192.168.4.1", seconds: float = 20.0) -> bool:
    import urllib.request

    end = time.time() + seconds
    while time.time() < end:
        try:
            with urllib.request.urlopen(f"http://{host}/api/info", timeout=2) as r:
                if r.status == 200:
                    return True
        except Exception:
            pass
        time.sleep(0.5)
    return False


def restore_home() -> bool:
    # Repeated attempts handle adapters that briefly refuse a reconnect while
    # finishing their DHCP teardown on the hotspot.
    end = time.time() + 35
    while time.time() < end:
        connect(HOME_SSID, HOME_SSID)
        for _ in range(16):
            state, ssid = wifi_state()
            if state.lower() == "connected" and ssid == HOME_SSID:
                # Wait for the home gateway to answer; then we are back online.
                for _ in range(10):
                    p = subprocess.run(["ping", "-n", "1", "-w", "1000", HOME_GATEWAY],
                                       capture_output=True, text=True)
                    if p.returncode == 0:
                        time.sleep(0.5)
                        return True
                    time.sleep(0.5)
            time.sleep(0.5)
        time.sleep(1)
    return False


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--ssid", required=True)
    parser.add_argument("--profile", default="", help="Windows profile name (defaults to a dedicated bench profile)")
    parser.add_argument("--password", default="")
    parser.add_argument("--timeout", type=float, default=120.0)
    parser.add_argument("--no-profile", action="store_true", help="Use an existing Windows profile as-is")
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    cmd = args.command
    if cmd and cmd[0] == "--":
        cmd = cmd[1:]
    if not cmd:
        parser.error("Provide a command after --")

    rc = 1
    profile = args.profile or f"US-Bench-{args.ssid}-{'wpa2' if args.password else 'open'}"
    try:
        if not args.no_profile:
            add_profile(profile, args.ssid, args.password)
        print(f"[net] joining {args.ssid} via profile {profile} ...", flush=True)
        joined = False
        for attempt in range(3):
            try:
                connect(profile, args.ssid)
            except Exception as e:
                print(f"[net] connect attempt {attempt + 1}: {e}", flush=True)
            if wait_for_ssid(args.ssid, 8):
                joined = True
                break
            time.sleep(1.0)
        if not joined:
            state, current = wifi_state()
            print(f"[net] could not join {args.ssid} (state={state!r}, ssid={current!r})", flush=True)
            print(netsh("show", "interfaces").stdout[-1200:], flush=True)
            return 2
        if not wait_for_http():
            print("[net] joined hotspot but http://192.168.4.1/api/info did not answer", flush=True)
            return 3
        env = os.environ.copy()
        env["DEVICE_BASE"] = "http://192.168.4.1"
        env["DEVICE_SSID"] = args.ssid
        print(f"[net] hotspot ready; running test command", flush=True)
        try:
            r = subprocess.run(cmd, env=env, timeout=args.timeout)
            rc = r.returncode
        except subprocess.TimeoutExpired:
            print(f"[net] test command timed out after {args.timeout}s", flush=True)
            rc = 124
    except Exception as e:
        print(f"[net] error: {e}", flush=True)
        rc = 1
    finally:
        print(f"[net] restoring {HOME_SSID} ...", flush=True)
        ok = restore_home()
        if ok:
            print("[net] home network restored", flush=True)
        else:
            print("[net] WARNING: could not confirm home network", flush=True)
            rc = rc if rc not in (0,) else 4
    return rc


if __name__ == "__main__":
    sys.exit(main())
