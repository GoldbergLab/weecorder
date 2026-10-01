"""Plot widgets: decimated waveform browser over a memory-mapped WAV,
spectrogram of the visible window, IMU traces, sync coverage bars, and a
matplotlib canvas for the sensor-check figure.
"""
from __future__ import annotations

import pathlib
import struct

import numpy as np
import pyqtgraph as pg
from PySide6.QtWidgets import QVBoxLayout, QWidget

pg.setConfigOptions(antialias=False, background="w", foreground="k")


def wav_memmap(path) -> tuple[np.memmap, float]:
    """(int16 memmap of the samples, sample rate) for a 16-bit mono WAV."""
    path = pathlib.Path(path)
    with open(path, "rb") as f:
        riff = f.read(12)
        if riff[:4] != b"RIFF" or riff[8:12] != b"WAVE":
            raise ValueError(f"{path}: not a WAV file")
        fs, nch, bits = None, 1, 16
        while True:
            head = f.read(8)
            if len(head) < 8:
                raise ValueError(f"{path}: no data chunk")
            cid, size = head[:4], struct.unpack("<I", head[4:])[0]
            if cid == b"fmt ":
                fmt = f.read(size)
                _tag, nch, fs, _br, _ba, bits = struct.unpack("<HHIIHH", fmt[:16])
            elif cid == b"data":
                offset = f.tell()
                break
            else:
                f.seek(size + (size & 1), 1)
    if bits != 16 or nch != 1:
        raise ValueError(f"{path}: expected 16-bit mono")
    n = (path.stat().st_size - offset) // 2
    return np.memmap(path, dtype="<i2", mode="r", offset=offset, shape=(n,)), float(fs)


class WaveformView(pg.PlotWidget):
    """Min/max-decimated view of a long int16 signal; re-decimates on zoom."""

    MAX_POINTS = 3000

    def __init__(self, label="", **kw):
        super().__init__(**kw)
        self.x = None
        self.fs = 1.0
        self.curve = pg.PlotCurveItem(pen=pg.mkPen((30, 90, 200), width=1))
        self.addItem(self.curve)
        self.setLabel("bottom", "time", units="s")
        self.setLabel("left", label, units="LSB")
        self.sigXRangeChanged.connect(self._update)
        self._busy = False

    def set_source(self, x, fs: float):
        self.x, self.fs = x, float(fs)
        dur = len(x) / self.fs if len(x) else 1.0
        self.setLimits(xMin=0, xMax=dur)
        self.setXRange(0, dur, padding=0)
        self._update()

    def _update(self, *_):
        if self.x is None or self._busy:
            return
        self._busy = True
        try:
            (x0, x1), _ = self.viewRange()
            i0 = max(0, int(x0 * self.fs))
            i1 = min(len(self.x), int(x1 * self.fs) + 1)
            n = i1 - i0
            if n <= 0:
                return
            if n <= 2 * self.MAX_POINTS:
                seg = np.asarray(self.x[i0:i1], dtype=np.float32)
                t = (i0 + np.arange(n)) / self.fs
                self.curve.setData(t, seg)
                return
            binsz = n // self.MAX_POINTS
            m = (n // binsz) * binsz
            seg = np.asarray(self.x[i0:i0 + m]).reshape(-1, binsz)
            mn = seg.min(axis=1).astype(np.float32)
            mx = seg.max(axis=1).astype(np.float32)
            y = np.empty(2 * len(mn), dtype=np.float32)
            y[0::2], y[1::2] = mn, mx
            tb = (i0 + np.arange(len(mn)) * binsz + binsz / 2) / self.fs
            t = np.repeat(tb, 2)
            self.curve.setData(t, y)
        finally:
            self._busy = False


class SpectrogramView(QWidget):
    """STFT of the current waveform window (capped at MAX_S seconds)."""

    MAX_S = 120.0

    def __init__(self):
        super().__init__()
        self.plot = pg.PlotWidget()
        self.img = pg.ImageItem()
        self.plot.addItem(self.img)
        self.plot.setLabel("bottom", "time", units="s")
        self.plot.setLabel("left", "frequency", units="Hz")
        try:
            self.img.setColorMap(pg.colormap.get("viridis"))
        except Exception:  # noqa: BLE001 - older pyqtgraph
            pass
        lay = QVBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.addWidget(self.plot)
        self.note = pg.TextItem(color="k")
        self.plot.addItem(self.note)

    def set_window(self, x, fs: float, t0: float, t1: float):
        from scipy.signal import spectrogram

        t1 = min(t1, t0 + self.MAX_S)
        i0, i1 = max(0, int(t0 * fs)), min(len(x), int(t1 * fs))
        if i1 - i0 < 4096:
            return
        seg = np.asarray(x[i0:i1], dtype=np.float32)
        seg -= seg.mean()
        f, t, s = spectrogram(seg, fs=fs, nperseg=1024, noverlap=512, scaling="spectrum", mode="magnitude")
        db = 20 * np.log10(s + 1e-3)
        self.img.setImage(db.T, autoLevels=False, levels=(np.percentile(db, 5), np.percentile(db, 99.5)))
        self.img.setRect(pg.QtCore.QRectF(t0, 0, t[-1] - t[0] if len(t) > 1 else 1, f[-1]))
        self.plot.setLimits(xMin=t0, xMax=t0 + (t[-1] if len(t) else 1), yMin=0, yMax=f[-1])
        self.plot.setRange(xRange=(t0, t0 + t[-1]), yRange=(0, min(f[-1], 8000)), padding=0)
        self.note.setText(f"{t1 - t0:.0f} s window from {t0:.1f} s" + (" (capped)" if t1 - t0 >= self.MAX_S else ""))
        self.note.setPos(t0, min(f[-1], 8000))


class ImuView(QWidget):
    """Accelerometer and gyroscope traces for one or two IMUs on the audio timeline."""

    def __init__(self):
        super().__init__()
        self.acc = pg.PlotWidget(title="accelerometer (g)")
        self.gyr = pg.PlotWidget(title="gyroscope (dps)")
        for p in (self.acc, self.gyr):
            p.setLabel("bottom", "time", units="s")
            p.addLegend(offset=(10, 10))
            p.showGrid(x=True, y=True, alpha=0.3)
        self.gyr.setXLink(self.acc)
        lay = QVBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.addWidget(self.acc)
        lay.addWidget(self.gyr)

    def set_data(self, streams: dict, fs: float):
        """streams: {'body': npz-like dict with accel_frame, accel_g, gyro_frame, gyro_dps}"""
        self.acc.clear()
        self.gyr.clear()
        styles = {"body": pg.QtCore.Qt.SolidLine, "head": pg.QtCore.Qt.DashLine}
        colors = [(200, 40, 40), (40, 160, 40), (40, 60, 220)]
        for name, d in streams.items():
            for i, ax in enumerate("xyz"):
                pen = pg.mkPen(colors[i], width=1, style=styles.get(name, pg.QtCore.Qt.DotLine))
                c = self.acc.plot(np.asarray(d["accel_frame"]) / fs, np.asarray(d["accel_g"])[:, i],
                                  pen=pen, name=f"{name} {ax}")
                c.setDownsampling(auto=True, method="peak")
                c.setClipToView(True)
                c = self.gyr.plot(np.asarray(d["gyro_frame"]) / fs, np.asarray(d["gyro_dps"])[:, i],
                                  pen=pen, name=f"{name} {ax}")
                c.setDownsampling(auto=True, method="peak")
                c.setClipToView(True)


class CoverageView(pg.PlotWidget):
    """Sync frames decoded per minute across the session."""

    def __init__(self):
        super().__init__()
        self.setLabel("bottom", "session time", units="min")
        self.setLabel("left", "sync frames / min")
        self.bars = None

    def set_report(self, rep: dict):
        self.clear()
        counts = np.asarray(rep.get("frames_per_window", []), dtype=float)
        if not len(counts):
            return
        w = rep.get("window_s", 60.0) / 60.0
        x = np.arange(len(counts)) * w
        nominal = 60.0 / 0.32 * w
        brushes = [pg.mkBrush(60, 160, 60) if c >= 0.5 * nominal else pg.mkBrush(220, 120, 30) if c > 0 else pg.mkBrush(200, 40, 40)
                   for c in counts]
        self.bars = pg.BarGraphItem(x=x + w / 2, height=counts, width=w * 0.9, brushes=brushes)
        self.addItem(self.bars)
        self.addLine(y=nominal, pen=pg.mkPen((0, 0, 0), style=pg.QtCore.Qt.DashLine))
        self.setLimits(xMin=0, xMax=max(x[-1] + w, 1), yMin=0)
        self.setRange(xRange=(0, x[-1] + w), yRange=(0, nominal * 1.15), padding=0)


class MplCanvas(QWidget):
    """A matplotlib figure inside Qt (used for the sensor-check figure)."""

    def __init__(self, width=12, height=7):
        super().__init__()
        from matplotlib.backends.backend_qtagg import FigureCanvasQTAgg, NavigationToolbar2QT
        from matplotlib.figure import Figure

        self.figure = Figure(figsize=(width, height))
        self.canvas = FigureCanvasQTAgg(self.figure)
        self.toolbar = NavigationToolbar2QT(self.canvas, self)
        lay = QVBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.addWidget(self.toolbar)
        lay.addWidget(self.canvas)

    def draw(self):
        self.canvas.draw_idle()
