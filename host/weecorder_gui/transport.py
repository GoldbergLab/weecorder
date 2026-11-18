"""The actual device operations, built on the command-line tools next to the
package. Coroutines take the Job as their first argument for progress.
"""
from __future__ import annotations

import asyncio
import pathlib
import re
import shutil
import subprocess
import sys
import time

HOST_DIR = pathlib.Path(__file__).resolve().parents[1]
if str(HOST_DIR) not in sys.path:
    sys.path.insert(0, str(HOST_DIR))

import weecorder_check as wc  # noqa: E402
import weecorder_emitter as we  # noqa: E402
import weecorder_offload as wo  # noqa: E402
import weecorder_parse as wp  # noqa: E402

NUS_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
NUS_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
SECTOR = 512


# ----------------------------------------------------------------------------
# BLE
# ----------------------------------------------------------------------------
async def ble_scan(job, timeout_s: float = 6.0) -> list[dict]:
    from bleak import BleakScanner

    job.report(f"scanning for {timeout_s:.0f} s")
    found = await BleakScanner.discover(timeout=timeout_s, return_adv=True)
    out = []
    for dev, adv in found.values():
        name = dev.name or adv.local_name or ""
        if name.startswith("WEEC-"):
            out.append({"name": name, "address": dev.address, "rssi": adv.rssi})
    return sorted(out, key=lambda d: d["name"])


async def ble_command(job, address: str, command: str, timeout_s: float = 15.0) -> str:
    """Send one line, collect the reply through OK/ERR."""
    from bleak import BleakClient

    reply = asyncio.Queue()

    def on_notify(_c, data):
        reply.put_nowait(bytes(data))

    job.report(f"{command.split()[0]}: connecting")
    async with BleakClient(address, timeout=20.0) as client:
        await client.start_notify(NUS_TX, on_notify)
        await client.write_gatt_char(NUS_RX, command.encode() + b"\n", response=True)
        chunks = []
        deadline = time.monotonic() + timeout_s
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"no reply to {command!r}")
            chunks.append(await asyncio.wait_for(reply.get(), remaining))
            text = b"".join(chunks).decode(errors="replace")
            if "\nOK" in text or text.startswith("OK") or "ERR" in text:
                return text.strip()


async def ble_check(job, address: str, name: str, out_dir, timeout_s: float = 180.0):
    """CHECK: returns (snap, findings, stem path)."""
    from bleak import BleakClient

    rx = wc.SnapReceiver()
    got = asyncio.Event()
    err = []

    def on_notify(_c, data):
        try:
            if rx.feed(bytes(data)):
                got.set()
        except wc.SnapError as e:
            err.append(e)
            got.set()

    job.report("check: connecting")
    t0 = time.monotonic()
    async with BleakClient(address, timeout=20.0) as client:
        await client.start_notify(NUS_TX, on_notify)
        await client.write_gatt_char(NUS_RX, b"CHECK\n", response=True)
        job.report("check: capturing (1.1 s) ...", -1)
        while not got.is_set():
            if time.monotonic() - t0 > timeout_s:
                raise TimeoutError(f"check did not complete ({rx.progress * 100:.0f} % received)")
            try:
                await asyncio.wait_for(got.wait(), 0.5)
            except asyncio.TimeoutError:
                pass
            if rx.hdr is not None:
                job.report(f"check: receiving {rx.progress * 100:.0f} %", rx.progress)
    if err:
        raise err[0]
    if not rx.crc_ok:
        raise IOError("CRC mismatch on the capture")
    snap = wc.decode_snapshot(rx.hdr, rx.body)
    findings = wc.assess(snap)
    stem = wc.save(snap, findings, out_dir, name)   # the GUI draws and saves the PNG itself
    return snap, findings, stem


# ----------------------------------------------------------------------------
# USB (dock)
# ----------------------------------------------------------------------------
def usb_ports() -> list[dict]:
    """Passive: enumerate Weecorder COM ports without talking to them."""
    out = []
    for p in wo.find_ports():
        out.append({"port": p.device, "serial": p.serial_number or "", "description": p.description or ""})
    return out


def _parse_info_meta(meta: dict) -> dict:
    return {k: v for k, v in meta.items()}


async def usb_info(job, worker, port: str):
    """INFO (finalizes a running session!). Returns (meta dict, sessions list)."""
    def run():
        import serial
        with serial.Serial(port, timeout=5) as ser:
            dev = wo.Weecorder(ser)
            meta, sessions = dev.info()
            # read each session header for its start time / duration
            for s in sessions:
                try:
                    hdr = wp.parse_session_header(dev.read_sectors(s["start"], 1))
                    s["start_epoch"] = hdr.get("start_epoch", 0)
                    s["overruns"] = hdr.get("overruns")
                    s["layout_version"] = hdr.get("layout_version")
                    # rough duration from the sector count (v2: ~99.5 KB/s incl. IMU; v1: 88.2 KB/s)
                    s["duration_est_s"] = s["len"] * SECTOR / (99500.0 if hdr.get("layout_version", 1) >= 2 else 88200.0)
                except Exception as e:  # noqa: BLE001
                    s["header_error"] = str(e)
            return _parse_info_meta(meta), sessions

    job.report(f"{port}: INFO")
    return await worker.blocking(run)


def session_dir_name(s: dict) -> str:
    ep = s.get("start_epoch") or 0
    stamp = time.strftime("%Y%m%d-%H%M%S", time.localtime(ep)) if ep > 0 else "unknown-time"
    return f"{stamp}_s{s['idx']:03d}"


async def usb_offload(job, worker, port: str, device_id: str, sessions: list[dict], data_root,
                      erase_after: bool = False) -> list[pathlib.Path]:
    """Download the given sessions to <data_root>/<id>/<stamp>_sNNN/raw/*.wee."""
    def run():
        import serial
        paths = []
        with serial.Serial(port, timeout=5) as ser:
            dev = wo.Weecorder(ser)
            total_sectors = sum(1 + s["len"] for s in sessions)
            done_all = 0
            t0 = time.monotonic()
            for s in sessions:
                sdir = pathlib.Path(data_root) / device_id / session_dir_name(s) / "raw"
                sdir.mkdir(parents=True, exist_ok=True)
                path = sdir / f"weec_{device_id}_s{s['idx']:03d}.wee"
                first, total = s["start"], 1 + s["len"]
                tmp = path.with_suffix(".wee.part")
                with open(tmp, "wb") as f:
                    done = 0
                    while done < total:
                        n = min(wo.CHUNK_SECTORS, total - done)
                        f.write(dev.read_sectors(first + done, n))
                        done += n
                        done_all += n
                        if done % (wo.CHUNK_SECTORS * 8) == 0 or done == total:
                            rate = done_all * SECTOR / max(time.monotonic() - t0, 1e-3) / 2**20
                            job.report(f"{path.name}: {100 * done // total} %  ({rate:.2f} MiB/s)",
                                       done_all / max(total_sectors, 1))
                tmp.replace(path)
                paths.append(path)
            if erase_after:
                dev.erase()
        return paths

    return await worker.blocking(run)


async def usb_erase(job, worker, port: str):
    def run():
        import serial
        with serial.Serial(port, timeout=5) as ser:
            wo.Weecorder(ser).erase()
    job.report(f"{port}: ERASE")
    return await worker.blocking(run)


# ----------------------------------------------------------------------------
# IR sync emitter (Arduino on USB serial; weecorder_emitter.py)
# ----------------------------------------------------------------------------
emitter_status_text = we.status_text


async def emitter_detect(job, worker, port: str | None = None) -> dict:
    """Find the emitter: {'port', 'ident', 'status', 'description'}. Raises
    EmitterError with the reason when nothing answers."""
    job.report("looking for the IR sync emitter")
    return await worker.blocking(we.detect, port)


async def emitter_command(job, worker, port: str, cmd: str) -> dict:
    """START / STOP / STATUS to the emitter on port; returns the status
    dict afterwards. The port is opened without resetting the Arduino."""
    def run():
        with we.Emitter(port) as em:
            if cmd == "START":
                em.start()
            elif cmd == "STOP":
                em.stop()
            elif cmd != "STATUS":
                raise ValueError(f"unknown emitter command {cmd!r}")
            return em.status()

    job.report(f"emitter {cmd}")
    return await worker.blocking(run)


# ----------------------------------------------------------------------------
# Parsing / quality
# ----------------------------------------------------------------------------
async def parse_session(job, worker, wee_path: pathlib.Path) -> pathlib.Path:
    """weecorder_parse.extract into the session folder (next to raw/)."""
    out_dir = pathlib.Path(wee_path).parent.parent

    def run():
        import contextlib
        import io
        buf = io.StringIO()
        with contextlib.redirect_stderr(buf), contextlib.redirect_stdout(buf):
            wp.extract(pathlib.Path(wee_path), out_dir, csv=False, sync=True)
        return out_dir, buf.getvalue()

    job.report(f"parsing {pathlib.Path(wee_path).name} (this can take a few minutes for a long session)")
    return await worker.blocking(run)


# ----------------------------------------------------------------------------
# Flashing (dock slot 1, J-Link)
# ----------------------------------------------------------------------------
def nrfutil_path() -> str | None:
    cand = shutil.which("nrfutil")
    if cand:
        return cand
    p = pathlib.Path.home() / "nordic-tools" / "nrfutil.exe"
    return str(p) if p.exists() else None


def flash_tool_status() -> str:
    exe = nrfutil_path()
    if not exe:
        return "nrfutil not found (expected on PATH or in ~/nordic-tools)"
    try:
        r = subprocess.run([exe, "device", "--version"], capture_output=True, text=True, timeout=30)
        if r.returncode == 0:
            return f"{exe}: device command {r.stdout.strip().splitlines()[0] if r.stdout.strip() else 'ok'}"
        return f"{exe}: 'device' command missing; run: nrfutil install device"
    except Exception as e:  # noqa: BLE001
        return f"{exe}: {e}"


def probe_status() -> tuple[bool, str]:
    """(connected, message): is a J-Link probe attached? Parses `nrfutil device list`."""
    exe = nrfutil_path()
    if not exe:
        return False, "no nrfutil"
    try:
        r = subprocess.run([exe, "device", "list"], capture_output=True, text=True, timeout=60)
    except Exception as e:  # noqa: BLE001
        return False, f"nrfutil device list failed: {e}"
    out = (r.stdout or "") + (r.stderr or "")
    if "JLinkARM DLL not found" in out:
        return False, "SEGGER J-Link software not installed"
    # entries: a serial number line followed by "Product  J-Link ..." and "Traits  jlink, ..."
    serials, cur = [], None
    for line in out.splitlines():
        s = line.strip()
        if re.fullmatch(r"\d{6,}", s):
            cur = s
        elif cur and s.lower().startswith("traits") and "jlink" in s.lower():
            serials.append(cur)
            cur = None
    if serials:
        return True, "J-Link connected (serial " + ", ".join(serials) + ")"
    return False, "no J-Link detected: the dock's slot-1 debugger is not plugged into this computer"


async def flash_firmware(job, worker, hex_path: pathlib.Path) -> str:
    exe = nrfutil_path()
    if not exe:
        raise FileNotFoundError("nrfutil not found")
    cmd = [exe, "device", "program", "--firmware", str(hex_path),
           "--options", "chip_erase_mode=ERASE_ALL,reset=RESET_SYSTEM", "--traits", "jlink"]

    def run():
        lines = []
        with subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              bufsize=1) as p:
            for line in p.stdout:
                lines.append(line.rstrip())
                job.report(line.strip()[:120], -1)
            p.wait()
            if p.returncode != 0:
                msg = "nrfutil failed:\n" + "\n".join(lines[-15:])
                if any("Timed out waiting for response from worker" in l for l in lines):
                    msg += ("\n\nThis timeout usually means the J-Link EDU's 'Terms of use' dialog is "
                            "waiting for a click: look for a window titled 'J-Link ... - Terms of use' "
                            "(it belongs to JLinkGUIServer.exe and may be behind other windows), accept "
                            "it, then flash again.")
                raise RuntimeError(msg)
        return "\n".join(lines)

    job.report(f"flashing {pathlib.Path(hex_path).name}")
    return await worker.blocking(run)
