"""Data tab: sessions on docked backpacks, offload, parse, and quality
browsing of what is in the data root.
"""
from __future__ import annotations

import json
import pathlib
import time

import numpy as np
from PySide6.QtCore import Qt
from PySide6.QtWidgets import (QCheckBox, QComboBox, QFileDialog, QGroupBox, QHBoxLayout, QHeaderView, QLabel,
                               QMessageBox, QPlainTextEdit, QPushButton, QSplitter, QTableWidget, QTableWidgetItem,
                               QTabWidget, QTreeWidget, QTreeWidgetItem, QVBoxLayout, QWidget)

from . import transport
from .plots import CoverageView, ImuView, SpectrogramView, WaveformView, wav_memmap


class DataTab(QWidget):
    def __init__(self, ctx):
        super().__init__()
        self.ctx = ctx
        lay = QVBoxLayout(self)
        split = QSplitter(Qt.Vertical)
        lay.addWidget(split)

        # ---------------- top: docked device sessions / offload
        top = QGroupBox("Docked backpack")
        tl = QVBoxLayout(top)
        row = QHBoxLayout()
        row.addWidget(QLabel("Device:"))
        self.dock_combo = QComboBox()
        self.dock_combo.setMinimumWidth(260)
        row.addWidget(self.dock_combo)
        self.b_query = QPushButton("Query sessions")
        self.b_query.setToolTip("Ask the docked backpack what sessions are on its card. This is the first USB "
                                "command: a session still recording is finalized, and the backpack stays in "
                                "offload mode until undocked.")
        row.addWidget(self.b_query)
        self.b_offload = QPushButton("Offload selected")
        self.b_offload.setToolTip("Copy the sessions selected in the table to the data folder "
                                  "(<data root>/<backpack>/<start time>/raw). The card is left untouched "
                                  "unless 'Erase card after offload' is ticked.")
        self.b_offload_all = QPushButton("Offload all")
        self.b_offload_all.setToolTip("Copy every session on the card to the data folder.")
        row.addWidget(self.b_offload)
        row.addWidget(self.b_offload_all)
        self.cb_parse = QCheckBox("Parse after offload")
        self.cb_parse.setToolTip("Convert each offloaded session to WAV / npz / meta JSON right away and run the "
                                 "quality checks. The raw file is kept either way.")
        self.cb_parse.setChecked(bool(ctx.config["auto_parse"]))
        self.cb_parse.toggled.connect(lambda v: ctx.config.__setitem__("auto_parse", bool(v)))
        row.addWidget(self.cb_parse)
        self.cb_erase = QCheckBox("Erase card after offload")
        self.cb_erase.setToolTip("After a successful download, clear the backpack's session directory so the "
                                 "card starts empty. Asks for confirmation.")
        row.addWidget(self.cb_erase)
        row.addStretch()
        tl.addLayout(row)
        self.sessions = QTableWidget(0, 6)
        self.sessions.setHorizontalHeaderLabels(["idx", "started", "~duration", "size", "overruns", "layout"])
        self.sessions.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeToContents)
        self.sessions.setSelectionBehavior(QTableWidget.SelectRows)
        self.sessions.verticalHeader().setVisible(False)
        tl.addWidget(self.sessions)
        split.addWidget(top)

        # ---------------- bottom: data root browser + QC
        bottom = QSplitter(Qt.Horizontal)
        left = QWidget()
        ll = QVBoxLayout(left)
        row2 = QHBoxLayout()
        row2.addWidget(QLabel("Data root:"))
        self.root_label = QLabel(str(ctx.config.data_root))
        self.root_label.setTextInteractionFlags(Qt.TextSelectableByMouse)
        row2.addWidget(self.root_label, 1)
        self.b_refresh = QPushButton("Refresh")
        row2.addWidget(self.b_refresh)
        ll.addLayout(row2)
        self.tree = QTreeWidget()
        self.tree.setHeaderLabels(["device / session", "state"])
        self.tree.setColumnWidth(0, 260)
        ll.addWidget(self.tree, 1)
        row3 = QHBoxLayout()
        self.b_parse = QPushButton("Parse now")
        self.b_parse.setToolTip("Parse the selected session's raw file (for sessions offloaded without parsing).")
        self.b_align = QPushButton("Align with DAQ file...")
        self.b_align.setToolTip("Fit the backpack's IR sync stream to a DAQ recording of the sync emitter and "
                                "write <session>_sync.json with the alignment and its quality.")
        self.b_open = QPushButton("Open folder")
        self.b_open.setToolTip("Open the selected session folder in Explorer.")
        for b in (self.b_parse, self.b_align, self.b_open):
            row3.addWidget(b)
        ll.addLayout(row3)
        bottom.addWidget(left)

        right = QTabWidget()
        self.summary = QPlainTextEdit()
        self.summary.setReadOnly(True)
        right.addTab(self.summary, "Summary")
        wave = QWidget()
        wl = QVBoxLayout(wave)
        self.wave_audio = WaveformView("audio")
        self.wave_ir = WaveformView("IR")
        self.wave_ir.setXLink(self.wave_audio)
        wl.addWidget(self.wave_audio)
        wl.addWidget(self.wave_ir)
        right.addTab(wave, "Waveform")
        spec = QWidget()
        sl = QVBoxLayout(spec)
        self.b_spec = QPushButton("Spectrogram of the current waveform window (max 120 s)")
        sl.addWidget(self.b_spec)
        self.spec = SpectrogramView()
        sl.addWidget(self.spec, 1)
        right.addTab(spec, "Spectrogram")
        self.imu = ImuView()
        right.addTab(self.imu, "IMU")
        self.cov = CoverageView()
        right.addTab(self.cov, "Sync coverage")
        bottom.addWidget(right)
        bottom.setSizes([380, 900])
        split.addWidget(bottom)
        split.setSizes([260, 700])

        self.b_query.clicked.connect(self.query)
        self.b_offload.clicked.connect(lambda: self.offload(selected_only=True))
        self.b_offload_all.clicked.connect(lambda: self.offload(selected_only=False))
        self.b_refresh.clicked.connect(self.refresh_tree)
        self.tree.currentItemChanged.connect(self.show_session)
        self.b_parse.clicked.connect(self.parse_current)
        self.b_align.clicked.connect(self.align_current)
        self.b_open.clicked.connect(self.open_folder)
        self.b_spec.clicked.connect(self.make_spectrogram)
        ctx.registry.changed.connect(self.refresh_dock_combo)
        self.current_dir = None
        self.audio_mm = None
        self.refresh_dock_combo()
        self.refresh_tree()

    # ------------------------------------------------------------------ dock
    def refresh_dock_combo(self):
        cur = self.dock_combo.currentData()
        self.dock_combo.blockSignals(True)
        self.dock_combo.clear()
        for d in self.ctx.registry.sorted():
            if d.docked:
                self.dock_combo.addItem(f"{self.ctx.label(d)}  on {d.com_port}", d.id)
        if cur is not None:
            i = self.dock_combo.findData(cur)
            if i >= 0:
                self.dock_combo.setCurrentIndex(i)
        self.dock_combo.blockSignals(False)
        self.show_sessions()

    def _dock_device(self):
        dev_id = self.dock_combo.currentData()
        if dev_id is None:
            QMessageBox.information(self, "No docked backpack", "No Weecorder COM port found. Dock a backpack and wait a few seconds.")
            return None
        return self.ctx.registry.devices.get(dev_id)

    def query(self):
        dev = self._dock_device()
        if dev is None:
            return
        if not dev.sessions and dev.status.get("state") not in ("idle", "offload"):
            if QMessageBox.question(self, "Query sessions",
                                    f"Query {self.ctx.label(dev)} on {dev.com_port}?\n\nThis is the first USB "
                                    "command to it: if it is still recording, the session is finalized now, and "
                                    "the backpack stays in offload mode until undocked.",
                                    QMessageBox.Yes | QMessageBox.No, QMessageBox.Yes) != QMessageBox.Yes:
                return
        port = dev.com_port

        def done(result, dev=dev):
            meta, sessions = result
            real = self.ctx.registry.resolve_usb(port, meta.get("device", dev.id), meta, sessions)
            self.ctx.log.append(real.id, "info", f"{len(sessions)} sessions on card")
            self.refresh_dock_combo()
            i = self.dock_combo.findData(real.id)
            if i >= 0:
                self.dock_combo.setCurrentIndex(i)
            self.show_sessions()

        self.ctx.run_job(f"INFO {port}", transport.usb_info, self.ctx.worker, port, lock="usb", on_done=done)

    def show_sessions(self):
        self.sessions.setRowCount(0)
        dev_id = self.dock_combo.currentData()
        dev = self.ctx.registry.devices.get(dev_id) if dev_id else None
        if dev is None:
            return
        for s in dev.sessions:
            r = self.sessions.rowCount()
            self.sessions.insertRow(r)
            ep = s.get("start_epoch") or 0
            started = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(ep)) if ep else "unknown"
            dur = s.get("duration_est_s")
            vals = [str(s["idx"]), started, f"{dur / 3600:.2f} h" if dur else "", f"{s['len'] * 512 / 2**20:.0f} MiB",
                    str(s.get("overruns", "")), str(s.get("layout_version", ""))]
            for c, v in enumerate(vals):
                self.sessions.setItem(r, c, QTableWidgetItem(v))

    def offload(self, selected_only: bool):
        dev = self._dock_device()
        if dev is None:
            return
        if dev.placeholder or not dev.sessions:
            QMessageBox.information(self, "Query first", "Query the sessions on this backpack first.")
            return
        if selected_only:
            rows = sorted({i.row() for i in self.sessions.selectedIndexes()})
            sessions = [dev.sessions[r] for r in rows]
        else:
            sessions = list(dev.sessions)
        if not sessions:
            QMessageBox.information(self, "Nothing selected", "Select sessions in the table, or use Offload all.")
            return
        erase = self.cb_erase.isChecked()
        total_mib = sum(s["len"] * 512 / 2**20 for s in sessions)
        msg = (f"Offload {len(sessions)} session(s), {total_mib:.0f} MiB, from {self.ctx.label(dev)}?")
        if erase:
            msg += ("\n\nAfter a successful download the card's session directory will be ERASED. "
                    "Sessions not downloaded will be lost.")
            if QMessageBox.warning(self, "Offload and erase", msg, QMessageBox.Yes | QMessageBox.No,
                                   QMessageBox.No) != QMessageBox.Yes:
                return
        elif QMessageBox.question(self, "Offload", msg, QMessageBox.Yes | QMessageBox.No,
                                  QMessageBox.Yes) != QMessageBox.Yes:
            return
        parse_after = self.cb_parse.isChecked()

        def done(paths, dev=dev):
            self.ctx.log.append(dev.id, "offload", f"{len(paths)} sessions -> {paths[0].parent.parent.parent if paths else ''}"
                                + ("; card erased" if erase else ""))
            if erase:
                dev.sessions = []
                self.show_sessions()
            self.refresh_tree()
            if parse_after:
                for p in paths:
                    self.parse_file(p, dev.id)

        self.ctx.run_job(f"offload {self.ctx.label(dev)}", transport.usb_offload, self.ctx.worker, dev.com_port,
                         dev.id, sessions, self.ctx.config.data_root, erase, lock="usb", on_done=done)

    # ------------------------------------------------------------------ data root
    def refresh_tree(self):
        self.root_label.setText(str(self.ctx.config.data_root))
        self.tree.clear()
        root = self.ctx.config.data_root
        if not root.exists():
            return
        for ddir in sorted(p for p in root.iterdir() if p.is_dir() and p.name not in ("checks",)):
            nick = self.ctx.config.nickname(ddir.name)
            top = QTreeWidgetItem([f"{ddir.name}" + (f"  ({nick})" if nick else ""), ""])
            top.setData(0, Qt.UserRole, str(ddir))
            for sdir in sorted((p for p in ddir.iterdir() if p.is_dir()), reverse=True):
                parsed = any(sdir.glob("*_meta.json"))
                raw = any((sdir / "raw").glob("*.wee")) if (sdir / "raw").exists() else False
                state = "parsed" if parsed else ("raw" if raw else "empty")
                it = QTreeWidgetItem([sdir.name, state])
                it.setData(0, Qt.UserRole, str(sdir))
                top.addChild(it)
            self.tree.addTopLevelItem(top)
            top.setExpanded(True)

    def _session_dir(self) -> pathlib.Path | None:
        it = self.tree.currentItem()
        if it is None or it.parent() is None:
            return None
        return pathlib.Path(it.data(0, Qt.UserRole))

    def show_session(self, *_):
        sdir = self._session_dir()
        self.current_dir = sdir
        self.summary.clear()
        if sdir is None:
            return
        metas = sorted(sdir.glob("*_meta.json"))
        if not metas:
            raws = list((sdir / "raw").glob("*.wee")) if (sdir / "raw").exists() else []
            self.summary.setPlainText("Not parsed yet." + (f"\nRaw: {raws[0].name} ({raws[0].stat().st_size / 2**20:.0f} MiB)" if raws else ""))
            return
        meta = json.loads(metas[0].read_text())
        self.summary.setPlainText(self.format_summary(meta))
        stem = metas[0].name[:-len("_meta.json")]
        try:
            self.audio_mm, fs = wav_memmap(sdir / f"{stem}_audio.wav")
            self.wave_audio.set_source(self.audio_mm, fs)
            ir_mm, _ = wav_memmap(sdir / f"{stem}_ir.wav")
            self.wave_ir.set_source(ir_mm, fs)
            self.fs = fs
        except Exception as e:  # noqa: BLE001
            self.summary.appendPlainText(f"\n(waveforms unavailable: {e})")
        streams = {}
        for name in ("body", "head"):
            p = sdir / f"{stem}_imu_{name}.npz"
            if p.exists():
                with np.load(p) as z:
                    streams[name] = {k: z[k] for k in ("accel_frame", "accel_g", "gyro_frame", "gyro_dps") if k in z}
        self.imu.set_data(streams, meta["sample_rate_hz"])
        if "sync" in meta and "frames_per_window" in meta["sync"]:
            self.cov.set_report(meta["sync"])
        else:
            self.cov.clear()

    @staticmethod
    def format_summary(meta: dict) -> str:
        lines = []
        dur = meta.get("duration_s", 0)
        ep = meta.get("start_epoch", 0)
        lines.append(f"device {meta.get('device_id')}   layout v{meta.get('layout_version')}   "
                     f"started {time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(ep)) if ep else 'unknown'}")
        lines.append(f"duration {dur / 3600:.2f} h ({dur:.0f} s), sample rate {meta.get('sample_rate_hz', 0):.3f} Hz, "
                     f"overruns {meta.get('overruns')}, battery at start {meta.get('start_battery_mv')} mV, "
                     f"SOC {meta.get('start_soc_pct')} %")
        if "flags" in meta:
            lines.append("flags: " + ", ".join(k for k, v in meta["flags"].items() if v))
        ch = meta.get("chunks", {})
        if ch:
            lines.append(f"audio buffers {ch.get('saadc_chunks')}, dropped {ch.get('dropped_buffers')}, "
                         f"IMU chunks {ch.get('imu_chunks')}")
        s = meta.get("sync", {})
        if "frames_decoded" in s:
            lines.append(f"\nSYNC: {s['frames_decoded']} frames decoded of ~{s['frames_expected']} "
                         f"({s['decoded_pct']} %); {s['windows_with_sync_pct']} % of minutes have sync; "
                         f"longest gap {s['longest_gap_s']} s")
            for g in s.get("largest_gaps", [])[:5]:
                lines.append(f"   gap {g['duration_s']:.0f} s at {g['start_s'] / 60:.1f} min")
        for w in s.get("warnings", []):
            lines.append("   " + w)
        for name, im in meta.get("imu_streams", {}).items():
            lines.append(f"\nIMU {name}: {im['accel_samples']} samples, {im['anchors']} anchors, "
                         f"lost {im.get('dropped_samples', 0)}, overrun-flagged drains {im.get('chunks_flagged_overrun', 0)}")
            for w in im.get("warnings", []):
                lines.append("   " + w)
        return "\n".join(lines)

    def parse_current(self):
        sdir = self._session_dir()
        if sdir is None:
            return
        raws = list((sdir / "raw").glob("*.wee")) if (sdir / "raw").exists() else []
        if not raws:
            QMessageBox.information(self, "No raw file", "This session folder has no raw/*.wee file.")
            return
        self.parse_file(raws[0], sdir.parent.name)

    def parse_file(self, wee_path: pathlib.Path, device_id: str):
        def done(result):
            out_dir, text = result
            self.ctx.log.append(device_id, "parse", text.strip().splitlines()[-1] if text.strip() else str(out_dir))
            self.refresh_tree()
            if self.current_dir == out_dir:
                self.show_session()

        self.ctx.run_job(f"parse {wee_path.name}", transport.parse_session, self.ctx.worker, wee_path,
                         lock=None, on_done=done)

    def align_current(self):
        sdir = self._session_dir()
        if sdir is None:
            return
        irs = sorted(sdir.glob("*_ir.wav"))
        if not irs:
            QMessageBox.information(self, "Parse first", "Alignment needs the parsed IR stream.")
            return
        daq, _ = QFileDialog.getOpenFileName(self, "DAQ loopback recording", str(sdir),
                                             "Signals (*.wav *.npy *.txt);;All files (*)")
        if not daq:
            return
        fs_daq = None
        if not daq.lower().endswith(".wav"):
            from PySide6.QtWidgets import QInputDialog
            fs_daq, ok = QInputDialog.getDouble(self, "DAQ sample rate", "Hz:", 10000.0, 1.0, 1e7, 3)
            if not ok:
                return

        async def job_fn(job, worker):
            import weecorder_sync as ws
            argv = [str(irs[0]), daq] + (["--fs-daq", str(fs_daq)] if fs_daq else [])
            job.report("aligning (decoding both records)")
            rc = await worker.blocking(ws.cli_align, argv)
            rep = json.loads(irs[0].with_name(irs[0].name.replace("_ir.wav", "_sync.json")).read_text())
            return rc, rep

        def done(result):
            rc, rep = result
            txt = json.dumps({k: v for k, v in rep.items() if k != "backpack_coverage"}, indent=2)
            self.summary.appendPlainText("\nALIGNMENT:\n" + txt)
            self.ctx.log.append(sdir.parent.name, "align", "; ".join(rep.get("warnings", [])) or "ok", ok=rc == 0)

        self.ctx.run_job("align", job_fn, self.ctx.worker, on_done=done)

    def open_folder(self):
        sdir = self._session_dir() or self.ctx.config.data_root
        import os
        os.startfile(str(sdir))  # Windows

    def make_spectrogram(self):
        if self.audio_mm is None:
            return
        (x0, x1), _ = self.wave_audio.viewRange()
        self.spec.set_window(self.audio_mm, self.fs, max(0.0, x0), x1)
