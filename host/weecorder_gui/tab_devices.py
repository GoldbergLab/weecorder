"""Devices tab: BLE commands to the selected backpacks, STATUS detail, and
the sensor check with its figure.
"""
from __future__ import annotations

import time

from PySide6.QtCore import Qt
from PySide6.QtWidgets import (QGroupBox, QHBoxLayout, QHeaderView, QLabel, QListWidget, QListWidgetItem,
                               QMessageBox, QPlainTextEdit, QPushButton, QSpinBox, QSplitter, QTableWidget,
                               QTableWidgetItem, QVBoxLayout, QWidget)

from . import transport
from .devices import parse_status

STATUS_HELP = {
    "state": "idle / recording / check / offload",
    "fw": "firmware version (git describe + build date)",
    "up_s": "seconds since boot",
    "batt_mv": "battery voltage sampled while idle / at START",
    "soc": "fuel-gauge state of charge, %",
    "head": "head cable detect: 1 attached, 0 open, na = no detect line",
    "overruns": "SAADC buffers lost this session (should stay 0)",
    "imu_chunks": "IMU drains written this session",
    "imu_ovr": "IMU FIFO overruns seen this session",
    "card_fix": "chunk headers that read back wrong and were repaired (rewrite or card re-init)",
    "card_bad": "sectors still wrong after a re-init: the session may need parser recovery",
    "card_rw": "of card_fix, those a plain rewrite fixed without a card re-init (fw v0.1-172+)",
    "slow_w": "chunk writes over the slow threshold (100 ms in v0.1-172, 80 ms from v0.1-181): the card pausing for housekeeping",
    "card_prev": "preventive card re-inits done right after a slow write, before the next chunk could land one sector late (fw v0.1-181+)",
    "card_rec": "refused writes that a card re-init brought back (fw v0.1-176+)",
    "card_dead": "1 = the card stopped answering and the session was ended; reboot or power-cycle (fw v0.1-176+)",
    "lowbat": "sessions ended by the low-battery policy since boot (STOP under 3.4 V; idle and undocked under 3.3 V the board powers off until docked) (fw v0.1-184+)",
    "buf": "SAADC buffers summarised in the statistics below",
    "stats_age_s": "age of the statistics",
    "audio_dc": "audio DC level, ADC LSB (0..4095 = 0..3.6 V)",
    "audio_rms": "audio RMS about DC, LSB (flat < 2: dead mic)",
    "audio_min": "audio minimum, LSB (near 0 = clipping)",
    "audio_max": "audio maximum, LSB (near 4095 = clipping)",
    "ir_dc": "IR DC level, LSB",
    "ir_rms": "IR RMS, LSB (modulation present if tens+)",
    "ir_min": "IR minimum, LSB",
    "ir_max": "IR maximum, LSB (near 4095 = saturated)",
    "body_imu": "last body accel x,y,z / gyro x,y,z (raw LSB)",
    "head_imu": "last head accel x,y,z / gyro x,y,z (raw LSB)",
}


class DevicesTab(QWidget):
    def __init__(self, ctx):
        super().__init__()
        self.ctx = ctx
        lay = QVBoxLayout(self)

        title = QLabel("<b>Send backpack command</b>  (over Bluetooth, to every backpack selected in the list)")
        lay.addWidget(title)
        row = QHBoxLayout()
        self.b_status = QPushButton("STATUS")
        self.b_status.setToolTip("Ask for state, battery, head cable, firmware version and the live sensor "
                                 "statistics. Safe in any state.")
        self.b_check = QPushButton("CHECK sensors")
        self.b_check.setToolTip("Sensor test: the backpack records 1.1 s of audio, IR and both IMUs and sends it "
                                "back for plots and PASS/WARN/FAIL verdicts (2 to 10 s). Only works on an idle "
                                "backpack; a recording one refuses and keeps recording.")
        self.b_start = QPushButton("START recording")
        self.b_start.setToolTip("Begin a session on each selected backpack, stamped with this computer's clock. "
                                "A backpack that is already recording refuses (nothing is restarted).")
        self.b_stop = QPushButton("STOP recording")
        self.b_stop.setToolTip("End the session on each selected backpack and write it to the card. "
                               "Asks for confirmation.")
        self.b_reboot = QPushButton("REBOOT")
        self.b_reboot.setToolTip("Restart the backpack into idle. The way out of offload mode without undocking; "
                                 "refused while recording.")
        self.b_ident = QPushButton("IDENT")
        self.b_ident.setToolTip("Flash the backpack's LEDs in a chase pattern for the given time, to tell "
                                "backpacks apart (e.g. on video). Safe in any state.")
        self.ident_s = QSpinBox()
        self.ident_s.setRange(1, 120)
        self.ident_s.setValue(10)
        self.ident_s.setSuffix(" s")
        self.ident_s.setToolTip("IDENT duration")
        for b in (self.b_status, self.b_check, self.b_start, self.b_stop, self.b_ident):
            b.setStatusTip(b.toolTip())
            row.addWidget(b)
        row.addWidget(self.ident_s)
        self.b_reboot.setStatusTip(self.b_reboot.toolTip())
        row.addWidget(self.b_reboot)
        row.addStretch()
        lay.addLayout(row)

        split = QSplitter(Qt.Horizontal)
        lay.addWidget(split, 1)

        # left: status detail
        box = QGroupBox("Last STATUS of the current device")
        bl = QVBoxLayout(box)
        self.status_table = QTableWidget(0, 3)
        self.status_table.setHorizontalHeaderLabels(["field", "value", "meaning"])
        self.status_table.horizontalHeader().setSectionResizeMode(2, QHeaderView.Stretch)
        self.status_table.verticalHeader().setVisible(False)
        bl.addWidget(self.status_table)
        self.replies = QPlainTextEdit()
        self.replies.setReadOnly(True)
        self.replies.setMaximumBlockCount(500)
        bl.addWidget(QLabel("Command replies"))
        bl.addWidget(self.replies)
        split.addWidget(box)

        # right: check result
        box2 = QGroupBox("Sensor check")
        rl = QVBoxLayout(box2)
        self.findings = QListWidget()
        self.findings.setMaximumHeight(140)
        rl.addWidget(self.findings)
        from .plots import MplCanvas
        self.canvas = MplCanvas()
        rl.addWidget(self.canvas, 1)
        split.addWidget(box2)
        split.setSizes([450, 800])

        self.b_status.clicked.connect(lambda: self.run_command("STATUS"))
        self.b_stop.clicked.connect(self.stop_recording)
        self.b_reboot.clicked.connect(lambda: self.run_command("REBOOT", log_action="reboot"))
        self.b_ident.clicked.connect(lambda: self.run_command(f"IDENT {self.ident_s.value()}"))
        self.b_start.clicked.connect(self.start_recording)
        self.b_check.clicked.connect(self.run_check)
        self.ctx.selection_changed.connect(self.refresh_status_table)

    # ------------------------------------------------------------------
    def _targets(self):
        devs = [d for d in self.ctx.selected_devices() if d.ble_address]
        if not devs:
            QMessageBox.information(self, "No backpack selected",
                                    "Select one or more backpacks that were found over Bluetooth "
                                    "(Scan Bluetooth first).")
        return devs

    def _confirm(self, title: str, verb: str, devs, caveat: str) -> bool:
        names = "\n".join("  " + self.ctx.label(d) for d in devs)
        return QMessageBox.question(self, title, f"{verb} on {len(devs)} backpack(s)?\n{names}\n\n{caveat}",
                                    QMessageBox.Yes | QMessageBox.No, QMessageBox.No) == QMessageBox.Yes

    def stop_recording(self):
        devs = self._targets()
        if not devs:
            return
        if not self._confirm("Stop recording", "STOP recording", devs,
                             "Each session is finalized and written to the card. A backpack that is not "
                             "recording just answers 'not recording'."):
            return
        self.run_command("STOP", devs, log_action="stop")

    def log_reply(self, dev, cmd, text):
        self.replies.appendPlainText(f"[{time.strftime('%H:%M:%S')}] {self.ctx.label(dev)} {cmd}: {text.replace(chr(10), ' | ')}")

    def run_command(self, cmd: str, devs=None, log_action=None):
        devs = devs or self._targets()
        for dev in devs:
            def done(text, dev=dev, cmd=cmd):
                self.log_reply(dev, cmd, text)
                if cmd == "STATUS":
                    self.ctx.registry.set_status(dev.id, parse_status(text))
                    self.refresh_status_table()
                ok = "ERR" not in text
                if log_action or not ok:
                    self.ctx.log.append(dev.id, log_action or cmd.split()[0].lower(), text.strip(), ok=ok)
                if cmd.split()[0] in ("START", "STOP") and ok:
                    # refresh state right after
                    self.run_command("STATUS", [dev])

            def fail(msg, dev=dev, cmd=cmd):
                self.log_reply(dev, cmd, f"FAILED: {msg}")
                self.ctx.log.append(dev.id, cmd.split()[0].lower(), msg, ok=False)

            self.ctx.run_job(f"{cmd.split()[0]} {self.ctx.label(dev)}", transport.ble_command,
                             dev.ble_address, cmd, lock="ble", on_done=done, on_fail=fail)

    def start_recording(self):
        devs = self._targets()
        if not devs:
            return
        if not self._confirm("Start recording", "START a new session", devs,
                             "A backpack that is already recording refuses and keeps its current session."):
            return
        epoch = int(time.time())
        self.run_command(f"START {epoch}", devs, log_action="start")

    def run_check(self):
        devs = self._targets()
        if not devs:
            return
        if not self._confirm("Sensor check", "Run the sensor CHECK", devs,
                             "Takes 2 to 10 s per backpack. Only an idle backpack runs it; a recording one "
                             "refuses and keeps recording (nothing is stopped)."):
            return
        out_dir = self.ctx.config.data_root / "checks"
        for dev in devs:
            def done(result, dev=dev):
                snap, findings, stem = result
                self.findings.clear()
                worst = "PASS"
                for lvl, msg in findings:
                    it = QListWidgetItem(f"{lvl:4s} {msg}")
                    color = {"PASS": "#2a7", "WARN": "#d80", "FAIL": "#c22", "INFO": "#888"}[lvl]
                    it.setForeground(Qt.GlobalColor.black)
                    it.setBackground(Qt.GlobalColor.white)
                    it.setToolTip(msg)
                    it.setText(f"{lvl:4s} {msg}")
                    it.setData(Qt.UserRole, lvl)
                    from PySide6.QtGui import QColor
                    it.setForeground(QColor(color))
                    self.findings.addItem(it)
                    if lvl == "FAIL" or (lvl == "WARN" and worst != "FAIL"):
                        worst = lvl
                import weecorder_check as wc
                wc.plot(snap, findings, fig=self.canvas.figure, title=f"{self.ctx.label(dev)} sensor check {stem.name[-15:]}")
                self.canvas.draw()
                try:
                    self.canvas.figure.savefig(stem.with_suffix(".png"), dpi=110)
                except Exception:  # noqa: BLE001 - the PNG is a convenience
                    pass
                self.log_reply(dev, "CHECK", f"{worst}: " + "; ".join(f"{l} {m}" for l, m in findings if l != "INFO"))
                self.ctx.log.append(dev.id, "check", f"{worst}; files {stem.name}", ok=worst != "FAIL",
                                    findings=[{"level": l, "message": m} for l, m in findings])
                self.ctx.registry.changed.emit()

            def fail(msg, dev=dev):
                self.log_reply(dev, "CHECK", f"FAILED: {msg}")
                self.ctx.log.append(dev.id, "check", msg, ok=False)

            self.ctx.run_job(f"CHECK {self.ctx.label(dev)}", transport.ble_check, dev.ble_address,
                             self.ctx.label(dev, plain=True), out_dir, lock="ble", on_done=done, on_fail=fail)

    def refresh_status_table(self):
        dev = self.ctx.current_device()
        self.status_table.setRowCount(0)
        if dev is None or not dev.status:
            return
        for k, v in dev.status.items():
            r = self.status_table.rowCount()
            self.status_table.insertRow(r)
            self.status_table.setItem(r, 0, QTableWidgetItem(k))
            self.status_table.setItem(r, 1, QTableWidgetItem(str(v)))
            self.status_table.setItem(r, 2, QTableWidgetItem(STATUS_HELP.get(k, "")))
        self.status_table.resizeColumnsToContents()
