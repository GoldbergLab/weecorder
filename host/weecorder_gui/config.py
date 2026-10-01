"""Persistent settings and the session log.

Settings live in ~/.weecorder/config.json. The session log is one JSON line
per action (start, stop, check, offload, flash, ...) in
<data_root>/session_log.jsonl, so a lab notebook can be reconstructed from
it: which backpack (and which bird, by nickname) did what, when, with what
result.
"""
from __future__ import annotations

import json
import pathlib
import time

HOST_DIR = pathlib.Path(__file__).resolve().parents[1]
REPO_DIR = HOST_DIR.parent
CONFIG_PATH = pathlib.Path.home() / ".weecorder" / "config.json"

DEFAULTS = {
    "data_root": str(pathlib.Path.home() / "WeecorderData"),
    "firmware_dir": str(REPO_DIR / "firmware" / "releases"),
    "auto_parse": True,
    "ble_scan_s": 6.0,
    "nicknames": {},        # device id (8 hex) -> bird / backpack nickname
    "usb_serial_map": {},   # USB serial number -> device id, learned on first INFO
}


class Config:
    def __init__(self, path: pathlib.Path = CONFIG_PATH):
        self.path = path
        self.data = dict(DEFAULTS)
        try:
            self.data.update(json.loads(path.read_text()))
        except (OSError, ValueError):
            pass

    def save(self):
        self.path.parent.mkdir(parents=True, exist_ok=True)
        self.path.write_text(json.dumps(self.data, indent=2))

    def __getitem__(self, k):
        return self.data[k]

    def __setitem__(self, k, v):
        self.data[k] = v
        self.save()

    @property
    def data_root(self) -> pathlib.Path:
        return pathlib.Path(self.data["data_root"])

    @property
    def firmware_dir(self) -> pathlib.Path:
        return pathlib.Path(self.data["firmware_dir"])

    def nickname(self, device_id: str) -> str:
        return self.data["nicknames"].get(device_id.lower(), "")

    def set_nickname(self, device_id: str, name: str):
        if name:
            self.data["nicknames"][device_id.lower()] = name
        else:
            self.data["nicknames"].pop(device_id.lower(), None)
        self.save()

    def learn_usb_serial(self, serial: str, device_id: str):
        if serial and self.data["usb_serial_map"].get(serial) != device_id.lower():
            self.data["usb_serial_map"][serial] = device_id.lower()
            self.save()


class SessionLog:
    def __init__(self, config: Config):
        self.config = config

    @property
    def path(self) -> pathlib.Path:
        return self.config.data_root / "session_log.jsonl"

    def append(self, device_id: str, action: str, detail: str = "", ok: bool = True, **extra):
        rec = {
            "time": time.strftime("%Y-%m-%d %H:%M:%S"),
            "epoch": int(time.time()),
            "device": device_id,
            "nickname": self.config.nickname(device_id) if device_id else "",
            "action": action,
            "ok": ok,
            "detail": detail,
        }
        rec.update(extra)
        self.path.parent.mkdir(parents=True, exist_ok=True)
        with open(self.path, "a", encoding="utf-8") as f:
            f.write(json.dumps(rec) + "\n")
        return rec

    def read_all(self) -> list[dict]:
        try:
            lines = self.path.read_text(encoding="utf-8").splitlines()
        except OSError:
            return []
        out = []
        for ln in lines:
            try:
                out.append(json.loads(ln))
            except ValueError:
                continue
        return out
