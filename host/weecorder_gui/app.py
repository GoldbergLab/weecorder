"""Main window: device list on the left, Devices / Data / Maintenance tabs on
the right, one job at a time per transport reported in the status bar.
"""
from __future__ import annotations

import sys
import time

from PySide6.QtCore import QObject, Qt, QTimer, Signal
from PySide6.QtWidgets import (QAbstractItemView, QApplication, QGroupBox, QHBoxLayout, QHeaderView, QLabel,
                               QMainWindow, QMessageBox, QProgressBar, QPushButton, QSplitter, QTableWidget,
                               QTableWidgetItem, QTabWidget, QVBoxLayout, QWidget)

from . import transport
from .config import Config, SessionLog
from .devices import Registry
from .worker import Worker

COLS = ["nickname", "device id", "Bluetooth", "docked", "state", "battery", "head", "firmware"]
GITHUB_URL = "https://github.com/GoldbergLab/weecorder"

ABOUT_HTML = f"""
<h3>Weecorder</h3>
<p>Control panel for the Goldberg Lab budgerigar backpack recorders: find backpacks over
Bluetooth or in the dock, check their sensors before a session, start and stop recordings,
offload and parse the data, look at it, and keep the firmware up to date.</p>
<p>Source, hardware designs, firmware and documentation:
<a href="{GITHUB_URL}">{GITHUB_URL}</a></p>
<p>Everything here is a window over the command-line tools in <code>host/</code>, which work
on their own too (see <code>host/README.md</code>).</p>
"""

GUIDE_HTML = """
<h3>Quick guide</h3>
<p><b>Backpack list</b> (left): one row per backpack. <i>Scan Bluetooth</i> finds backpacks that are
switched on and in range (6 s). <i>Scan USB</i> lists backpacks sitting in the dock; this also happens
by itself every 5 s and never sends the backpack anything. Double-click the nickname cell to name a
backpack after its bird. Select one or more rows, then use the tabs.</p>
<p><b>Morning, bird in the cage:</b> Devices tab &rarr; STATUS (battery, head cable) &rarr; CHECK
(sensor test with plots) &rarr; START. All three go to every selected backpack.</p>
<p><b>Evening:</b> Devices tab &rarr; STOP, then dock the backpacks. Data tab &rarr; Query sessions &rarr;
Offload. Parsing runs automatically if the box is ticked; raw files are always kept. The browser
below shows each session's quality summary and plots.</p>
<p><b>IR sync emitter:</b> IR sync tab. It starts by itself at power-up; <i>Detect</i> shows whether it
is running and at which frame. <i>Start</i> restarts the frame counter at 0, so do it before the backpacks
start, not during a session.</p>
<p><b>Firmware:</b> Maintenance tab, backpack in dock slot 1, pick a release, Flash.</p>
<p>Every action is written to the session log (Maintenance tab).</p>
<p><b>Caution:</b> the first USB command to a docked backpack (Query sessions) finalizes a recording
in progress and keeps the backpack in offload mode until it is undocked. STOP it over Bluetooth
first if it is still recording.</p>
"""


class Context(QObject):
    """What the tabs share: config, registry, worker, log, selection, job runner."""
    selection_changed = Signal()
    settings_changed = Signal()
    log_changed = Signal()

    def __init__(self, window):
        super().__init__()
        self.window = window
        self.config = Config()
        self.registry = Registry(self.config)
        self.worker = Worker()
        self.worker.start()
        self._log = SessionLog(self.config)
        self.data_tab = None

    class _LogProxy:
        def __init__(self, ctx):
            self.ctx = ctx

        def append(self, *a, **kw):
            rec = self.ctx._log.append(*a, **kw)
            self.ctx.log_changed.emit()
            return rec

        def read_all(self):
            return self.ctx._log.read_all()

    @property
    def log(self):
        return Context._LogProxy(self)

    def label(self, dev, plain=False) -> str:
        nick = self.config.nickname(dev.id)
        if plain:
            return f"WEEC-{dev.id}" if not dev.placeholder else dev.id
        return f"{nick} (WEEC-{dev.id})" if nick else (f"WEEC-{dev.id}" if not dev.placeholder else f"docked {dev.com_port}")

    def selected_devices(self):
        return self.window.selected_devices()

    def current_device(self):
        return self.window.current_device()

    def run_job(self, label, coro_fn, *args, lock=None, on_done=None, on_fail=None, on_progress=None):
        job = self.worker.submit(label, coro_fn, *args, lock=lock)
        self.window.track_job(job)
        if on_done:
            job.done.connect(on_done)
        if on_progress:
            job.progress.connect(on_progress)

        def fail(msg):
            if on_fail:
                on_fail(msg)
            else:
                self.window.status_message(f"{label} FAILED: {msg}")
        job.failed.connect(fail)
        job.failed_trace.connect(lambda tb: print(tb, file=sys.stderr))
        return job


class MainWindow(QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("Weecorder")
        self.resize(1500, 900)
        self.ctx = Context(self)
        self.jobs = []

        central = QWidget()
        self.setCentralWidget(central)
        lay = QVBoxLayout(central)
        split = QSplitter(Qt.Horizontal)
        lay.addWidget(split, 1)

        # ---- menu
        m_file = self.menuBar().addMenu("&File")
        m_file.addAction("Open data folder", self._open_data_root)
        m_file.addAction("Settings...", lambda: self.tabs.setCurrentIndex(3))
        m_file.addSeparator()
        m_file.addAction("Quit", self.close)
        m_help = self.menuBar().addMenu("&Help")
        m_help.addAction("Quick guide", self.show_guide)
        m_help.addAction("About Weecorder", self.show_about)

        # ---- left: device list
        left = QGroupBox("Backpacks")
        ll = QVBoxLayout(left)
        row = QHBoxLayout()
        self.b_scan = QPushButton("Scan Bluetooth")
        self.b_scan.setToolTip("Look for backpacks that are switched on and in Bluetooth range (takes a few seconds).")
        self.b_usb = QPushButton("Scan USB")
        self.b_usb.setToolTip("List backpacks sitting in the dock. Also happens by itself every 5 s. "
                              "Nothing is sent to the backpacks.")
        self.b_help = QPushButton("Help")
        self.b_help.setToolTip("Quick guide")
        self.b_help.clicked.connect(self.show_guide)
        row.addWidget(self.b_scan)
        row.addWidget(self.b_usb)
        row.addStretch()
        row.addWidget(self.b_help)
        ll.addLayout(row)
        self.table = QTableWidget(0, len(COLS))
        self.table.setHorizontalHeaderLabels(COLS)
        self.table.setSelectionBehavior(QAbstractItemView.SelectRows)
        self.table.setSelectionMode(QAbstractItemView.ExtendedSelection)
        self.table.verticalHeader().setVisible(False)
        self.table.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeToContents)
        self.table.setEditTriggers(QAbstractItemView.DoubleClicked)
        self.table.itemChanged.connect(self._nick_edited)
        self.table.itemSelectionChanged.connect(self.ctx.selection_changed)
        ll.addWidget(self.table, 1)
        self.table.setToolTip("Select one or more backpacks, then use the tabs on the right. "
                              "Double-click the nickname cell to name a backpack after its bird.")
        split.addWidget(left)

        # ---- status bar
        self.progress = QProgressBar()
        self.progress.setMaximumWidth(260)
        self.progress.setVisible(False)
        self.job_label = QLabel("")
        self.statusBar().addPermanentWidget(self.job_label)
        self.statusBar().addPermanentWidget(self.progress)

        # ---- right: tabs
        from .tab_data import DataTab
        from .tab_devices import DevicesTab
        from .tab_emitter import EmitterTab
        from .tab_maint import MaintTab
        self.tabs = QTabWidget()
        self.devices_tab = DevicesTab(self.ctx)
        self.data_tab = DataTab(self.ctx)
        self.ctx.data_tab = self.data_tab
        self.emitter_tab = EmitterTab(self.ctx)
        self.maint_tab = MaintTab(self.ctx)
        self.tabs.addTab(self.devices_tab, "Devices")
        self.tabs.addTab(self.data_tab, "Data")
        self.tabs.addTab(self.emitter_tab, "IR sync")
        self.tabs.addTab(self.maint_tab, "Maintenance && log")
        split.addWidget(self.tabs)
        split.setSizes([620, 900])

        self.b_scan.clicked.connect(self.scan_ble)
        self.b_usb.clicked.connect(lambda: self.refresh_usb(announce=True))
        self.ctx.registry.changed.connect(self.refresh_table)
        self.ctx.settings_changed.connect(self.data_tab.refresh_tree)
        self.usb_timer = QTimer(self)
        self.usb_timer.timeout.connect(self.refresh_usb)
        self.usb_timer.start(5000)
        self.refresh_usb()
        self.refresh_table()

    # ------------------------------------------------------------------ jobs
    def track_job(self, job):
        self.jobs.append(job)
        job.progress.connect(self._on_progress)
        job.done.connect(lambda _r, j=job: self._job_finished(j, "done"))
        job.failed.connect(lambda m, j=job: self._job_finished(j, f"FAILED: {m}"))
        self.job_label.setText(f"{job.label} ...")
        self.progress.setVisible(True)
        self.progress.setRange(0, 0)

    def _on_progress(self, msg, frac):
        self.job_label.setText(msg)
        if frac is None or frac < 0:
            self.progress.setRange(0, 0)
        else:
            self.progress.setRange(0, 1000)
            self.progress.setValue(int(frac * 1000))

    def _job_finished(self, job, text):
        if job in self.jobs:
            self.jobs.remove(job)
        self.statusBar().showMessage(f"{job.label}: {text}", 15000)
        if not self.jobs:
            self.job_label.setText("")
            self.progress.setVisible(False)
        else:
            self.job_label.setText(f"{self.jobs[-1].label} ...")

    def status_message(self, text):
        self.statusBar().showMessage(text, 15000)
        if "FAILED" in text:
            QMessageBox.warning(self, "Operation failed", text)

    # ------------------------------------------------------------------ devices
    def scan_ble(self):
        def done(found):
            self.ctx.registry.update_ble(found)
            if found:
                self.statusBar().showMessage(f"Bluetooth scan: {len(found)} backpack(s) in range", 15000)
            else:
                QMessageBox.information(self, "Bluetooth scan",
                                        "No backpacks found over Bluetooth.\n\nThey advertise only while switched on; "
                                        "a backpack in offload mode (docked and queried) does not.")
        self.ctx.run_job("Bluetooth scan", transport.ble_scan, float(self.ctx.config["ble_scan_s"]), lock="ble",
                         on_done=done)

    def refresh_usb(self, announce: bool = False):
        try:
            ports = transport.usb_ports()
            self.ctx.registry.update_usb(ports)
        except Exception as e:  # noqa: BLE001
            self.statusBar().showMessage(f"USB scan failed: {e}", 8000)
            return
        if announce:
            if ports:
                self.statusBar().showMessage(f"USB scan: {len(ports)} docked backpack(s): " +
                                             ", ".join(p["port"] for p in ports), 15000)
            else:
                QMessageBox.information(self, "USB scan",
                                        "No docked backpacks found.\n\nA backpack in a powered dock slot shows up as a "
                                        "\"Weecorder\" COM port within a few seconds of docking.")

    def _open_data_root(self):
        import os
        self.ctx.config.data_root.mkdir(parents=True, exist_ok=True)
        os.startfile(str(self.ctx.config.data_root))

    def show_guide(self):
        QMessageBox.information(self, "Weecorder quick guide", GUIDE_HTML)

    def show_about(self):
        QMessageBox.about(self, "About Weecorder", ABOUT_HTML)

    def refresh_table(self):
        selected = {d.id for d in self.selected_devices()}
        self.table.blockSignals(True)
        self.table.setRowCount(0)
        devices = self.ctx.registry.sorted()
        if not devices:
            self.table.insertRow(0)
            it = QTableWidgetItem("no backpacks found yet: Scan Bluetooth, or put one in the dock")
            it.setFlags(Qt.ItemIsEnabled)
            it.setForeground(Qt.gray)
            self.table.setItem(0, 0, it)
            self.table.setSpan(0, 0, 1, len(COLS))
        for d in devices:
            r = self.table.rowCount()
            self.table.insertRow(r)
            st = d.status
            batt = ""
            if st:
                batt = f"{st.get('batt_mv', '')} mV"
                if st.get("soc") not in (None, "na"):
                    batt += f" / {st.get('soc')} %"
            ble = ""
            if d.ble_address:
                age = time.time() - (d.ble_seen or 0)
                ble = f"{d.rssi} dBm" + ("" if age < 120 else f" ({age / 60:.0f} min ago)")
            vals = [self.ctx.config.nickname(d.id) if not d.placeholder else "",
                    d.id if not d.placeholder else "(unknown until queried)",
                    ble, d.com_port or "", d.state_text(), batt,
                    str(st.get("head", "")) if st else "", d.fw or ""]
            for c, v in enumerate(vals):
                it = QTableWidgetItem(str(v))
                if c != 0 or d.placeholder:
                    it.setFlags(it.flags() & ~Qt.ItemIsEditable)
                it.setData(Qt.UserRole, d.id)
                self.table.setItem(r, c, it)
            if d.id in selected:
                self.table.selectRow(r)
        self.table.blockSignals(False)
        self.ctx.selection_changed.emit()

    def _nick_edited(self, item):
        if item.column() != 0:
            return
        dev_id = item.data(Qt.UserRole)
        if not dev_id:
            return
        self.ctx.config.set_nickname(dev_id, item.text().strip())
        self.ctx.registry.changed.emit()

    def selected_devices(self):
        ids = []
        for it in self.table.selectedItems():
            dev_id = it.data(Qt.UserRole)
            if dev_id and dev_id not in ids:
                ids.append(dev_id)
        return [self.ctx.registry.devices[i] for i in ids if i in self.ctx.registry.devices]

    def current_device(self):
        it = self.table.currentItem()
        if it is None:
            return None
        return self.ctx.registry.devices.get(it.data(Qt.UserRole))

    def closeEvent(self, ev):
        self.usb_timer.stop()
        self.ctx.worker.shutdown()
        super().closeEvent(ev)


def main():
    app = QApplication(sys.argv)
    w = MainWindow()
    w.show()
    return app.exec()
