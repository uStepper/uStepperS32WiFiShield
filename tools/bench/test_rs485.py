#!/usr/bin/env python3
"""RS485 gateway test using the second WiFi shield on COM71 as external master."""
from __future__ import annotations

import sys
import time

import serial

from common import Device


def crc16(data: bytes) -> int:
    c = 0xFFFF
    for b in data:
        c ^= b
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if (c & 1) else (c >> 1)
    return c


class Master:
    def __init__(self, port="COM71"):
        self.s = serial.Serial(port, 115200, timeout=0.1)
        self.s.dtr = False
        self.s.rts = True
        time.sleep(0.12)
        self.s.rts = False
        time.sleep(0.6)
        self.s.reset_input_buffer()
        assert self.cmd("PING") == "PONG"

    def cmd(self, text: str, timeout: float = 1.5) -> str:
        self.s.reset_input_buffer()
        self.s.write((text + "\n").encode())
        end = time.time() + timeout
        line = b""
        while time.time() < end:
            if self.s.in_waiting:
                line += self.s.read(self.s.in_waiting)
                if b"\n" in line:
                    break
            else:
                time.sleep(0.01)
        out = line.decode("utf-8", "replace").strip().splitlines()
        return out[-1] if out else ""

    def close(self):
        self.s.close()


def main() -> int:
    d = Device()
    m = Master()
    results = []

    def check(name, ok, detail=""):
        results.append((name, ok, detail))
        print(("PASS" if ok else "FAIL"), name, detail)

    try:
        st = d.status()
        link_ok = st["link"]["ok"]
        print("DUT link_ok:", link_ok, "rs485:", st["rs485"])
        before = st["rs485"]
        time.sleep(0.05)

        # A read from unit 1. With the S32 link down the gateway must return a
        # standard gateway-target-failed exception; with a link it must return data.
        rsp = m.cmd("R 1 0 8")
        print("R 1 0 8 ->", rsp)
        hexr = rsp.split()[-1] if rsp.startswith("RSP ") else ""
        raw = bytes.fromhex(hexr) if hexr else b""
        if link_ok:
            ok = len(raw) >= 5 and raw[1] == 3 and crc16(raw[:-2]) == (raw[-2] | (raw[-1] << 8))
            check("FC03 read returns a valid Modbus response", ok, f"{len(raw)} bytes")
        else:
            ok = len(raw) == 5 and raw[1] == 0x83 and raw[2] == 0x0B and crc16(raw[:-2]) == (raw[-2] | (raw[-1] << 8))
            check("FC03 with no S32 returns exception 0x0B (gateway target failed)", ok, raw.hex())

        # Bad CRC must be dropped silently.
        st_before = d.status()["rs485"]
        m.cmd("RAW 0103000000080000")
        time.sleep(0.2)
        st_after = d.status()["rs485"]
        check("bad CRC frame is ignored", st_after["crcErrors"] >= st_before["crcErrors"] + 1,
              f"crcErrors {st_before['crcErrors']} -> {st_after['crcErrors']}")

        # Wrong unit id must be ignored.
        rsp = m.cmd("R 9 0 8")
        check("frame for another unit id is ignored", rsp == "RSP TIMEOUT", rsp)

        # Stop command (register 23) still goes through the gateway's write path.
        rsp = m.cmd("W 1 23 1")
        print("W 1 23 1 ->", rsp)
        hexw = rsp.split()[-1] if rsp.startswith("RSP ") else ""
        raww = bytes.fromhex(hexw) if hexw else b""
        if link_ok:
            check("FC06 stop write is echoed by the S32 path", len(raww) == 8 and raww[1] == 6, raww.hex())
        else:
            check("FC06 write with no S32 returns exception 0x0B", len(raww) == 5 and raww[1] == 0x86 and raww[2] == 0x0B, raww.hex())

        # Gateway statistics must count the valid requests.
        time.sleep(0.2)
        after = d.status()["rs485"]
        check("bridge counters advance", after["framesRx"] >= before["framesRx"] + 2 and after["framesTx"] >= before["framesTx"] + 2,
              f"rx {before['framesRx']}->{after['framesRx']} tx {before['framesTx']}->{after['framesTx']} exceptions {after['exceptions']}")

        # Change the external unit id and confirm the old one is ignored and the new one answers.
        r = d.post("/api/rs485", {"enabled": True, "baud": 9600, "unit": 5})
        print("set unit 5:", r.status_code, r.text[:80])
        time.sleep(0.25)
        old = m.cmd("R 1 0 8")
        new = m.cmd("R 5 0 8")
        check("RS485 unit id setting takes effect", old == "RSP TIMEOUT" and new.startswith("RSP ") and new != "RSP TIMEOUT", f"old={old} new={new}")
        d.post("/api/rs485", {"enabled": True, "baud": 9600, "unit": 1})
        time.sleep(0.25)
        restored = m.cmd("R 1 0 8")
        check("RS485 unit id restored", restored.startswith("RSP ") and restored != "RSP TIMEOUT", restored)

        # Disable the bridge and confirm it ignores traffic.
        d.post("/api/rs485", {"enabled": False, "baud": 9600, "unit": 1})
        time.sleep(0.2)
        off = m.cmd("R 1 0 8")
        check("disabling the bridge stops responses", off == "RSP TIMEOUT", off)
        d.post("/api/rs485", {"enabled": True, "baud": 9600, "unit": 1})
        time.sleep(0.25)
        on = m.cmd("R 1 0 8")
        check("re-enabling the bridge restores responses", on.startswith("RSP ") and on != "RSP TIMEOUT", on)
    finally:
        try:
            d.post("/api/rs485", {"enabled": True, "baud": 9600, "unit": 1})
        except Exception:
            pass
        m.close()

    failed = [r for r in results if not r[1]]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
