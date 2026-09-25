# Weecorder host tools

Requires Python 3.9+ with `pyserial` and `numpy`
(`pip install pyserial numpy`).

## Typical post-session workflow

Dock the backpack(s), then:

```powershell
python weecorder_offload.py list                     # see connected devices
python weecorder_offload.py download --out data\2026-09-02 --erase
python weecorder_parse.py data\2026-09-02\*.wee --out data\2026-09-02
```

`download` pulls every session off the device as a `.wee` file (raw session
header + data sectors, CRC-verified in 32 KiB chunks) and `--erase` clears the
device's session directory afterward. `parse` turns each `.wee` into
`*_audio.wav`, `*_ir.wav`, and `*_meta.json`.

Multiple docked devices: each enumerates as its own COM port (with a unique
USB serial number), so run one `download --port COMx` per device — in parallel
terminals if you like.

Note: sending *any* command to a device stops its in-progress recording and
finalizes the session. Only talk to docked devices, never one on a bird.

`weecorder_parse.py` also accepts a full raw disk image (e.g. `dd` of a card)
and extracts every session listed in its superblock.

Exact sample rate: WAV headers carry the rounded integer rate (22 039 Hz); for
cross-device alignment use the exact rational rate in the JSON
(`sample_rate_num / sample_rate_den` = 16 MHz / 726) together with the IR sync
channel.

## Layout v2 (2026-09-25)

`weecorder_parse.py` reads both layouts. v2 sessions add `<stem>_imu_head.npz`
and `<stem>_imu_body.npz` (accelerometer in g, gyroscope in dps, each sample
placed on the audio frame axis by a per-session fit of the IMU's own 25 µs
clock to the audio counter) and report dropped SAADC buffers as zero-filled
gaps with their positions in the JSON. `test_parse_v2.py` builds a synthetic
card image (dropped buffers, wrapped IMU timestamps, a v1 session) and checks
the parser end to end.

## weecorder_sync.py — IR sync code decoder and alignment

Defines the cage IR sync code (backpack spec §8.1: 100 bit/s Manchester,
320 ms frames = marker + 24-bit counter + CRC-4) and provides:

- `decode(signal, fs)` — frames (marker sample index, counter) from a sampled
  IR channel: the backpack's IR stream or the DAQ loopback. Block-wise and
  vectorised (about 1 min per 12 h of backpack IR); full yield down to a
  3:1 signal-to-noise ratio.
- `align(frames_backpack, frames_daq, fs_bp, fs_daq)` — robust straight-line
  map from backpack samples to DAQ samples (handles counter wrap and an
  emitter reset), with residual RMS and the backpack clock error in ppm.
- `coverage_report(frames, fs, n_samples)` — per-session sync quality from
  one stream alone: frames decoded vs expected, per-minute frame counts,
  longest gap, the five largest gaps, and warnings.
- `alignment_report(...)` — the same plus fit quality: pairs used, matched
  fraction, residual RMS, clock error, and warnings.
- `python weecorder_sync.py selftest` — synthetic end-to-end check.
- `python weecorder_sync.py align <stem>_ir.wav <daq_loopback.wav|.npy|.txt>
  [--fs-daq HZ]` — decode both, fit, and write `<stem>_sync.json` (the
  alignment report). Warnings go to stderr; exit code 2 on SEVERE.

### Sync quality warnings

`weecorder_parse.py` runs the coverage analysis on every extracted session
(skip with `--no-sync`) and stores it as the `sync` block of
`<stem>_meta.json`; `align` stores the fuller record in `<stem>_sync.json`.
Both print warnings to stderr:

| condition | level | meaning |
|---|---|---|
| < 10 frames decoded | SEVERE | no alignment possible (emitter off, sensor dead, wrong channel) |
| gap > 10 min without a frame | SEVERE | the fit bridges the gap on clock stability alone; a few ms of error possible inside it |
| gap > 2 min | WARN | shadowed stretch; sub-ms alignment still expected (crystal drifts a few ppm) |
| < 50 % of minutes contain a frame | WARN | mostly shadowed session |
| residual RMS > 1 ms (align) | WARN | check sample rates and edge quality |
| < 90 % of backpack frames found in DAQ record (align) | WARN | loopback channel incomplete |
| clock error > 200 ppm (align) | WARN | wrong `fs` somewhere |

The per-minute `frames_per_window` list (nominal 18.75 frames per minute)
shows where in the session the shadowing happened.

The emitter is `../firmware/sync_emitter/sync_emitter.ino` (any Arduino,
always on).
