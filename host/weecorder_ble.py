#!/usr/bin/env python3
"""Pre-flight and mid-session control of Weecorders over BLE.

Devices advertise as WEEC-<deviceid> with the Nordic UART Service.
Commands (device side: firmware/src/ble_ctrl.c):

    STATUS          -> "key=value ..." line (state, battery, head detect,
                       and the running sensor statistics: audio/IR DC, RMS,
                       min, max in ADC LSB over the last buffer; last IMU
                       accel/gyro words)
    START [epoch]   -> begin recording (we send the current wall-clock)
    STOP            -> finalize session, return to idle
    CHECK           -> ~1.1 s sensor capture streamed back (see
                       weecorder_check.py): plots + PASS/WARN/FAIL verdicts,
                       saved as check_<device>_<time>.npz/.json/.png
    IDENT [seconds] -> flash the identify LED chase pattern
    REBOOT          -> cold reset into idle (refused while recording); the
                       way out of offload mode without undocking

Usage:
    python weecorder_ble.py scan
    python weecorder_ble.py status --all            # every WEEC-* in range
    python weecorder_ble.py status WEEC-1a2b3c4d
    python weecorder_ble.py start --all             # pre-flight then deploy
    python weecorder_ble.py stop WEEC-1a2b3c4d
    python weecorder_ble.py check WEEC-1a2b3c4d      # sensor check with plots
    python weecorder_ble.py check --all --no-show    # every device, PNGs only
    python weecorder_ble.py ident WEEC-1a2b3c4d --seconds 15

Requires bleak: pip install bleak
"""

import argparse
import asyncio
import sys
import time

try:
    from bleak import BleakClient, BleakScanner
except ImportError:
    sys.exit("bleak is required: pip install bleak")

NUS_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"  # write commands here
NUS_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"  # notifications come back
SCAN_S = 6.0
REPLY_TIMEOUT_S = 10.0


async def find_devices(name=None):
    devices = await BleakScanner.discover(timeout=SCAN_S)
    hits = [d for d in devices if d.name and d.name.startswith("WEEC-")]
    if name:
        hits = [d for d in hits if d.name == name]
    return sorted(hits, key=lambda d: d.name)


async def send_command(device, command):
    """Send one command, return the full reply text (through OK/ERR)."""
    reply = asyncio.Queue()

    def on_notify(_char, data):
        reply.put_nowait(bytes(data))

    async with BleakClient(device) as client:
        await client.start_notify(NUS_TX, on_notify)
        await client.write_gatt_char(NUS_RX, command.encode() + b"\n",
                                     response=True)
        chunks = []
        deadline = time.monotonic() + REPLY_TIMEOUT_S
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"{device.name}: no reply to {command!r}")
            chunks.append(await asyncio.wait_for(reply.get(), remaining))
            text = b"".join(chunks).decode(errors="replace")
            if "OK" in text or "ERR" in text:
                return text.strip()


async def run_check(device, out_dir=".", show=True, timeout_s=180.0):
    """CHECK: stream the capture, decode, assess, save, plot. Returns 0/1."""
    import weecorder_check as wc

    rx = wc.SnapReceiver()
    got = asyncio.Event()

    def on_notify(_char, data):
        try:
            if rx.feed(bytes(data)):
                got.set()
        except wc.SnapError as e:
            rx.error = e
            got.set()

    rx.error = None
    t0 = time.monotonic()
    async with BleakClient(device) as client:
        await client.start_notify(NUS_TX, on_notify)
        await client.write_gatt_char(NUS_RX, b"CHECK\n", response=True)
        last = -1
        while not got.is_set():
            if time.monotonic() - t0 > timeout_s:
                raise TimeoutError(f"{device.name}: check did not complete in {timeout_s:.0f} s "
                                   f"({rx.progress * 100:.0f} % received)")
            try:
                await asyncio.wait_for(got.wait(), 1.0)
            except asyncio.TimeoutError:
                pass
            pct = int(rx.progress * 10) * 10
            if pct != last and rx.hdr is not None:
                print(f"\r{device.name}: receiving {pct:3d} %", end="", flush=True)
                last = pct
    print(f"\r{device.name}: received in {time.monotonic() - t0:.1f} s" + " " * 12)
    if rx.error:
        print(f"{device.name}: {rx.error}")
        return 1
    if not rx.crc_ok:
        print(f"{device.name}: CRC mismatch, capture discarded")
        return 1
    snap = wc.decode_snapshot(rx.hdr, rx.body)
    findings = wc.assess(snap)
    return wc.report(snap, findings, device.name, out_dir=out_dir, show=show)


async def run_on(targets, command, label):
    ok = True
    for device in targets:
        try:
            text = await send_command(device, command)
        except Exception as e:
            print(f"{device.name}: FAILED — {e}")
            ok = False
            continue
        body = text.replace("\n", "  ")
        print(f"{device.name}: {body}")
        if "ERR" in text:
            ok = False
    if not ok:
        sys.exit(f"{label}: not all devices succeeded")


def resolve_targets(args):
    name = None if args.all else args.name
    if not args.all and not name:
        sys.exit("specify a device name (WEEC-xxxxxxxx) or --all")
    targets = asyncio.run(find_devices(name))
    if not targets:
        sys.exit("no matching Weecorders found")
    return targets


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = ap.add_subparsers(dest="command", required=True)

    sub.add_parser("scan")
    for cmd in ("status", "start", "stop", "ident", "check", "reboot"):
        p = sub.add_parser(cmd)
        p.add_argument("name", nargs="?", help="device name, e.g. WEEC-1a2b3c4d")
        p.add_argument("--all", action="store_true",
                       help="apply to every WEEC-* in range")
        if cmd == "ident":
            p.add_argument("--seconds", type=int, default=10)
        if cmd == "check":
            p.add_argument("--out", default=".", help="directory for check_*.npz/.json/.png")
            p.add_argument("--no-show", action="store_true", help="save the plots without opening a window")
    args = ap.parse_args()

    if args.command == "scan":
        devices = asyncio.run(find_devices())
        if not devices:
            print("No Weecorders in range.")
        for d in devices:
            print(f"{d.name}  ({d.address})")
        return

    targets = resolve_targets(args)
    if args.command == "check":
        rc = 0
        for device in targets:
            try:
                rc |= asyncio.run(run_check(device, out_dir=args.out, show=not args.no_show))
            except Exception as e:
                print(f"{device.name}: FAILED - {e}")
                rc = 1
        sys.exit(rc)
    command = {
        "status": "STATUS",
        "start": f"START {int(time.time())}",
        "stop": "STOP",
        "ident": f"IDENT {getattr(args, 'seconds', 10)}",
        "reboot": "REBOOT",
    }[args.command]
    asyncio.run(run_on(targets, command, args.command))


if __name__ == "__main__":
    main()
