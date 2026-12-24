"""Small shared helpers for bench scripts (no external test framework)."""
from __future__ import annotations

import json
import os
from pathlib import Path

import requests

ROOT = Path(__file__).resolve().parents[2]
STATE = ROOT / ".build" / "bench_state.json"


def load_state() -> dict:
    if STATE.exists():
        return json.loads(STATE.read_text(encoding="utf-8"))
    return {}


def save_state(state: dict) -> None:
    STATE.parent.mkdir(parents=True, exist_ok=True)
    STATE.write_text(json.dumps(state, indent=2), encoding="utf-8")


class Device:
    def __init__(self, base: str | None = None):
        self.base = base or os.environ.get("DEVICE_BASE", "http://192.168.4.1")
        self.state = load_state()
        self.token = self.state.get("token", "")
        self.s = requests.Session()

    def _headers(self):
        return {"X-Auth": self.token} if self.token else {}

    def public(self, method: str, path: str, **kw):
        return self.s.request(method, self.base + path, timeout=kw.pop("timeout", 8), **kw)

    def request(self, method: str, path: str, **kw):
        r = self.s.request(method, self.base + path, headers=self._headers(), timeout=kw.pop("timeout", 10), **kw)
        if r.status_code == 401:
            if self.login():
                r = self.s.request(method, self.base + path, headers=self._headers(), timeout=kw.pop("timeout", 10), **kw)
        return r

    def login(self) -> bool:
        password = self.state.get("password", "")
        r = self.public("POST", "/api/login", json={"password": password})
        if r.status_code != 200:
            print("login failed", r.status_code, r.text)
            return False
        self.token = r.json()["token"]
        self.state["token"] = self.token
        save_state(self.state)
        return True

    def status(self) -> dict:
        r = self.request("GET", "/api/status")
        r.raise_for_status()
        return r.json()

    def post(self, path: str, payload: dict | None = None, timeout: int = 15):
        return self.request("POST", path, json=payload if payload is not None else {}, timeout=timeout)

    def get(self, path: str):
        return self.request("GET", path)
