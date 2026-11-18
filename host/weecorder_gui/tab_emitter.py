"""IR sync tab: find the sync emitter (Arduino on USB), see whether it is
running, start it (frame 0) or stop it.
"""
from __future__ import annotations

import time

from PySide6.QtCore import QTimer
from PySide6.QtWidgets import (QFormLayout, QGroupBox, QHBoxLayout, QLabel, QMessageBox, QPlainTextEdit,
                               QPushButton, QVBoxLayout, QWidget)

from . import transport

HELP_HTML = """
<p>The <b>IR sync emitter</b> is the Arduino that drives the IR light boards over the cage with a
running frame number (100 bit/s, one frame every 320 ms). Every backpack records it on its IR channel
and the DAQ records the same signal by wire, which is what lets recordings be aligned afterwards.</p>
<p>It <b>starts by itself at power-up</b>; the controls here are for checking that it is running, and
for stopping or restarting it on purpose. <b>Start always restarts the frame counter at 0.</b> A
backpack recording at that moment sees the counter jump, so start or stop the emitter before the
backpacks start, or after they stop, unless that jump is wanted.</p>
<p><i>Detect</i> looks for an Arduino on this computer's USB ports and asks it to identify itself. An
Arduino that does not answer is probably running the old sketch without serial control: upload
<code>firmware/sync_emitter/sync_emitter.ino</code>. The port is opened in a way that does not reset
the Arduino; other programs (the Arduino IDE's serial monitor, for one) do reset it when they open
the port, which restarts the counter.</p>
"""


class EmitterTab(QWidget):
    REFRESH_MS = 10000

    def __init__(self, ctx):
        super().__init__()
        self.ctx = ctx
        self.port = None
        self.last_status = None
        lay = QVBoxLayout(self)

        box = QGroupBox("IR sync emitter (Arduino on USB)")
        bl = QVBoxLayout(box)
        self.head_label = QLabel("not looked for yet")
        self.head_label.setWordWrap(True)
        bl.addWidget(self.head_label)

        form = QFormLayout()
        self.l_port = QLabel("")
        self.l_ident = QLabel("")
        self.l_running = QLabel("")
        self.l_frame = QLabel("")
        self.l_up = QLabel("")
        self.l_checked = QLabel("")
        form.addRow("Port", self.l_port)
        form.addRow("Sketch", self.l_ident)
        form.addRow("Output", self.l_running)
        form.addRow("Frame counter", self.l_frame)
        form.addRow("Arduino uptime", self.l_up)
        form.addRow("Last checked", self.l_checked)
        bl.addLayout(form)

        row = QHBoxLayout()
        self.b_detect = QPushButton("Detect IR sync system")
        self.b_detect.setToolTip("Look for the emitter's Arduino on USB and ask whether it is running. "
                                 "Also happens at startup. Does not reset or change the emitter.")
        self.b_refresh = QPushButton("Refresh status")
        self.b_refresh.setToolTip("Ask the emitter for its state and frame counter again (also automatic every "
                                  f"{self.REFRESH_MS // 1000} s once detected).")
        self.b_start = QPushButton("Start (frame 0)")
        self.b_start.setToolTip("Start the IR code with the frame counter at 0. If it is already running, the "
                                "counter restarts at 0. Asks for confirmation.")
        self.b_stop = QPushButton("Stop")
        self.b_stop.setToolTip("Hold the IR output off. Backpacks recording meanwhile have no sync signal. "
                               "Asks for confirmation.")
        for b in (self.b_detect, self.b_refresh, self.b_start, self.b_stop):
            b.setStatusTip(b.toolTip())
            row.addWidget(b)
        row.addStretch()
        bl.addLayout(row)
        lay.addWidget(box)

        help_label = QLabel(HELP_HTML)
        help_label.setWordWrap(True)
        lay.addWidget(help_label)

        self.replies = QPlainTextEdit()
        self.replies.setReadOnly(True)
        self.replies.setMaximumBlockCount(300)
        lay.addWidget(QLabel("Emitter replies"))
        lay.addWidget(self.replies, 1)

        self.b_detect.clicked.connect(self.detect)
        self.b_refresh.clicked.connect(self.refresh_status)
        self.b_start.clicked.connect(self.start_emitter)
        self.b_stop.clicked.connect(self.stop_emitter)

        self.timer = QTimer(self)
        self.timer.timeout.connect(self._auto_refresh)
        self.timer.start(self.REFRESH_MS)
        self._set_found(False)
        self.detect()

    # ------------------------------------------------------------------ helpers
    def _log(self, text):
        self.replies.appendPlainText(f"[{time.strftime('%H:%M:%S')}] {text}")

    def _set_found(self, found: bool):
        for b in (self.b_refresh, self.b_start, self.b_stop):
            b.setEnabled(found)
        if not found:
            self.port = None
            self.last_status = None
            for l in (self.l_port, self.l_ident, self.l_running, self.l_frame, self.l_up):
                l.setText("")

    def _show_status(self, st: dict):
        self.last_status = st
        frame = st.get("frame", 0)
        if st.get("running"):
            self.l_running.setText("running")
            self.l_running.setStyleSheet("color: #2a7; font-weight: bold;")
        else:
            self.l_running.setText("STOPPED (no sync signal)")
            self.l_running.setStyleSheet("color: #c22; font-weight: bold;")
        self.l_frame.setText(f"{frame}  ({frame * 0.32:.0f} s since start)")
        up = st.get("up_s")
        self.l_up.setText(f"{up} s ({up / 3600:.1f} h)" if isinstance(up, int) else str(up))
        self.l_checked.setText(time.strftime("%H:%M:%S"))
        self.head_label.setText(("✓ emitter running on " if st.get("running") else "✗ emitter STOPPED on ") +
                                str(self.port))
        self.head_label.setStyleSheet("color: #2a7;" if st.get("running") else "color: #c22;")

    def _show_missing(self, msg: str):
        self._set_found(False)
        self.head_label.setText("✗ " + msg)
        self.head_label.setStyleSheet("color: #c22;")
        self.l_checked.setText(time.strftime("%H:%M:%S"))

    # ------------------------------------------------------------------ actions
    def detect(self):
        self.head_label.setText("looking for the emitter ...")
        self.head_label.setStyleSheet("")

        def done(found):
            self.port = found["port"]
            self.l_port.setText(f"{found['port']}  ({found['description']})")
            self.l_ident.setText(found["ident"])
            self._set_found(True)
            self._show_status(found["status"])
            self._log(f"{found['port']}: {found['ident']}; {transport.emitter_status_text(found['status'])}")

        def fail(msg):
            self._show_missing(msg)
            self._log(f"detect: {msg}")

        self.ctx.run_job("emitter detect", transport.emitter_detect, self.ctx.worker, lock="emitter",
                         on_done=done, on_fail=fail)

    def _auto_refresh(self):
        if self.port and self.isVisible():
            self.refresh_status(quiet=True)

    def refresh_status(self, quiet: bool = False):
        if not self.port:
            return

        def done(st):
            self._show_status(st)
            if not quiet:
                self._log(f"{self.port}: {transport.emitter_status_text(st)}")

        def fail(msg):
            self._show_missing(f"lost the emitter on {self.port}: {msg}")
            self._log(f"status: {msg}")

        self.ctx.run_job("emitter status", transport.emitter_command, self.ctx.worker, self.port, "STATUS",
                         lock="emitter", on_done=done, on_fail=fail)

    def _recording_caveat(self) -> str:
        rec = [self.ctx.label(d) for d in self.ctx.registry.devices.values()
               if d.status and d.status.get("state") == "recording"]
        if rec:
            return ("\n\nAt their last STATUS these backpacks were recording:\n  " + "\n  ".join(rec) +
                    "\nTheir IR channel will see the change mid-session.")
        return ""

    def start_emitter(self):
        if not self.port:
            return
        if QMessageBox.question(self, "Start emitter",
                                "Start the IR sync code with the frame counter at 0?\n\nIf it is already running, "
                                "the counter restarts at 0." + self._recording_caveat(),
                                QMessageBox.Yes | QMessageBox.No, QMessageBox.No) != QMessageBox.Yes:
            return
        self._send("START", "emitter_start")

    def stop_emitter(self):
        if not self.port:
            return
        if QMessageBox.question(self, "Stop emitter",
                                "Stop the IR sync code? The cage has no sync signal until it is started again "
                                "(or the Arduino is power-cycled)." + self._recording_caveat(),
                                QMessageBox.Yes | QMessageBox.No, QMessageBox.No) != QMessageBox.Yes:
            return
        self._send("STOP", "emitter_stop")

    def _send(self, cmd: str, action: str):
        def done(st):
            self._show_status(st)
            text = transport.emitter_status_text(st)
            self._log(f"{self.port}: {cmd}: {text}")
            self.ctx.log.append("", action, f"{self.port}: {text}")

        def fail(msg):
            self._log(f"{cmd}: FAILED: {msg}")
            self.ctx.log.append("", action, msg, ok=False)
            self.refresh_status(quiet=True)

        self.ctx.run_job(f"emitter {cmd}", transport.emitter_command, self.ctx.worker, self.port, cmd,
                         lock="emitter", on_done=done, on_fail=fail)
