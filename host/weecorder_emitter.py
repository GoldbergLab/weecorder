#!/usr/bin/env python3
"""Control the IR sync emitter (an Arduino running
firmware/sync_emitter/sync_emitter.ino) over its USB serial port.

    python weecorder_emitter.py detect            # find it, print its state
    python weecorder_emitter.py status
    python weecorder_emitter.py start             # frame counter restarts at 0
    python weecorder_emitter.py stop
    python weecorder_emitter.py raw STATUS        # any command, raw reply
    ... [--port COM5]                             # skip the search

The emitter starts by itself at power-up; START is only needed after a STOP
or to restart the counter at 0. A start always begins at frame 0.

The port is opened with DTR and RTS low. An Arduino Uno resets when DTR is
asserted at open (that is how the IDE's uploader gets into the bootloader),
and a reset restarts the sketch, i.e. the frame counter, in the middle of
whatever the backpacks are recording. With DTR low the board is untouched
(verified 2026-11-18 on the lab's Uno). Do not open the port with another
tool while a session is running.
"""
from __future__ import annotations

import argparse
import sys
import time

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # pragma: no cover
    sys.exit("pyserial is required: pip install pyserial")

BAUD = 115200
IDENT = "WEECORDER-SYNC-EMITTER"
ARDUINO_VIDS = {0x2341, 0x2A03}   # Arduino SA, Arduino.org (the lab's Uno is 2A03:0043)
BACKPACK_VID = 0x1209             # a docked backpack; never send it anything from here
FRAME_S = 0.32                    # one frame of the 100 bit/s code


class EmitterError(Exception):
    pass


def candidate_ports():
    """Serial ports that look like an Arduino (by USB vendor or description).
    Backpacks (VID 0x1209) never match."""
    out = []
    for p in list_ports.comports():
        if p.vid in ARDUINO_VIDS or "arduino" in (p.description or "").lower():
            out.append(p)
    return sorted(out, key=lambda p: p.device)


def parse_status(line: str) -> dict:
    """'running=1 frame=1234 up_s=56' -> {'running': True, 'frame': 1234, 'up_s': 56}"""
    out = {}
    for tok in line.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            try:
                out[k] = int(v)
            except ValueError:
                out[k] = v
    if "running" not in out or "frame" not in out:
        raise EmitterError(f"unexpected STATUS reply {line!r}")
    out["running"] = bool(out["running"])
    return out


class Emitter:
    """One open port to the emitter. Opened with DTR/RTS low so the Arduino
    does not reset (see module docstring)."""

    def __init__(self, port: str, timeout: float = 1.0):
        s = serial.Serial()
        s.port = port
        s.baudrate = BAUD
        s.timeout = timeout
        s.write_timeout = timeout
        s.dtr = False
        s.rts = False
        s.open()
        self.ser = s
        self.port = port
        # Opening the port puts a glitch byte on the Arduino's receive line (seen on
        # the lab's Uno); a bare newline ends that garbage line (the sketch answers
        # "ERR unknown" or nothing) before the first real command.
        time.sleep(0.05)
        self.ser.write(b"\n")
        self.ser.flush()
        time.sleep(0.1)
        self.ser.reset_input_buffer()

    def close(self):
        self.ser.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def command(self, cmd: str, tries: int = 3) -> str:
        """Send one line, return the one-line reply (stripped)."""
        for _ in range(tries):
            self.ser.reset_input_buffer()
            self.ser.write(cmd.strip().encode("ascii") + b"\n")
            self.ser.flush()
            line = self.ser.readline().decode("ascii", errors="replace").strip()
            if line:
                return line
        raise EmitterError(f"{self.port}: no reply to {cmd!r} (not the emitter sketch, or an old one "
                           f"without serial control: upload firmware/sync_emitter/sync_emitter.ino)")

    def identify(self) -> str:
        r = self.command("ID")
        if not r.startswith(IDENT):
            raise EmitterError(f"{self.port}: answered {r!r} to ID, not an emitter")
        return r

    def status(self) -> dict:
        return parse_status(self.command("STATUS"))

    def start(self) -> str:
        r = self.command("START")
        if not r.startswith("OK"):
            raise EmitterError(f"{self.port}: START answered {r!r}")
        return r

    def stop(self) -> str:
        r = self.command("STOP")
        if not r.startswith("OK"):
            raise EmitterError(f"{self.port}: STOP answered {r!r}")
        return r


def detect(port: str | None = None, timeout: float = 1.0) -> dict:
    """Find the emitter. Returns {'port', 'ident', 'status', 'description'};
    raises EmitterError with the reason when nothing answers."""
    if port:
        cands = [p for p in list_ports.comports() if p.device.upper() == port.upper()]
        if not cands:
            raise EmitterError(f"{port}: no such serial port")
        if cands[0].vid == BACKPACK_VID:
            # Never talk to a backpack: its first USB command finalizes a recording and
            # leaves it in offload mode until it is rebooted or undocked.
            raise EmitterError(f"{port}: that is a backpack (Weecorder USB), not the emitter")
    else:
        cands = candidate_ports()
        if not cands:
            raise EmitterError("no Arduino-like serial port: is the emitter's Arduino plugged into this computer "
                               "with a data cable?")
    problems = []
    for p in cands:
        try:
            with Emitter(p.device, timeout=timeout) as em:
                ident = em.identify()
                st = em.status()
                return {"port": p.device, "ident": ident, "status": st, "description": p.description or ""}
        except (serial.SerialException, OSError) as e:
            problems.append(f"{p.device}: cannot open ({e}); another program (Arduino IDE serial monitor?) "
                            "may hold it")
        except EmitterError as e:
            problems.append(str(e))
    raise EmitterError("; ".join(problems))


def status_text(st: dict) -> str:
    if st["running"]:
        return f"running, frame {st['frame']} ({st['frame'] * FRAME_S:.0f} s since start), up {st.get('up_s', '?')} s"
    return f"stopped (counter frozen at {st['frame']}), up {st.get('up_s', '?')} s"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("cmd", choices=["detect", "status", "start", "stop", "raw"])
    ap.add_argument("arg", nargs="?", help="raw: the command line to send")
    ap.add_argument("--port", help="serial port (searched for if omitted)")
    a = ap.parse_args(argv)

    try:
        found = detect(a.port)
    except EmitterError as e:
        sys.exit(f"emitter not found: {e}")
    if a.cmd == "detect":
        print(f"{found['port']}: {found['ident']} ({found['description']})")
        print("  " + status_text(found["status"]))
        return
    with Emitter(found["port"]) as em:
        if a.cmd == "status":
            print(status_text(em.status()))
        elif a.cmd == "start":
            print(em.start())
            print("  " + status_text(em.status()))
        elif a.cmd == "stop":
            print(em.stop())
            print("  " + status_text(em.status()))
        elif a.cmd == "raw":
            if not a.arg:
                sys.exit("raw needs a command, e.g. raw STATUS")
            print(em.command(a.arg))


if __name__ == "__main__":
    main()
