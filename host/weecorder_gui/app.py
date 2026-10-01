"""Main window: device list on the left, Devices / Data / Maintenance tabs on
the right, one job at a time per transport reported in the status bar.
"""
from __future__ import annotations

import sys
import time

from PySide6.QtCore import QObject, Qt, QTimer, Signal
from PySide6.QtWidgets import (QAbstractItemView, QApplication, QHBoxLayout, QHeaderView, QLabel, QMainWindow,
                               QMessageBox, QProgressBar, QPushButton, QSplitter, QTableWidget, QTableWidgetItem,
                               QTabWidget, QVBoxLayout, QWidget)

from . import transport
from .config import Config, SessionLog
from .devices import Registry
from .worker import Worker

COLS = ["nickname", "device id", "BLE", "docked", "state", "battery", "head", "firmware"]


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

        # ---- left: device list
        left = QWidget()
        ll = QVBoxLayout(left)
        row = QHBoxLayout()
        self.b_scan = QPushButton("Scan BLE")
        self.b_usb = QPushButton("Refresh USB")
        row.addWidget(self.b_scan)
        row.addWidget(self.b_usb)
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
        ll.addWidget(QLabel("Double-click a nickname to name a backpack (bird). USB is refreshed every 5 s without "
                            "talking to the backpack; BLE needs a scan."))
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
        from .tab_maint import MaintTab
        self.tabs = QTabWidget()
        self.devices_tab = DevicesTab(self.ctx)
        self.data_tab = DataTab(self.ctx)
        self.ctx.data_tab = self.data_tab
        self.maint_tab = MaintTab(self.ctx)
        self.tabs.addTab(self.devices_tab, "Devices")
        self.tabs.addTab(self.data_tab, "Data")
        self.tabs.addTab(self.maint_tab, "Maintenance && log")
        split.addWidget(self.tabs)
        split.setSizes([620, 900])

        self.b_scan.clicked.connect(self.scan_ble)
        self.b_usb.clicked.connect(self.refresh_usb)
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
        self.ctx.run_job("BLE scan", transport.ble_scan, float(self.ctx.config["ble_scan_s"]), lock="ble",
                         on_done=self.ctx.registry.update_ble)

    def refresh_usb(self):
        try:
            self.ctx.registry.update_usb(transport.usb_ports())
        except Exception as e:  # noqa: BLE001
            self.statusBar().showMessage(f"USB enumeration failed: {e}", 5000)

    def refresh_table(self):
        selected = {d.id for d in self.selected_devices()}
        self.table.blockSignals(True)
        self.table.setRowCount(0)
        for d in self.ctx.registry.sorted():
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
        self.ctx.config.set_nickname(dev_id, item.text().strip())
        self.ctx.registry.changed.emit()

    def selected_devices(self):
        ids = []
        for it in self.table.selectedItems():
            dev_id = it.data(Qt.UserRole)
            if dev_id not in ids:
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
