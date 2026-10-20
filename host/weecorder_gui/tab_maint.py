"""Maintenance tab: flash the backpack in dock slot 1, erase a card, settings,
and the session log.
"""
from __future__ import annotations

import pathlib
import time

from PySide6.QtWidgets import (QCheckBox, QDoubleSpinBox, QFileDialog, QFormLayout, QGroupBox, QHBoxLayout,
                               QHeaderView, QLabel, QLineEdit, QListWidget, QMessageBox, QPlainTextEdit,
                               QPushButton, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget)

from . import transport


class MaintTab(QWidget):
    def __init__(self, ctx):
        super().__init__()
        self.ctx = ctx
        lay = QHBoxLayout(self)
        left = QVBoxLayout()
        lay.addLayout(left, 1)

        # ---------------- flashing
        box = QGroupBox("Firmware (backpack in dock slot 1, via the J-Link)")
        bl = QVBoxLayout(box)
        self.tool_label = QLabel("")
        self.tool_label.setWordWrap(True)
        bl.addWidget(self.tool_label)
        prow = QHBoxLayout()
        self.probe_label = QLabel("")
        self.probe_label.setWordWrap(True)
        prow.addWidget(self.probe_label, 1)
        self.b_probe = QPushButton("Check J-Link")
        self.b_probe.setToolTip("Ask nrfutil whether the dock's J-Link debugger is connected to this computer. "
                                "Also runs at startup. A backpack need not be in slot 1 for this.")
        prow.addWidget(self.b_probe)
        bl.addLayout(prow)
        row = QHBoxLayout()
        row.addWidget(QLabel("Release folder:"))
        self.fw_dir = QLabel(str(ctx.config.firmware_dir))
        row.addWidget(self.fw_dir, 1)
        self.b_fw_refresh = QPushButton("Refresh")
        row.addWidget(self.b_fw_refresh)
        bl.addLayout(row)
        self.fw_list = QListWidget()
        bl.addWidget(self.fw_list)
        row = QHBoxLayout()
        self.b_flash = QPushButton("Flash selected firmware to slot 1")
        self.b_flash.setToolTip("Erase and program the backpack in dock slot 1 over the J-Link with the selected "
                                "release. The card and its sessions are untouched. Asks for confirmation.")
        self.b_flash_other = QPushButton("Flash a .hex file...")
        self.b_flash_other.setToolTip("Same, with a hex file from anywhere (e.g. a fresh build).")
        row.addWidget(self.b_flash)
        row.addWidget(self.b_flash_other)
        bl.addLayout(row)
        self.flash_out = QPlainTextEdit()
        self.flash_out.setReadOnly(True)
        self.flash_out.setMaximumBlockCount(400)
        bl.addWidget(self.flash_out)
        left.addWidget(box, 2)

        # ---------------- card erase
        box2 = QGroupBox("Card")
        b2 = QHBoxLayout(box2)
        self.b_erase = QPushButton("Erase card of the docked backpack chosen in the Data tab")
        self.b_erase.setToolTip("Clear the session directory on that backpack's card. Sessions not yet offloaded "
                                "are lost. Asks for confirmation.")
        b2.addWidget(self.b_erase)
        left.addWidget(box2)

        # ---------------- settings
        box3 = QGroupBox("Settings")
        form = QFormLayout(box3)
        self.e_root = QLineEdit(str(ctx.config.data_root))
        b = QPushButton("...")
        b.clicked.connect(lambda: self._browse(self.e_root))
        r = QHBoxLayout()
        r.addWidget(self.e_root)
        r.addWidget(b)
        form.addRow("Data root", r)
        self.e_fw = QLineEdit(str(ctx.config.firmware_dir))
        b = QPushButton("...")
        b.clicked.connect(lambda: self._browse(self.e_fw))
        r = QHBoxLayout()
        r.addWidget(self.e_fw)
        r.addWidget(b)
        form.addRow("Firmware releases", r)
        self.sp_scan = QDoubleSpinBox()
        self.sp_scan.setRange(2, 30)
        self.sp_scan.setValue(float(ctx.config["ble_scan_s"]))
        self.sp_scan.setSuffix(" s")
        form.addRow("BLE scan time", self.sp_scan)
        self.cb_parse = QCheckBox("Parse automatically after offload")
        self.cb_parse.setChecked(bool(ctx.config["auto_parse"]))
        form.addRow("", self.cb_parse)
        self.b_save = QPushButton("Save settings")
        form.addRow("", self.b_save)
        left.addWidget(box3)

        # ---------------- session log
        right = QGroupBox("Session log  (data root / session_log.jsonl)")
        rl = QVBoxLayout(right)
        self.log_table = QTableWidget(0, 5)
        self.log_table.setHorizontalHeaderLabels(["time", "device", "nickname", "action", "detail"])
        self.log_table.horizontalHeader().setSectionResizeMode(4, QHeaderView.Stretch)
        self.log_table.verticalHeader().setVisible(False)
        rl.addWidget(self.log_table)
        self.b_log_refresh = QPushButton("Refresh log")
        rl.addWidget(self.b_log_refresh)
        lay.addWidget(right, 1)

        self.b_fw_refresh.clicked.connect(self.refresh_fw)
        self.b_flash.clicked.connect(self.flash_selected)
        self.b_flash_other.clicked.connect(self.flash_other)
        self.b_erase.clicked.connect(self.erase_card)
        self.b_save.clicked.connect(self.save_settings)
        self.b_log_refresh.clicked.connect(self.refresh_log)
        ctx.log_changed.connect(self.refresh_log)
        self.refresh_fw()
        self.refresh_log()
        self.tool_label.setText("checking flashing tool ...")
        ctx.run_job("flash tool check", self._tool_check, on_done=lambda s: self.tool_label.setText(s))
        self.probe_ok = False
        self.b_probe.clicked.connect(self.check_probe)
        self.check_probe()

    async def _tool_check(self, job):
        return await self.ctx.worker.blocking(transport.flash_tool_status)

    async def _probe_check(self, job):
        job.report("looking for the J-Link")
        return await self.ctx.worker.blocking(transport.probe_status)

    def check_probe(self):
        self.probe_label.setText("looking for the J-Link ...")

        def done(result):
            ok, msg = result
            self.probe_ok = ok
            self.probe_label.setText(("✓ " if ok else "✗ ") + msg)
            self.probe_label.setStyleSheet("color: #2a7;" if ok else "color: #c22;")

        self.ctx.run_job("J-Link check", self._probe_check, lock="flash", on_done=done)

    def _browse(self, edit: QLineEdit):
        d = QFileDialog.getExistingDirectory(self, "Choose folder", edit.text())
        if d:
            edit.setText(d)

    def save_settings(self):
        c = self.ctx.config
        c.data["data_root"] = self.e_root.text().strip()
        c.data["firmware_dir"] = self.e_fw.text().strip()
        c.data["ble_scan_s"] = float(self.sp_scan.value())
        c.data["auto_parse"] = bool(self.cb_parse.isChecked())
        c.save()
        self.fw_dir.setText(str(c.firmware_dir))
        self.ctx.settings_changed.emit()
        self.refresh_fw()
        self.refresh_log()

    # ---------------- firmware
    def refresh_fw(self):
        self.fw_list.clear()
        d = self.ctx.config.firmware_dir
        if not d.exists():
            self.fw_list.addItem(f"(folder not found: {d})")
            return
        for p in sorted(d.glob("*.hex"), key=lambda p: p.stat().st_mtime, reverse=True):
            self.fw_list.addItem(f"{p.name}    {time.strftime('%Y-%m-%d %H:%M', time.localtime(p.stat().st_mtime))}")
        if self.fw_list.count():
            self.fw_list.setCurrentRow(0)

    def flash_selected(self):
        it = self.fw_list.currentItem()
        if it is None or it.text().startswith("("):
            return
        self.flash(self.ctx.config.firmware_dir / it.text().split()[0])

    def flash_other(self):
        p, _ = QFileDialog.getOpenFileName(self, "Firmware hex", str(self.ctx.config.firmware_dir), "Intel HEX (*.hex)")
        if p:
            self.flash(pathlib.Path(p))

    def flash(self, hex_path: pathlib.Path):
        warn = "" if self.probe_ok else ("\n\nNo J-Link was detected at the last check. Press 'Check J-Link' first; "
                                         "flashing will fail without it.")
        if QMessageBox.question(self, "Flash firmware",
                                f"Erase and program the backpack in dock slot 1 with\n{hex_path.name}?\n\n"
                                "The card contents are untouched; the session directory survives." + warn,
                                QMessageBox.Yes | QMessageBox.No,
                                QMessageBox.Yes if self.probe_ok else QMessageBox.No) != QMessageBox.Yes:
            return
        self.flash_out.clear()

        def progress(msg, _frac):
            self.flash_out.appendPlainText(msg)

        def done(text):
            self.flash_out.appendPlainText("\nDONE")
            self.ctx.log.append("", "flash", hex_path.name)

        def fail(msg):
            self.flash_out.appendPlainText(f"\nFAILED: {msg}")
            self.ctx.log.append("", "flash", f"{hex_path.name}: {msg}", ok=False)

        self.ctx.run_job(f"flash {hex_path.name}", transport.flash_firmware, self.ctx.worker, hex_path,
                         lock="flash", on_done=done, on_fail=fail, on_progress=progress)

    # ---------------- card
    def erase_card(self):
        dev = self.ctx.data_tab._dock_device()
        if dev is None:
            return
        if QMessageBox.warning(self, "Erase card",
                               f"Erase the session directory on {self.ctx.label(dev)} ({dev.com_port})?\n"
                               "Sessions not yet offloaded will be lost.",
                               QMessageBox.Yes | QMessageBox.No) != QMessageBox.Yes:
            return

        def done(_):
            dev.sessions = []
            self.ctx.log.append(dev.id, "erase", "card session directory erased")
            self.ctx.data_tab.show_sessions()

        self.ctx.run_job(f"erase {self.ctx.label(dev)}", transport.usb_erase, self.ctx.worker, dev.com_port,
                         lock="usb", on_done=done)

    # ---------------- log
    def refresh_log(self):
        rows = self.ctx.log.read_all()
        self.log_table.setRowCount(0)
        for rec in reversed(rows[-500:]):
            r = self.log_table.rowCount()
            self.log_table.insertRow(r)
            vals = [rec.get("time", ""), rec.get("device", ""), rec.get("nickname", ""),
                    rec.get("action", "") + ("" if rec.get("ok", True) else " (FAILED)"), rec.get("detail", "")]
            for c, v in enumerate(vals):
                self.log_table.setItem(r, c, QTableWidgetItem(str(v)))
        self.log_table.resizeColumnsToContents()
        self.log_table.horizontalHeader().setSectionResizeMode(4, QHeaderView.Stretch)
