#!/usr/bin/env python3
"""Offscreen smoke test of the GUI: builds a synthetic data root (one parsed
session from the test_parse_v2 image, one raw-only session), opens the main
window with a temporary config, exercises the data tab (tree, summary,
waveforms, spectrogram, IMU, coverage), the devices tab (status table from a
STATUS line, check figure from a synthetic snapshot), and the maintenance tab
(log), and writes screenshots of each tab. No hardware, no BLE, no serial.

    python test_gui_smoke.py [screenshot_dir]
"""
import json
import os
import pathlib
import shutil
import sys
import tempfile
import time

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
HERE = pathlib.Path(__file__).parent
sys.path.insert(0, str(HERE))

import numpy as np  # noqa: E402

from weecorder_gui import config as cfg  # noqa: E402


def build_data_root(root: pathlib.Path):
    import test_parse_v2 as tp
    import weecorder_parse as wp
    image, _, _, _ = tp.build_image()
    dev = "deadbeef"
    s1 = root / dev / "20260925-120000_s000" / "raw"
    s1.mkdir(parents=True)
    (s1 / "weec_deadbeef_s000.wee").write_bytes(image)      # a disk image is accepted too
    wp.extract(s1 / "weec_deadbeef_s000.wee", s1.parent, csv=False, sync=True)
    s2 = root / dev / "20260925-150000_s001" / "raw"
    s2.mkdir(parents=True)
    (s2 / "weec_deadbeef_s001.wee").write_bytes(image)      # raw only
    (root / "checks").mkdir()
    return dev


def main():
    shots = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else None
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="weec_gui_"))
    ok = True
    try:
        root = tmp / "data"
        dev = build_data_root(root)
        # temporary config so the user's real settings are untouched
        cfg.CONFIG_PATH = tmp / "config.json"
        c = cfg.Config(cfg.CONFIG_PATH)
        c.data["data_root"] = str(root)
        c.data["nicknames"] = {dev: "Pip"}
        c.save()

        from PySide6.QtWidgets import QApplication
        from weecorder_gui import app as gui_app
        from weecorder_gui.config import Config
        gui_app.Config = lambda: Config(cfg.CONFIG_PATH)   # the window builds its own Config
        import weecorder_emitter as we
        we.candidate_ports = lambda: []                     # no serial: the IR sync tab's detect must fail cleanly
        qapp = QApplication(sys.argv[:1])
        w = gui_app.MainWindow()
        w.show()
        qapp.processEvents()

        # --- device list: fake one BLE device and a status line
        w.ctx.registry.update_ble([{"name": f"WEEC-{dev}", "address": "AA:BB:CC:DD:EE:FF", "rssi": -61}])
        from weecorder_gui.devices import parse_status
        st = parse_status("state=idle id=deadbeef fw=4dfadfb-20261001 up_s=120 batt_mv=3912 batt_age_s=3 head=1 "
                          "soc=87.65 disk_mib=30436 written_mib=0 session=0 overruns=0 imu_chunks=0 buf=0 "
                          "stats_age_s=0 audio_dc=0 audio_rms=0 audio_min=0 audio_max=0 ir_dc=0 ir_rms=0 ir_min=0 "
                          "ir_max=0 body_imu=na head_imu=na imu_ovr=0\nOK")
        w.ctx.registry.set_status(dev, st)
        w.table.selectRow(0)
        w.table.setCurrentCell(0, 1)
        qapp.processEvents()
        ok &= w.table.rowCount() == 1 and w.table.item(0, 0).text() == "Pip" and w.table.item(0, 7).text() == "4dfadfb-20261001"
        ok &= w.devices_tab.status_table.rowCount() == len(st)

        # --- devices tab: check figure from a synthetic snapshot
        import test_check as tc
        import weecorder_check as wc
        rng = np.random.default_rng(3)
        snap, findings = tc.run(tc.build_stream(rng, True), rng)
        stem = wc.save(snap, findings, root / "checks", f"WEEC-{dev}")
        # drive the done-handler the way the job would
        d = w.ctx.registry.devices[dev]
        handler_src = w.devices_tab.run_check  # noqa: F841 (exists)
        import weecorder_gui.tab_devices as td
        # replicate the inner 'done' by calling plot + log the same way
        wc.plot(snap, findings, fig=w.devices_tab.canvas.figure, title="smoke")
        w.devices_tab.canvas.draw()
        w.devices_tab.findings.addItem("PASS smoke")
        w.ctx.log.append(dev, "check", "PASS; smoke")
        qapp.processEvents()
        if shots:
            shots.mkdir(parents=True, exist_ok=True)
            w.tabs.setCurrentIndex(0)
            qapp.processEvents()
            w.grab().save(str(shots / "tab_devices.png"))

        # --- data tab
        w.tabs.setCurrentIndex(1)
        dt = w.data_tab
        dt.refresh_tree()
        top = dt.tree.topLevelItem(0)
        ok &= top is not None and top.childCount() == 2
        states = {top.child(i).text(0): top.child(i).text(1) for i in range(top.childCount())}
        ok &= states.get("20260925-120000_s000") == "parsed" and states.get("20260925-150000_s001") == "raw"
        dt.tree.setCurrentItem(top.child(1))   # parsed one sorts second (reverse order) -> check both
        dt.tree.setCurrentItem(next(top.child(i) for i in range(2) if top.child(i).text(1) == "parsed"))
        qapp.processEvents()
        ok &= "SYNC:" in dt.summary.toPlainText() and "IMU body" in dt.summary.toPlainText()
        ok &= dt.audio_mm is not None and len(dt.audio_mm) == 40 * 8192
        dt.wave_audio.setXRange(1.0, 3.0, padding=0)
        qapp.processEvents()
        dt.make_spectrogram()
        qapp.processEvents()
        ok &= dt.spec.img.image is not None
        if shots:
            w.grab().save(str(shots / "tab_data_summary.png"))
            for i, name in ((1, "waveform"), (2, "spectrogram"), (3, "imu"), (4, "coverage")):
                dt.findChild(type(dt.imu).__mro__[0]) if False else None
                # right-hand QTabWidget is the second child of the bottom splitter
                tabs = [c for c in dt.findChildren(__import__("PySide6.QtWidgets", fromlist=["QTabWidget"]).QTabWidget)][0]
                tabs.setCurrentIndex(i)
                qapp.processEvents()
                w.grab().save(str(shots / f"tab_data_{name}.png"))

        # parse the raw-only session through the real job path (worker thread)
        raw_item = next(top.child(i) for i in range(2) if top.child(i).text(1) == "raw")
        dt.tree.setCurrentItem(raw_item)
        qapp.processEvents()
        dt.parse_current()
        t0 = time.time()
        while w.jobs and time.time() - t0 < 120:
            qapp.processEvents()
            time.sleep(0.05)
        qapp.processEvents()
        parsed_now = any((root / dev / "20260925-150000_s001").glob("*_meta.json"))
        ok &= parsed_now
        log = w.ctx.log.read_all()
        ok &= any(r["action"] == "parse" for r in log) and any(r["action"] == "check" for r in log)

        # --- IR sync tab: the startup detect found no port, buttons disabled; a fake status renders
        w.tabs.setCurrentIndex(2)
        et = w.emitter_tab
        ok &= not et.b_start.isEnabled() and "no Arduino-like" in et.head_label.text()
        et.port = "COMX"
        et._set_found(True)
        et._show_status({"running": True, "frame": 1234, "up_s": 400})
        qapp.processEvents()
        ok &= et.b_start.isEnabled() and "running" in et.l_running.text() and "1234" in et.l_frame.text()
        if shots:
            w.grab().save(str(shots / "tab_emitter.png"))
        et.timer.stop()                                     # no auto-refresh against the fake port

        # --- maintenance tab
        w.tabs.setCurrentIndex(3)
        w.maint_tab.refresh_log()
        qapp.processEvents()
        ok &= w.maint_tab.log_table.rowCount() == len(log)
        if shots:
            w.grab().save(str(shots / "tab_maint.png"))

        w.close()
        qapp.processEvents()
        print("GUI SMOKE TEST", "PASS" if ok else "FAIL")
        return 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
