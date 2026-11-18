#!/usr/bin/env python3
"""Offload recordings from a docked Weecorder over USB.

The device enumerates as a CDC-ACM serial port (product string "Weecorder").
Protocol (device side: firmware/src/usb_offload.c):

    -> b"INFO\n"                  <- text "key=value" lines, ends with "OK"
    -> b"READ <sector> <count>\n" <- b"DATA" + u32le nbytes + payload + u32le crc32
                                     (count <= 64 sectors)
    -> b"ERASE\n"                 <- "OK"

Sending any command stops an in-progress recording and finalizes the session,
so only run this with the backpack in the dock, not on a bird.

Usage:
    python weecorder_offload.py list
    python weecorder_offload.py info     [--port COM7]
    python weecorder_offload.py download [--port COM7] [--out DIR] [--erase]
    python weecorder_offload.py erase    [--port COM7]

Each session is saved as weec_<deviceid>_s<idx>.wee — the session header
sector followed by the raw data sectors — ready for weecorder_parse.py.
"""

import argparse
import pathlib
import sys
import time
import zlib

try:
    import serial
    from serial.tools import list_ports
except ImportError:
    sys.exit("pyserial is required: pip install pyserial")

SECTOR = 512
CHUNK_SECTORS = 64  # must match MAX_READ_SECTORS in usb_offload.c
USB_VID = 0x1209


def find_ports():
    """Return serial ports that look like Weecorders."""
    hits = []
    for p in list_ports.comports():
        if (p.product and "weecorder" in p.product.lower()) or p.vid == USB_VID:
            hits.append(p)
    return hits


def open_port(port_arg):
    if port_arg:
        return serial.Serial(port_arg, timeout=5)
    ports = find_ports()
    if not ports:
        sys.exit("No Weecorder found; specify --port")
    if len(ports) > 1:
        names = ", ".join(p.device for p in ports)
        sys.exit(f"Multiple Weecorders found ({names}); specify --port")
    return serial.Serial(ports[0].device, timeout=5)


class Weecorder:
    def __init__(self, ser):
        self.ser = ser

    def _read_exact(self, n):
        data = bytearray()
        while len(data) < n:
            piece = self.ser.read(n - len(data))
            if not piece:
                raise IOError(f"timeout: got {len(data)}/{n} bytes")
            data.extend(piece)
        return bytes(data)

    def info(self):
        self.ser.reset_input_buffer()
        self.ser.write(b"INFO\n")
        meta, sessions = {}, []
        while True:
            line = self.ser.readline().decode(errors="replace").strip()
            if not line:
                raise IOError("timeout waiting for INFO response")
            if line == "OK":
                return meta, sessions
            if line == "ERR":
                raise IOError("device rejected INFO")
            fields = dict(kv.split("=", 1) for kv in line.split()[1:])
            if line.startswith("WEEC "):
                meta = fields
            elif line.startswith("session "):
                sessions.append({k: int(v, 0) if k != "device" else v
                                 for k, v in fields.items()})

    def read_sectors(self, start, count, retries=3):
        assert 1 <= count <= CHUNK_SECTORS
        for attempt in range(retries):
            self.ser.write(f"READ {start} {count}\n".encode())
            try:
                header = self._read_exact(8)
                if header[:4] != b"DATA":
                    raise IOError(f"bad response header: {header!r}")
                nbytes = int.from_bytes(header[4:8], "little")
                payload = self._read_exact(nbytes)
                crc = int.from_bytes(self._read_exact(4), "little")
                if zlib.crc32(payload) != crc:
                    raise IOError("CRC mismatch")
                return payload
            except IOError as e:
                if attempt == retries - 1:
                    raise
                print(f"  retry {start}+{count}: {e}", file=sys.stderr)
                self.ser.reset_input_buffer()
                time.sleep(0.2)

    def erase(self):
        self.ser.write(b"ERASE\n")
        reply = self.ser.readline().decode(errors="replace").strip()
        if reply != "OK":
            raise IOError(f"erase failed: {reply!r}")


def cmd_list(_args):
    ports = find_ports()
    if not ports:
        print("No Weecorders found.")
    for p in ports:
        print(f"{p.device}  serial={p.serial_number}  ({p.description})")


def cmd_info(args):
    dev = Weecorder(open_port(args.port))
    meta, sessions = dev.info()
    print(f"Device {meta.get('device')} — {int(meta.get('sectors', 0)):,} sectors, "
          f"{len(sessions)} session(s)")
    for s in sessions:
        mib = s["len"] * SECTOR / 2**20
        print(f"  session {s['idx']}: start={s['start']} len={s['len']} sectors "
              f"({mib:.1f} MiB)")


def cmd_download(args):
    dev = Weecorder(open_port(args.port))
    meta, sessions = dev.info()
    device_id = meta.get("device", "unknown")
    out_dir = pathlib.Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)

    wanted = set(args.session or [])
    if wanted:
        missing = wanted - {s["idx"] for s in sessions}
        if missing:
            sys.exit(f"no such session(s) on the device: {sorted(missing)}")
        sessions = [s for s in sessions if s["idx"] in wanted]

    for s in sessions:
        # Header sector + data sectors, contiguous on disk.
        first, total = s["start"], 1 + s["len"]
        path = out_dir / f"weec_{device_id}_s{s['idx']:03d}.wee"
        if args.skip_existing and path.exists() and path.stat().st_size == total * SECTOR:
            print(f"  {path.name}: already downloaded, skipping")
            continue
        t0 = time.monotonic()
        with open(path, "wb") as f:
            done = 0
            while done < total:
                n = min(CHUNK_SECTORS, total - done)
                f.write(dev.read_sectors(first + done, n))
                done += n
                if done % (CHUNK_SECTORS * 16) == 0 or done == total:
                    rate = done * SECTOR / (time.monotonic() - t0) / 2**20
                    pct = 100 * done // total
                    print(f"\r  {path.name}: {pct:3d}%  ({rate:.2f} MiB/s)",
                          end="", flush=True)
        print()

    if args.erase:
        dev.erase()
        print("Device session directory erased.")


def cmd_erase(args):
    dev = Weecorder(open_port(args.port))
    if input("Erase the device's session directory? [y/N] ").lower() != "y":
        sys.exit("aborted")
    dev.erase()
    print("Erased.")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="command", required=True)
    sub.add_parser("list").set_defaults(func=cmd_list)
    for name, func in [("info", cmd_info), ("download", cmd_download),
                       ("erase", cmd_erase)]:
        p = sub.add_parser(name)
        p.add_argument("--port", help="serial port (auto-detected if unique)")
        if name == "download":
            p.add_argument("--out", default=".", help="output directory")
            p.add_argument("--session", type=int, action="append", metavar="N",
                           help="download only session N (repeatable; default: all)")
            p.add_argument("--skip-existing", action="store_true",
                           help="skip sessions whose .wee file is already complete in --out")
            p.add_argument("--erase", action="store_true",
                           help="erase device after successful download")
        p.set_defaults(func=func)
    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
