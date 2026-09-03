#!/usr/bin/env python3
"""Pre-flight and mid-session control of Weecorders over BLE.

Devices advertise as WEEC-<deviceid> with the Nordic UART Service.
Commands (device side: firmware/src/ble_ctrl.c):

    STATUS          -> "key=value ..." line
    START [epoch]   -> begin recording (we send the current wall-clock)
    STOP            -> finalize session, return to idle
    IDENT [seconds] -> flash the identify LED chase pattern

Usage:
    python weecorder_ble.py scan
    python weecorder_ble.py status --all            # every WEEC-* in range
    python weecorder_ble.py status WEEC-1a2b3c4d
    python weecorder_ble.py start --all             # pre-flight then deploy
    python weecorder_ble.py stop WEEC-1a2b3c4d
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
    for cmd in ("status", "start", "stop", "ident"):
        p = sub.add_parser(cmd)
        p.add_argument("name", nargs="?", help="device name, e.g. WEEC-1a2b3c4d")
        p.add_argument("--all", action="store_true",
                       help="apply to every WEEC-* in range")
        if cmd == "ident":
            p.add_argument("--seconds", type=int, default=10)
    args = ap.parse_args()

    if args.command == "scan":
        devices = asyncio.run(find_devices())
        if not devices:
            print("No Weecorders in range.")
        for d in devices:
            print(f"{d.name}  ({d.address})")
        return

    targets = resolve_targets(args)
    command = {
        "status": "STATUS",
        "start": f"START {int(time.time())}",
        "stop": "STOP",
        "ident": f"IDENT {getattr(args, 'seconds', 10)}",
    }[args.command]
    asyncio.run(run_on(targets, command, args.command))


if __name__ == "__main__":
    main()
