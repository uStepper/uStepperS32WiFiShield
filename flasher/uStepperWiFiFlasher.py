#!/usr/bin/env python3
"""uStepper S32 WiFi Shield factory flasher.

GUI: pick the COM port and press Flash. CLI:
  python uStepperWiFiFlasher.py --port COM28 --yes
  python uStepperWiFiFlasher.py --port COM28 --firmware path.bin --yes

Flashes the complete 4 MB factory image at 0x0 to an ESP32-C3, then verifies
and restarts it. A wrong chip is rejected by esptool before any flash write.
"""
from __future__ import annotations

import argparse
import contextlib
import queue
import re
import sys
import threading
import time
from pathlib import Path

try:
    import serial.tools.list_ports  # type: ignore
except Exception:  # pragma: no cover - optional for CLI tests
    serial = None

APP_TITLE = "uStepper S32 WiFi Shield Flasher"
VERSION = "2.0.0"
BAUD = "460800"
PROGRESS_RE = re.compile(r"\((\d+)\s*%\)")


def app_dir() -> Path:
    if getattr(sys, "frozen", False):
        return Path(getattr(sys, "_MEIPASS", Path(sys.executable).parent))
    return Path(__file__).resolve().parent


def default_firmware() -> Path | None:
    for folder in (app_dir() / "firmware", app_dir().parent.parent / "dist" / "firmware"):
        if folder.is_dir():
            files = sorted(folder.glob("*factory.bin"))
            if files:
                return files[-1]
    return None


class Capture:
    def __init__(self, callback=None):
        self.buffer = ""
        self.callback = callback

    def write(self, text):
        self.buffer += text
        if self.callback:
            self.callback(text)
        return len(text) if isinstance(text, str) else 0

    def flush(self):
        pass

    def isatty(self):
        return True

    @property
    def encoding(self):
        return "utf-8"


def esptool_args(port: str, firmware: Path, baud: str = BAUD) -> list[str]:
    return [
        "--chip", "esp32c3", "--port", port, "--baud", baud,
        "--before", "default_reset", "--after", "hard_reset",
        "write-flash", "-z",
        "--flash-mode", "dio", "--flash-freq", "80m", "--flash-size", "4MB",
        "0x0", str(firmware),
    ]


def flash_sync(port: str, firmware: Path, baud: str = BAUD, output=None) -> bool:
    from esptool import main as esptool_main

    cap = Capture(output)
    old_out, old_err = sys.stdout, sys.stderr
    try:
        sys.stdout = cap
        sys.stderr = cap
        try:
            esptool_main(esptool_args(port, firmware, baud))
        except SystemExit:
            pass
        except Exception as e:  # noqa: BLE001
            cap.write(f"\nError: {e}\n")
    finally:
        sys.stdout, sys.stderr = old_out, old_err
    return "Hash of data verified" in cap.buffer


def ensure_console() -> None:
    """A --windowed PyInstaller build has no stdout; attach to a parent console
    or allocate one so command-line use still reports progress and errors."""
    if sys.stdout is not None:
        return
    try:
        import ctypes
        k32 = ctypes.windll.kernel32
        if not k32.AttachConsole(-1):
            k32.AllocConsole()
        sys.stdout = open("CONOUT$", "w", encoding="utf-8", buffering=1)
        sys.stderr = open("CONOUT$", "w", encoding="utf-8", buffering=1)
        sys.stdin = open("CONIN$", "r", encoding="utf-8")
    except Exception:
        pass


def run_cli(args) -> int:
    ensure_console()
    real_stdout = sys.stdout
    fw = Path(args.firmware) if args.firmware else default_firmware()
    if not fw or not fw.is_file():
        print("ERROR: firmware factory .bin not found. Pass --firmware.")
        return 2
    print(f"Port: {args.port}\nFirmware: {fw}\n")
    if not args.yes:
        answer = input(f"Flash {fw.name} to {args.port} at 0x0? [y/N] ").strip().lower()
        if answer not in ("y", "yes"):
            print("Cancelled.")
            return 1
    ok = flash_sync(args.port, fw, args.baud, output=lambda s: real_stdout.write(s) or real_stdout.flush())
    print("\nSUCCESS: flash completed and verified" if ok else "\nFAILED: flash not verified")
    return 0 if ok else 1


def list_ports():
    ports = []
    try:
        for p in serial.tools.list_ports.comports():
            label = f"{p.device} — {p.description}"
            ports.append((p.device, label))
    except Exception:
        pass
    return ports


def run_gui() -> int:
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk

    BG = "#0B0B0C"; CARD = "#17171A"; TEXT = "#F4F4F1"; MUTED = "#A8A8A8"; RED = "#E94341"

    root = tk.Tk()
    root.title(APP_TITLE)
    root.configure(bg=BG)
    root.geometry("760x640")
    root.minsize(680, 560)

    style = ttk.Style(root)
    try:
        style.theme_use("clam")
    except Exception:
        pass
    style.configure("TFrame", background=BG)
    style.configure("Card.TFrame", background=CARD)
    style.configure("TLabel", background=BG, foreground=TEXT, font=("Segoe UI", 10))
    style.configure("Card.TLabel", background=CARD, foreground=TEXT, font=("Segoe UI", 10))
    style.configure("Muted.TLabel", background=CARD, foreground=MUTED, font=("Segoe UI", 9))
    style.configure("Title.TLabel", background=BG, foreground=TEXT, font=("Segoe UI Semibold", 20))
    style.configure("Kicker.TLabel", background=BG, foreground=RED, font=("Consolas", 9, "bold"))
    style.configure("TCombobox", fieldbackground=CARD, background=CARD, foreground=TEXT, arrowcolor=RED)
    style.configure("Accent.TButton", background=RED, foreground=BG, font=("Segoe UI Semibold", 11), padding=(16, 10), borderwidth=0)
    style.map("Accent.TButton", background=[("active", "#ff5a58"), ("disabled", "#5a2a2a")], foreground=[("disabled", "#9a7a7a")])
    style.configure("Quiet.TButton", background=CARD, foreground=TEXT, font=("Segoe UI", 9), padding=(10, 7), borderwidth=0)
    style.map("Quiet.TButton", background=[("active", "#29292e")])
    style.configure("Flash.Horizontal.TProgressbar", troughcolor="#252529", background=RED, bordercolor="#252529", lightcolor=RED, darkcolor=RED)

    frame = ttk.Frame(root, padding=26)
    frame.pack(fill="both", expand=True)
    ttk.Label(frame, text="USTEPPER S32 WIFI SHIELD", style="Kicker.TLabel").pack(anchor="w")
    ttk.Label(frame, text="Firmware flasher", style="Title.TLabel").pack(anchor="w", pady=(2, 4))
    ttk.Label(frame, text="One factory image. No filesystem upload step.", style="TLabel", foreground=MUTED).pack(anchor="w", pady=(0, 18))

    card = ttk.Frame(frame, style="Card.TFrame", padding=20)
    card.pack(fill="x")
    ttk.Label(card, text="1 · USB connection", style="Muted.TLabel").grid(row=0, column=0, columnspan=3, sticky="w")
    port_var = tk.StringVar()
    port_combo = ttk.Combobox(card, textvariable=port_var, state="readonly", width=52)
    port_combo.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(8, 0))
    ports = []
    port_devices = []

    def refresh_ports():
        nonlocal ports, port_devices
        ports = list_ports()
        port_devices = [d for d, _ in ports]
        port_combo["values"] = [lbl for _, lbl in ports] or ["No serial ports found"]
        if ports and port_var.get() not in [lbl for _, lbl in ports]:
            preferred = next((lbl for d, lbl in ports if d.upper() == "COM28"), ports[0][1])
            port_var.set(preferred)
        elif not ports:
            port_var.set("No serial ports found")

    ttk.Button(card, text="Refresh", style="Quiet.TButton", command=refresh_ports).grid(row=1, column=2, sticky="e", padx=(10, 0), pady=(8, 0))

    ttk.Label(card, text="2 · Firmware image", style="Muted.TLabel").grid(row=2, column=0, columnspan=3, sticky="w", pady=(18, 0))
    fw_var = tk.StringVar()
    fw_entry = ttk.Entry(card, textvariable=fw_var, width=62)
    fw_entry.grid(row=3, column=0, columnspan=2, sticky="ew", pady=(8, 0))
    default_fw = default_firmware()
    if default_fw:
        fw_var.set(str(default_fw))

    def browse():
        path = filedialog.askopenfilename(title="Select factory firmware", filetypes=[("Firmware image", "*.bin"), ("All files", "*.*")])
        if path:
            fw_var.set(path)

    ttk.Button(card, text="Browse", style="Quiet.TButton", command=browse).grid(row=3, column=2, sticky="e", padx=(10, 0), pady=(8, 0))
    card.columnconfigure(0, weight=1)
    card.columnconfigure(1, weight=1)

    info = ttk.Label(card, text="Target: ESP32-C3 · writes the complete factory image at flash address 0x0 · settings and saved motions are erased. Use WiFi update to keep them.", style="Muted.TLabel", wraplength=640, justify="left")
    info.grid(row=4, column=0, columnspan=3, sticky="w", pady=(12, 0))

    bar = ttk.Progressbar(frame, style="Flash.Horizontal.TProgressbar", maximum=100)
    bar.pack(fill="x", pady=(18, 8))
    status_var = tk.StringVar(value="Ready. Put the shield in download mode if the port does not answer: hold BOOT, press RESET, release BOOT.")
    status = ttk.Label(frame, textvariable=status_var, style="TLabel", wraplength=700, justify="left")
    status.pack(anchor="w")

    log = tk.Text(frame, height=12, bg=CARD, fg=TEXT, insertbackground=TEXT, relief="flat", font=("Consolas", 9), padx=10, pady=8)
    log.pack(fill="both", expand=True, pady=(12, 10))

    buttons = ttk.Frame(frame)
    buttons.pack(fill="x")
    flash_btn = ttk.Button(buttons, text="Flash firmware", style="Accent.TButton")
    flash_btn.pack(side="right")
    ttk.Label(buttons, text=f"v{VERSION} · local tool · no cloud", style="TLabel", foreground=MUTED).pack(side="left")

    q: queue.Queue = queue.Queue()
    worker = {"thread": None}

    def append_log(text):
        log.insert("end", text)
        log.see("end")

    def pump():
        try:
            while True:
                kind, payload = q.get_nowait()
                if kind == "text":
                    append_log(payload)
                    m = PROGRESS_RE.search(payload)
                    if m:
                        bar["value"] = int(m.group(1))
                elif kind == "done":
                    ok = payload
                    bar["value"] = 100 if ok else bar["value"]
                    flash_btn.configure(state="normal")
                    refresh_ports_disabled(False)
                    status_var.set("Done — firmware verified and the shield is restarting. Join the uStepper hotspot." if ok else "Flashing failed. Check the cable/port, try download mode, and see the log above.")
                    if ok:
                        messagebox.showinfo(APP_TITLE, "Firmware flashed and verified.\n\nThe shield restarts into setup mode with an open hotspot named uStepper-XXXXXX.")
                    else:
                        messagebox.showerror(APP_TITLE, "Flashing did not complete successfully.\n\nHold BOOT, press and release RESET, release BOOT, then try again.")
        except queue.Empty:
            pass
        root.after(60, pump)

    def refresh_ports_disabled(disabled):
        port_combo.configure(state="disabled" if disabled else "readonly")

    def start_flash():
        if worker["thread"] and worker["thread"].is_alive():
            return
        label = port_var.get()
        if label not in [l for _, l in ports]:
            messagebox.showerror(APP_TITLE, "Select a serial port first.")
            return
        port = dict(zip([l for _, l in ports], port_devices))[label]
        fw = Path(fw_var.get())
        if not fw.is_file():
            messagebox.showerror(APP_TITLE, "Select the factory .bin file first.")
            return
        if not messagebox.askyesno(APP_TITLE, f"Flash {fw.name}\nto {port} (ESP32-C3 only)?\n\nThis replaces firmware, settings and saved motions."):
            return
        bar["value"] = 0
        log.delete("1.0", "end")
        flash_btn.configure(state="disabled")
        refresh_ports_disabled(True)
        status_var.set(f"Flashing on {port}…")

        def run():
            class QCap(Capture):
                def write(self, text):
                    q.put(("text", text))
                    return Capture.write(self, text)

            old_out, old_err = sys.stdout, sys.stderr
            cap = QCap()
            try:
                sys.stdout = cap
                sys.stderr = cap
                from esptool import main as esptool_main
                try:
                    esptool_main(esptool_args(port, fw))
                except SystemExit:
                    pass
                except Exception as e:  # noqa: BLE001
                    q.put(("text", f"\nError: {e}\n"))
            finally:
                sys.stdout, sys.stderr = old_out, old_err
            ok = "Hash of data verified" in cap.buffer
            q.put(("done", ok))

        t = threading.Thread(target=run, daemon=True)
        worker["thread"] = t
        t.start()

    flash_btn.configure(command=start_flash)
    refresh_ports()
    root.after(60, pump)
    root.mainloop()
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=APP_TITLE)
    parser.add_argument("--port")
    parser.add_argument("--firmware")
    parser.add_argument("--baud", default=BAUD)
    parser.add_argument("--yes", action="store_true")
    args = parser.parse_args()
    if args.port:
        return run_cli(args)
    return run_gui()


if __name__ == "__main__":
    sys.exit(main())
