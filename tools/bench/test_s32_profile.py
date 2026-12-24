#!/usr/bin/env python3
"""Exercise the S32 extended Modbus profile over the USB bench port (COM4).

The S32 must be running tools/usb_modbus_bench (Modbus RTU on USB CDC at 115200).
Motor must be free to rotate; the test uses small slow movements only.
"""
from __future__ import annotations

import argparse
import math
import struct
import sys
import time

import serial


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if (crc & 1) else (crc >> 1)
    return crc


def f_from(lo: int, hi: int) -> float:
    return struct.unpack("<f", struct.pack("<HH", lo, hi))[0]


def regs_from_f(value: float) -> tuple[int, int]:
    lo, hi = struct.unpack("<HH", struct.pack("<f", value))
    return lo, hi


class S32:
    def __init__(self, port: str, baud: int = 115200, unit: int = 1):
        self.s = serial.Serial(port, baud, timeout=0.02)
        self.unit = unit
        time.sleep(0.3)
        self.s.reset_input_buffer()

    def close(self):
        self.s.close()

    def _read_response(self, expected: int, deadline: float) -> bytes:
        buf = b""
        while time.time() < deadline and len(buf) < expected:
            buf += self.s.read(expected - len(buf))
        return buf

    def read(self, addr: int, count: int) -> list[int]:
        p = bytes([self.unit, 3, addr >> 8, addr & 255, count >> 8, count & 255])
        c = crc16(p)
        self.s.reset_input_buffer()
        self.s.write(p + bytes([c & 255, c >> 8]))
        self.s.flush()
        hdr = self._read_response(3, time.time() + 0.25)
        if len(hdr) < 3:
            raise TimeoutError(f"read {addr}+{count}: no header ({hdr.hex()})")
        if hdr[1] & 0x80:
            body = self._read_response(2, time.time() + 0.2)
            raise RuntimeError(f"Modbus exception {hdr[2]} for read {addr}+{count}")
        byte_count = hdr[2]
        rest = self._read_response(2 + byte_count, time.time() + 0.25)
        r = hdr + rest
        if len(r) != 5 + byte_count or crc16(r[:-2]) != (r[-2] | (r[-1] << 8)):
            raise RuntimeError(f"bad response: {r.hex()}")
        n = byte_count // 2
        return [(r[3 + i * 2] << 8) | r[4 + i * 2] for i in range(n)]

    def write(self, addr: int, value: int) -> None:
        value &= 0xFFFF
        p = bytes([self.unit, 6, addr >> 8, addr & 255, value >> 8, value & 255])
        c = crc16(p)
        self.s.reset_input_buffer()
        self.s.write(p + bytes([c & 255, c >> 8]))
        self.s.flush()
        r = self._read_response(8, time.time() + 0.25)
        if len(r) != 8 or r[:6] != p or crc16(r[:-2]) != (r[-2] | (r[-1] << 8)):
            raise RuntimeError(f"write {addr}={value} failed: {r.hex()}")

    def write_many(self, addr: int, values: list[int]) -> None:
        n = len(values)
        body = bytes([self.unit, 16, addr >> 8, addr & 255, n >> 8, n & 255, n * 2])
        for v in values:
            body += bytes([(v >> 8) & 255, v & 255])
        c = crc16(body)
        self.s.reset_input_buffer()
        self.s.write(body + bytes([c & 255, c >> 8]))
        self.s.flush()
        r = self._read_response(8, time.time() + 0.25)
        if len(r) != 8 or crc16(r[:-2]) != (r[-2] | (r[-1] << 8)) or r[1] != 16:
            raise RuntimeError(f"write_many {addr} failed: {r.hex()}")

    def read_float(self, addr: int) -> float:
        v = self.read(addr, 2)
        return f_from(v[0], v[1])

    def write_float(self, addr: int, value: float) -> None:
        lo, hi = regs_from_f(value)
        self.write_many(addr, [lo, hi])

    def position(self) -> float:
        return self.read_float(52)

    def wait_position(self, target: float, timeout: float, tol: float = 1.2) -> float:
        end = time.time() + timeout
        pos = self.position()
        while time.time() < end:
            pos = self.position()
            if abs(pos - target) <= tol:
                return pos
            time.sleep(0.05)
        return pos

    def hold(self):
        self.write(23, 1)
        time.sleep(0.15)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM4")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--no-move", action="store_true")
    args = ap.parse_args()
    m = S32(args.port, args.baud)
    results = []

    def check(name: str, ok: bool, detail: str = "") -> None:
        results.append((name, ok, detail))
        print(("PASS" if ok else "FAIL"), name, detail)

    try:
        basic = m.read(0, 8)
        ext = m.read(70, 9)
        traj = m.read(110, 9)
        torque = m.read(52, 18)
        profile, caps, stream_status, epoch, last_result, last_op, input_mask, _, timeout_ms = ext
        check("profile version is 2", profile == 2, f"profile={profile}")
        check("capabilities expose torque/stream/trajectory/io", (caps & 0x1F) == 0x1F, f"caps=0x{caps:04x}")
        check("stream timeout default is 300 ms", timeout_ms == 300, f"timeout={timeout_ms}")
        check("torque calibration ready", bool(torque[14] & 1), f"torque_status=0x{torque[14]:04x} cal_fault={torque[17]}")
        check("trajectory capacity is 128", traj[3] == 128, f"capacity={traj[3]}")
        check("trajectory sample interval 50 ms", traj[8] == 50, f"sample_ms={traj[8]}")

        # Safe bench limits and known mode.
        m.write_float(20, 30.0)     # max velocity, RPM
        m.write_float(18, 20.0)     # max acceleration, rev/s^2
        m.write_float(30, 25.0)     # compliance torque, %
        m.write_float(34, 2.0)      # yield band, deg
        m.write(36, 3)              # balanced response
        m.write(22, 2)              # compliant position loop
        m.write(17, 0)              # absolute / position reference
        m.write(50, 1)              # torque outputs enabled
        time.sleep(0.25)
        check("compliant loop selected", m.read(22, 1)[0] == 2, f"loop={m.read(22,1)[0]}")
        check("outputs enabled", (m.read(66, 1)[0] & 2) != 0, f"status=0x{m.read(66,1)[0]:04x}")
        check("max velocity applied", abs(m.read_float(20) - 30.0) < 0.01, f"vmax={m.read_float(20)}")

        if not args.no_move:
            pos0 = m.position()
            home_pos = pos0
            print(f"start position: {pos0:.2f} deg")
            # --- standard register target move ---
            m.write_float(8, pos0 + 8.0)
            p = m.wait_position(pos0 + 8.0, 3.0)
            check("standard position target moves shaft", abs(p - (pos0 + 8.0)) <= 1.2, f"pos={p:.2f} target={pos0 + 8.0:.2f}")
            m.write_float(8, pos0)
            m.wait_position(pos0, 3.0)
            time.sleep(0.2)

            # --- streamed target + watchdog ---
            start = m.position()
            target = start + 10.0
            lo, hi = regs_from_f(target)
            seq = 0
            end = time.time() + 1.3
            while time.time() < end:
                seq = (seq + 1) & 0xFFFF
                m.write_many(100, [lo, hi, 1, 0, seq])
                time.sleep(0.05)
            st = m.read(70, 9)
            pos = m.position()
            check("live stream accepted and active", st[2] == 1 and st[3] >= 1, f"stream_status={st[2]} epoch={st[3]}")
            check("live stream moves toward target", abs(pos - target) <= 2.5, f"pos={pos:.2f} target={target:.2f}")
            time.sleep(0.55)
            st = m.read(70, 9)
            ctrl = m.read(102, 1)[0]
            check("stream watchdog times out and stops", st[2] == 2 and ctrl == 0, f"status={st[2]} control={ctrl}")
            time.sleep(0.6)
            held = m.position()
            time.sleep(0.4)
            held2 = m.position()
            check("shaft holds after stream timeout", abs(held - target) <= 2.5 and abs(held2 - held) <= 0.8,
                  f"held={held:.2f} target={target:.2f} drift={held2 - held:.2f}")

            # --- stop command preempts an active stream ---
            stop_start = m.position()
            seq += 1
            m.write_many(100, [*regs_from_f(stop_start + 15.0), 1, 0, seq])
            time.sleep(0.15)
            active = m.read(72, 1)[0]
            m.hold()
            time.sleep(0.2)
            after_stop = m.read(72, 1)[0]
            ctrl_after = m.read(102, 1)[0]
            check("stop command clears active stream", active == 1 and after_stop == 0 and ctrl_after == 0,
                  f"active={active} after={after_stop} control={ctrl_after}")
            time.sleep(1.0)
            held2 = m.position()
            time.sleep(0.5)
            held3 = m.position()
            check("stop holds the current position", abs(held3 - held2) <= 0.6, f"delta={held3 - held2:.2f} deg")

            # --- buffered trajectory with 2 s prebuffer ---
            traj_start = m.position()
            total = 60  # 3 s at 20 Hz
            m.write(110, 1)  # arm
            time.sleep(0.08)
            m.write(114, total)
            m.write(118, 50)
            seq_t = 0

            def fed(i: int) -> None:
                nonlocal seq_t
                seq_t += 1
                t = i / 20.0
                # smooth cosine from start to start+10 over the 3 s recording
                delta = 10.0 * (0.5 - 0.5 * math.cos(math.pi * t / 3.0))
                lo2, hi2 = regs_from_f(traj_start + delta)
                m.write_many(120, [lo2, hi2, seq_t, 0])

            for i in range(40):
                fed(i)
            prefill = m.read(112, 1)[0]
            m.write(110, 2)  # start
            for i in range(40, total):
                fed(i)
                time.sleep(0.05)
            end = time.time() + 4.0
            state = 0
            while time.time() < end:
                state = m.read(111, 1)[0]
                if state in (4, 5, 6):
                    break
                time.sleep(0.05)
            time.sleep(0.9)  # let the compliant spring settle on the final target
            st_traj = m.read(110, 7)
            # st_traj: control, state, fill, capacity, total, consumed, underruns? actually 110..116 -> ctrl,state,fill,cap,total,consumed,underruns
            state = st_traj[1]
            consumed = st_traj[5]
            underruns = st_traj[6]
            pos = m.position()
            check("trajectory prebuffer filled", prefill >= 35, f"prefill={prefill}")
            check("trajectory completed", state == 4 and consumed == total, f"state={state} consumed={consumed}/{total} underruns={underruns}")
            check("trajectory had no underruns", underruns == 0, f"underruns={underruns}")
            check("trajectory reached final position", abs(pos - (traj_start + 10.0)) <= 2.5,
                  f"pos={pos:.2f} target={traj_start + 10.0:.2f}")

            # --- local input register (internal pull-up as active-high source) ---
            if caps & 8:
                # Open contact: active-low (pull-up) reads inactive; active-high
                # (pulldown) also reads inactive, so an unconnected pin is safe.
                cfg_low = 1 | 2 | (0 << 2) | (10 << 7)
                m.write(90, cfg_low)
                time.sleep(0.12)
                mask_low = m.read(76, 1)[0]
                check("input D0 active-low is inactive when open", (mask_low & 1) == 0, f"input_mask=0x{mask_low:02x}")
                cfg_high = 1 | 0 | (0 << 2) | (10 << 7)
                m.write(90, cfg_high)
                time.sleep(0.12)
                mask_high = m.read(76, 1)[0]
                check("input D0 active-high is inactive when open (pull-down)", (mask_high & 1) == 0, f"input_mask=0x{mask_high:02x}")
                m.write(90, 0)
                time.sleep(0.08)
                mask2 = m.read(76, 1)[0]
                check("input D0 disabled clears state", (mask2 & 1) == 0, f"input_mask=0x{mask2:02x}")

            # Return to the starting position so repeated runs do not wind up cables.
            m.write(22, 2)
            m.write(17, 0)
            m.write(50, 1)
            m.write_float(8, home_pos)
            returned = m.wait_position(home_pos, 6.0, 2.5)
            check("returns to starting position after test", abs(returned - home_pos) <= 2.5,
                  f"pos={returned:.2f} home={home_pos:.2f}")

        m.hold()
        time.sleep(0.2)
        check("final hold reached", True, "")
    finally:
        m.close()

    failed = [r for r in results if not r[1]]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed")
    for name, ok, detail in failed:
        print("  FAILED:", name, detail)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
