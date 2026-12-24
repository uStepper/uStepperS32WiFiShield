#!/usr/bin/env python3
"""Local mock of the WiFi shield for browser UI tests and screenshots.

Serves the real firmware web assets and a realistic status/WS stream on
localhost. Not part of the firmware build.
"""
from __future__ import annotations

import asyncio
import json
import math
import os
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import parse_qs, urlparse

import websockets

ROOT = Path(__file__).resolve().parents[2]
PRODUCT_WEB = Path(r"D:\Onedrive\Stuff\Projekter\uStepper\S-line\Accessories\Shields\WiFi\wifi32c3\webdata")
if os.environ.get("USTEPPER_WEBDATA"):
    WEB = Path(os.environ["USTEPPER_WEBDATA"])
elif (ROOT / "firmware" / "ustepper_wifi" / "web").is_dir():
    WEB = ROOT / "firmware" / "ustepper_wifi" / "web"
else:
    WEB = PRODUCT_WEB
HTTP_PORT = 8765
WS_PORT = 81
TOKEN = "mock-token-123"

MIME = {
    ".html": "text/html; charset=utf-8", ".css": "text/css; charset=utf-8",
    ".js": "application/javascript; charset=utf-8", ".png": "image/png",
    ".woff2": "font/woff2", ".svg": "image/svg+xml",
}

SAMPLES = []
for i in range(121):
    t = i * 50
    p = -20.0 + 35.0 * (0.5 - 0.5 * math.cos(2 * math.pi * i / 120.0)) + 6.0 * math.sin(2 * math.pi * i / 60.0)
    SAMPLES.append([t, round(p, 2)])
JOB = {"format": "ustepper.motion", "version": 1, "name": "Pick and return", "created": "2026-12-24T10:00:00Z",
       "sampleRateHz": 20, "units": "deg", "samples": SAMPLES}

STATE = {
    "configured": True, "name": "Hallway actuator", "apSsid": "uStepper-F64DF4", "hostname": "ustepper-f64df4.local",
    "apIp": "192.168.4.1", "version": "2.0.0", "product": "uStepper S32 WiFi", "mac": "D8:3B:DA:F6:4D:F4",
    "apPasswordSet": True, "stationConnected": False, "stationIp": "", "stationSsid": "",
    "loopMode": 2, "opMode": 0, "brakeMode": 2, "target": 8.0, "position": 8.0, "streamActive": False,
    "streamControl": 0, "streamValue": 0.0, "streamStatus": 0, "streamEpoch": 0,
    "recording": False, "recCount": 0, "playback": False, "paused": False, "playTotal": 0, "playConsumed": 0,
    "jobs": [{"id": "a1b2c3d4", "name": JOB["name"], "created": JOB["created"], "durationMs": 6000, "sampleCount": 121, "sampleRateHz": 20}],
    "inputs": [
        {"cfg": 0x2D5, "counter": 0}, {"cfg": 0, "counter": 0}, {"cfg": 0, "counter": 0}, {"cfg": 0, "counter": 0},
    ],
    "events": [], "lastJobId": "a1b2c3d4", "torque": 0.0, "current": 0.42, "player_started": 0.0,
}
LOCK = threading.Lock()


def status():
    with LOCK:
        now = time.time()
        pos = STATE["position"]
        target = STATE["target"]
        if STATE["streamActive"] and STATE["streamControl"] == 1:
            target = STATE["streamValue"]
            STATE["target"] = target
        # simple spring-ish motion
        if STATE["loopMode"] in (1, 2) and not STATE["player_started"]:
            diff = target - pos
            if abs(diff) > 0.02:
                pos += max(-1.2, min(1.2, diff * 0.15))
                STATE["position"] = pos
        if STATE["player_started"]:
            elapsed = now - STATE["player_started"]
            total_ms = 6000
            frac = (elapsed * 1000.0) / total_ms
            if frac >= 1.0 and not STATE["paused"]:
                STATE["player_started"] = 0.0
                STATE["playback"] = False
                STATE["playConsumed"] = 0
                STATE["playTotal"] = 0
                STATE["loopMode"] = 2
            else:
                idx = min(len(SAMPLES) - 1, int(frac * len(SAMPLES)))
                STATE["position"] = SAMPLES[idx][1]
                STATE["target"] = SAMPLES[idx][1]
                STATE["playConsumed"] = idx
                STATE["playTotal"] = len(SAMPLES)
                STATE["opMode"] = 0
        loop = STATE["loopMode"]
        op = STATE["opMode"]
        moving = abs(STATE["target"] - STATE["position"]) > 0.1 and not STATE["player_started"]
        torque_capable = True
        inputs = []
        pins = ["D0", "D1", "D7", "D8"]
        for i, inp in enumerate(STATE["inputs"]):
            cfg = inp["cfg"]
            enabled = bool(cfg & 1)
            active = enabled and i == 0 and ((int((time.time() * 2)) % 6) < 4)
            if enabled and i == 0 and active:
                inp["active"] = True
            else:
                inp["active"] = False
            inputs.append({
                "index": i, "pin": pins[i], "cfg": cfg, "enabled": enabled, "activeLow": bool(cfg & 2),
                "action": (cfg >> 2) & 7, "debounceMs": cfg >> 7, "active": inp["active"],
                "stateRaw": inp["active"], "counter": inp["counter"],
            })
        return {
            "ts": int(now * 1000) % 1000000, "version": STATE["version"], "product": STATE["product"],
            "info": {"configured": True, "name": STATE["name"], "apSsid": STATE["apSsid"], "hostname": STATE["hostname"], "apIp": STATE["apIp"]},
            "network": {"configured": True, "name": STATE["name"], "apSsid": STATE["apSsid"], "hostname": STATE["hostname"],
                        "apIp": STATE["apIp"], "apPasswordSet": True, "apClients": 1, "stationConnected": False,
                        "stationIp": "", "stationSsid": "", "mac": STATE["mac"]},
            "link": {"ok": True, "v2": True, "profile": 2, "caps": 31, "ageMs": 4, "okCount": 12345, "errors": 0, "timeouts": 0, "lastException": 0},
            "motion": {
                "position": round(STATE["position"], 2), "angle": round(STATE["position"], 2),
                "torquePosition": round(STATE["position"], 2), "velocityRpm": round((STATE["target"] - STATE["position"]) * 2.2, 1),
                "driverRpm": round((STATE["target"] - STATE["position"]) * 2.2, 1), "encoderRpm": round((STATE["target"] - STATE["position"]) * 2.2, 1),
                "motorState": 1 if moving else 0, "moving": moving, "stalled": False,
                "loopMode": loop, "loopName": {0: "open", 1: "closed", 2: "compliant", 3: "direct_torque"}.get(loop, "unknown"),
                "opMode": op, "brakeMode": STATE["brakeMode"], "maxVelocity": 500.0, "maxAcceleration": 100.0, "runCurrent": 70,
                "targetAngle": round(STATE["target"], 2), "targetRpm": 0.0, "relativeAngle": 0.0,
                "torque": round(STATE["torque"], 1), "targetError": round(STATE["target"] - STATE["position"], 2),
                "current": round(STATE["current"], 2), "fullScaleCurrent": 1.7, "effectiveYieldBand": 2.0,
                "complianceTorque": 40.0, "torqueLimit": 100.0, "yieldBand": 2.0, "stiffness": 3, "kp": 0.35, "kd": 0.02, "ki": 0.0,
                "torqueCapable": torque_capable, "torqueReady": True, "outputsEnabled": True, "saturated": False, "overtemp": False,
                "torqueFault": 0, "calFault": 0, "overruns": 0, "directTorque": 0.0,
                "streamCapable": True, "trajectoryCapable": True, "ioCapable": True,
                "stream": {"active": STATE["streamActive"], "control": STATE["streamControl"], "status": STATE["streamStatus"],
                           "epoch": STATE["streamEpoch"], "value": STATE["streamValue"]},
                "traj": {"active": STATE["playback"], "state": 2 if STATE["playback"] else 0, "fill": 40 if STATE["playback"] else 0,
                         "capacity": 128, "total": STATE["playTotal"], "consumed": STATE["playConsumed"], "underruns": 0, "lastError": 0, "sampleMs": 50},
                "owner": "playback" if STATE["playback"] else ("gui" if STATE["streamActive"] else "none"),
                "rs485Lease": False, "gatesSatisfied": True, "inputs": inputs,
            },
            "recording": {"active": STATE["recording"], "count": STATE["recCount"], "startedMs": 0, "overflow": False, "error": ""},
            "playback": {"active": STATE["playback"], "paused": STATE["paused"], "jobId": "a1b2c3d4" if STATE["playback"] else "",
                         "total": STATE["playTotal"], "consumed": STATE["playConsumed"], "speed": 1.0, "repeat": False, "error": "",
                         "lastJobId": STATE["lastJobId"]},
            "rs485": {"enabled": True, "baud": 9600, "unit": 1, "framesRx": 240, "framesTx": 240, "exceptions": 0, "crcErrors": 0, "timeouts": 0, "lastActivityMs": 0},
        }


def apply_action(path, body):
    with LOCK:
        STATE["events"].append({"path": path, "body": body})
        if len(STATE["events"]) > 400:
            STATE["events"] = STATE["events"][-400:]
        if path == "/api/stream":
            ctrl = body.get("control", 0)
            if ctrl == 0:
                if STATE["streamActive"]:
                    STATE["streamStatus"] = 2
                STATE["streamActive"] = False
                STATE["streamControl"] = 0
                STATE["streamEpoch"] += 1
            else:
                STATE["streamActive"] = True
                STATE["streamControl"] = ctrl
                STATE["streamValue"] = float(body.get("value", 0))
                STATE["streamStatus"] = 1
                if ctrl == 3:
                    STATE["torque"] = STATE["streamValue"]
        elif path == "/api/control/mode":
            m = body.get("mode")
            mapping = {"hold": (1, 0, 2), "spring": (2, 0, 2), "speed": (1, 1, 2), "force": (3, 0, 3), "free": (STATE["loopMode"], STATE["opMode"], 0)}
            if m in mapping:
                STATE["loopMode"], STATE["opMode"], STATE["brakeMode"] = mapping[m]
        elif path == "/api/control/move":
            value = float(body.get("value", 0))
            STATE["target"] = STATE["target"] + value if body.get("relative") else value
        elif path == "/api/control/stop":
            STATE["streamActive"] = False
            STATE["streamControl"] = 0
            STATE["player_started"] = 0.0
            STATE["playback"] = False
            STATE["target"] = STATE["position"]
        elif path == "/api/control/free":
            STATE["streamActive"] = False
            STATE["player_started"] = 0.0
            STATE["playback"] = False
            STATE["brakeMode"] = 0
        elif path == "/api/control/zero":
            STATE["position"] = 0.0
            STATE["target"] = 0.0
        elif path == "/api/control/clear-fault":
            pass
        elif path == "/api/config":
            pass
        elif path == "/api/input":
            idx = int(body.get("index", 0))
            if 0 <= idx < 4:
                STATE["inputs"][idx]["cfg"] = int(body.get("cfg", 0))
        elif path == "/api/recording/start":
            STATE["recording"] = True
            STATE["recCount"] = 0
        elif path == "/api/recording/stop":
            STATE["recording"] = False
            STATE["jobs"].insert(0, {"id": "d4c3b2a1", "name": body.get("name", "My motion"), "created": "", "durationMs": max(50, STATE["recCount"] * 50), "sampleCount": STATE["recCount"], "sampleRateHz": 20})
        elif path == "/api/playback/start":
            STATE["player_started"] = time.time()
            STATE["playback"] = True
            STATE["paused"] = False
            STATE["loopMode"] = 2
            STATE["streamActive"] = False
            STATE["recording"] = False
        elif path == "/api/playback/pause":
            STATE["paused"] = True
        elif path == "/api/playback/resume":
            STATE["paused"] = False
        elif path == "/api/playback/stop":
            STATE["player_started"] = 0.0
            STATE["playback"] = False
            STATE["paused"] = False
            STATE["playConsumed"] = 0
            STATE["playTotal"] = 0
        elif path == "/api/rs485":
            pass
        elif path == "/api/jobs/delete":
            STATE["jobs"] = [j for j in STATE["jobs"] if j["id"] != body.get("id")]
        elif path == "/api/jobs/import":
            STATE["jobs"].insert(0, {"id": "f0e1d2c3", "name": "Imported motion", "created": "", "durationMs": 6000, "sampleCount": 121, "sampleRateHz": 20})


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def _send(self, code, data, mime="application/json", extra=None):
        if isinstance(data, (dict, list)):
            data = json.dumps(data).encode()
        elif isinstance(data, str):
            data = data.encode()
        self.send_response(code)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(data)

    def _authorized(self):
        return self.headers.get("X-Auth") == TOKEN

    def do_GET(self):
        u = urlparse(self.path)
        if u.path == "/api/info":
            self._send(200, {"configured": True, "needsSetup": False, "name": STATE["name"], "apSsid": STATE["apSsid"],
                             "hostname": STATE["hostname"], "apIp": STATE["apIp"], "version": STATE["version"],
                             "product": STATE["product"], "mac": STATE["mac"], "apPasswordSet": True})
            return
        if u.path == "/api/status":
            if not self._authorized():
                self._send(401, {"ok": False, "error": "Authentication required"})
            else:
                self._send(200, status())
            return
        if u.path.startswith("/api/"):
            if not self._authorized():
                self._send(401, {"ok": False, "error": "Authentication required"}); return
            if u.path == "/api/_test/events":
                with LOCK:
                    self._send(200, {"events": list(STATE["events"])})
                return
            if u.path == "/api/jobs":
                self._send(200, {"ok": True, "jobs": STATE["jobs"]}); return
            if u.path == "/api/jobs/get":
                jid = parse_qs(u.query).get("id", [""])[0]
                from copy import deepcopy
                job = deepcopy(JOB); job["name"] = next((j["name"] for j in STATE["jobs"] if j["id"] == jid), "Imported motion")
                job["id"] = jid
                self._send(200, job); return
            if u.path == "/api/network/scan":
                self._send(200, {"ok": True, "networks": [{"ssid": "Workshop WiFi", "rssi": -52, "secure": True}, {"ssid": "Lab 2.4G", "rssi": -71, "secure": True}]}); return
            self._send(404, {"ok": False, "error": "Unknown API"}); return
        path = "/index.html" if u.path == "/" else u.path
        file = WEB / path.lstrip("/")
        if not file.is_file() or not file.resolve().is_relative_to(WEB.resolve()):
            self._send(404, "Not found", "text/plain"); return
        self._send(200, file.read_bytes(), MIME.get(file.suffix.lower(), "application/octet-stream"))

    def do_POST(self):
        u = urlparse(self.path)
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length else b""
        if u.path == "/api/login":
            try:
                body = json.loads(raw or b"{}")
            except Exception:
                body = {}
            if body.get("password") == "mockpass":
                self._send(200, {"ok": True, "token": TOKEN})
            else:
                self._send(401, {"ok": False, "error": "Incorrect password"})
            return
        if u.path == "/api/setup":
            self._send(409, {"ok": False, "error": "Already configured"}); return
        if not self._authorized():
            self._send(401, {"ok": False, "error": "Authentication required"}); return
        if u.path == "/api/_test/reset":
            with LOCK:
                STATE["events"] = []
            self._send(200, {"ok": True}); return
        try:
            body = json.loads(raw or b"{}")
        except Exception:
            body = {}
        if u.path == "/api/jobs/import":
            with LOCK:
                STATE["events"].append({"path": u.path, "body": {"name": "Imported motion"}})
                STATE["jobs"].insert(0, {"id": "f0e1d2c3", "name": "Imported motion", "created": "", "durationMs": 6000, "sampleCount": 121, "sampleRateHz": 20})
            self._send(200, {"ok": True, "id": "f0e1d2c3", "name": "Imported motion"}); return
        apply_action(u.path, body)
        self._send(200, {"ok": True, "id": "d4c3b2a1", "apSsid": STATE["apSsid"], "restartingAp": True})


async def ws_handler(ws):
    try:
        async for msg in ws:
            try:
                obj = json.loads(msg)
            except Exception:
                continue
            if obj.get("type") == "stream":
                apply_action("/api/stream", obj)
    except Exception:
        pass


async def broadcaster():
    while True:
        if CLIENTS:
            data = json.dumps(status())
            dead = []
            for c in list(CLIENTS):
                try:
                    await c.send(data)
                except Exception:
                    dead.append(c)
            for c in dead:
                CLIENTS.discard(c)
        await asyncio.sleep(0.05)


CLIENTS = set()


async def ws_main():
    async def handler(ws):
        path = ws.request.path if hasattr(ws, "request") else ""
        CLIENTS.add(ws)
        try:
            await ws_handler(ws)
        finally:
            CLIENTS.discard(ws)
    async with websockets.serve(handler, "127.0.0.1", WS_PORT):
        await broadcaster()


def main():
    srv = ThreadingHTTPServer(("127.0.0.1", HTTP_PORT), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    print(f"mock server on http://127.0.0.1:{HTTP_PORT} (ws :{WS_PORT})", flush=True)
    try:
        asyncio.run(ws_main())
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
