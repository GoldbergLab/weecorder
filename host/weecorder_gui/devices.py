"""One row per backpack, whatever transport it was seen on.

A backpack is identified by its 8-hex device id (nRF FICR DEVICEID[0]). BLE
advertises it in the name WEEC-<id>; USB INFO reports it as device=<id>. A
docked backpack is detected passively from its COM port's USB serial number,
which is not sent any command (the first command finalizes a running
session), so the id of a docked device is resolved either from a known id
being a substring of the serial, from the learned serial map in the config,
or on the first INFO. Until then it is listed under a placeholder id.
"""
from __future__ import annotations

import time
from dataclasses import dataclass, field

from PySide6.QtCore import QObject, Signal


def parse_status(text: str) -> dict:
    """'state=idle id=1a2b fw=... \\nOK' -> dict (numbers converted)."""
    out = {}
    for tok in text.replace("\n", " ").split():
        if "=" not in tok:
            continue
        k, _, v = tok.partition("=")
        try:
            out[k] = int(v)
        except ValueError:
            try:
                out[k] = float(v)
            except ValueError:
                out[k] = v
    return out


@dataclass
class Device:
    id: str                              # 8 hex lower-case, or "usb:<serial>" placeholder
    ble_address: str | None = None
    ble_name: str | None = None
    rssi: int | None = None
    ble_seen: float | None = None
    com_port: str | None = None
    usb_serial: str | None = None
    status: dict = field(default_factory=dict)
    status_time: float | None = None
    info: dict = field(default_factory=dict)       # USB INFO meta
    sessions: list = field(default_factory=list)   # USB INFO session list
    fw: str | None = None

    @property
    def placeholder(self) -> bool:
        return self.id.startswith("usb:")

    @property
    def docked(self) -> bool:
        return self.com_port is not None

    @property
    def ble_fresh(self) -> bool:
        return self.ble_seen is not None and time.time() - self.ble_seen < 120

    def state_text(self) -> str:
        if self.status:
            age = time.time() - (self.status_time or 0)
            return f"{self.status.get('state', '?')} ({age:.0f} s ago)" if age < 3600 else str(self.status.get("state", "?"))
        return ""


class Registry(QObject):
    changed = Signal()

    def __init__(self, config):
        super().__init__()
        self.config = config
        self.devices: dict[str, Device] = {}

    def get(self, device_id: str) -> Device:
        device_id = device_id.lower()
        if device_id not in self.devices:
            self.devices[device_id] = Device(id=device_id)
        return self.devices[device_id]

    def known_ids(self) -> list[str]:
        ids = {d for d in self.devices if not d.startswith("usb:")}
        ids.update(k.lower() for k in self.config["nicknames"])
        return sorted(ids)

    # --- BLE
    def update_ble(self, scan: list[dict]):
        now = time.time()
        for s in scan:
            name = s["name"]
            dev_id = name[5:].lower() if name.startswith("WEEC-") else name.lower()
            d = self.get(dev_id)
            d.ble_address, d.ble_name, d.rssi, d.ble_seen = s["address"], name, s.get("rssi"), now
        self.changed.emit()

    def set_status(self, device_id: str, status: dict):
        d = self.get(device_id)
        d.status, d.status_time = status, time.time()
        if "fw" in status:
            d.fw = str(status["fw"])
        self.changed.emit()

    # --- USB
    def resolve_serial(self, serial: str) -> str | None:
        if not serial:
            return None
        s = serial.lower()
        learned = self.config["usb_serial_map"].get(serial)
        if learned:
            return learned
        for dev_id in self.known_ids():
            if dev_id in s:
                return dev_id
        return None

    def update_usb(self, ports: list[dict]):
        """ports: [{'port': 'COM7', 'serial': '...', 'description': '...'}], passive."""
        present = set()
        for p in ports:
            dev_id = self.resolve_serial(p["serial"]) or f"usb:{p['serial'] or p['port']}"
            d = self.get(dev_id)
            d.com_port, d.usb_serial = p["port"], p["serial"]
            present.add(dev_id)
        for dev_id, d in list(self.devices.items()):
            if dev_id not in present and d.com_port is not None:
                d.com_port = None
                d.sessions = []
                if d.placeholder:
                    del self.devices[dev_id]
        self.changed.emit()

    def resolve_usb(self, port: str, device_id: str, info: dict, sessions: list):
        """After INFO: bind the port (and its serial) to the real device id."""
        device_id = device_id.lower()
        old = next((d for d in self.devices.values() if d.com_port == port), None)
        d = self.get(device_id)
        if old is not None and old is not d:
            d.com_port, d.usb_serial = old.com_port, old.usb_serial
            if old.placeholder:
                del self.devices[old.id]
            else:
                old.com_port = None
        d.com_port = port
        d.info, d.sessions = info, sessions
        if "fw" in info:
            d.fw = info["fw"]
        if d.usb_serial:
            self.config.learn_usb_serial(d.usb_serial, device_id)
        self.changed.emit()
        return d

    def sorted(self) -> list[Device]:
        return sorted(self.devices.values(), key=lambda d: (d.placeholder, self.config.nickname(d.id) or "~", d.id))
