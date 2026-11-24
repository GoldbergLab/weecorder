# Weecorder host tools

Requires Python 3.9+ with `pyserial` and `numpy`
(`pip install pyserial numpy`).

## Lab GUI (weecorder_gui)

One window for everything a grad student does with the backpacks, built on
the command-line tools below (which keep working on their own):

```
pip install PySide6 pyqtgraph pyserial bleak matplotlib scipy
python -m weecorder_gui        # from this directory, or double-click run_gui.cmd
```

- **Device list** (left): one row per backpack, merged across transports.
  BLE rows come from "Scan BLE"; docked rows appear within 5 s of docking,
  detected from the COM port's USB serial number without sending the
  backpack anything (the first USB command finalizes a running session, so
  that is left to the Data tab). Double-click the nickname column to name a
  backpack after its bird; names are stored in `~/.weecorder/config.json`.
- **Devices tab**: STATUS (with the running sensor statistics explained
  field by field), CHECK with the six-panel figure and PASS/WARN/FAIL
  verdicts, START (one wall-clock epoch for every selected backpack), STOP,
  IDENT. Commands go to all selected rows, one at a time.
- **Data tab**: query the sessions on a docked backpack (this finalizes a
  recording session and puts the backpack in offload mode; from firmware
  v0.1-172 it reboots to idle by itself 60 s after the last command, older
  builds stay in offload mode until undocked or sent REBOOT),
  offload selected or all sessions to
  `<data root>/<device id>/<start time>_sNNN/raw/*.wee`, optionally parse
  right away (default on, settable) and optionally erase the card. Below,
  a browser of the data root: summary of the meta JSON (sync coverage, IMU
  loss, overruns), decimated audio and IR waveforms of any length,
  spectrogram of the visible window, IMU traces, sync frames per minute,
  "Parse now" for raw-only sessions, and alignment against a DAQ loopback
  file (writes `<stem>_sync.json`).
- **IR sync tab**: detect the sync emitter's Arduino on USB, see whether
  it is running and at which frame, start it (always from frame 0) or stop
  it. Uses `weecorder_emitter.py` below.
- **Maintenance & log tab**: flash a release hex from `firmware/releases`
  to the backpack in dock slot 1 (needs `nrfutil` with its `device`
  command: `nrfutil install device`), erase a card, settings, and the
  session log: `<data root>/session_log.jsonl`, one line per start, stop,
  check, offload, parse, flash, with device, nickname, time and result.

All BLE and USB work runs on one background thread with a lock per
transport, so the window never blocks and two operations never share a
radio or port. `python test_gui_smoke.py [screenshot_dir]` exercises the
tabs offscreen on synthetic data.

Note on docked identification: Zephyr derives the USB serial number from
the chip's hardware id, which may not equal the 8-hex device id in the
backpack's name. Until the first INFO binds the two (remembered in the
config), a docked backpack is listed by its COM port only.

## Typical post-session workflow

Dock the backpack(s), then:

```powershell
python weecorder_offload.py list                     # see connected devices
python weecorder_offload.py download --out data\2026-09-02 --erase
python weecorder_parse.py data\2026-09-02\*.wee --out data\2026-09-02
```

`download` pulls every session off the device as a `.wee` file (raw session
header + data sectors, CRC-verified in 32 KiB chunks) and `--erase` clears the
device's session directory afterward. `--session N` (repeatable) downloads
only the named session(s); `--skip-existing` skips sessions whose `.wee`
file in `--out` is already complete, so a card that is never erased does not
get re-read every time. `parse` turns each `.wee` into `*_audio.wav`,
`*_ir.wav`, and `*_meta.json`.

Multiple docked devices: each enumerates as its own COM port (with a unique
USB serial number), so run one `download --port COMx` per device — in parallel
terminals if you like.

Note: sending *any* command to a device stops its in-progress recording and
finalizes the session. Only talk to docked devices, never one on a bird.

`weecorder_parse.py` also accepts a full raw disk image (e.g. `dd` of a card)
and extracts every session listed in its superblock.

IMU sample loss: the parser checks the per-sample IMU timestamps for jumps
(the LSM6DSO FIFO overwrites its oldest words when full) and reports lost
samples, the gaps with their session times, and how many drains the firmware
flagged as FIFO-overrun or left behind, in `imu_streams` of the meta JSON;
warnings go to stderr. The firmware also counts overruns live (`imu_ovr=` in
STATUS).

Damaged sessions: the parser follows the chunk chain by shape when a header's
magic word is missing, and scans ahead a couple of chunks when a header is not
where the previous one said it would be; both are counted under `chunks` in
the meta JSON (`damaged_headers`, `resyncs`, `warnings`). Seen on 2026-11-16:
the card began storing every block one sector late with its first word zeroed
(firmware now reads headers back and re-inits the card, `card_fix=` /
`card_bad=` in STATUS). If the session header sector itself is gone, borrow one
from another session of the same device and supply the START time:

```
python weecorder_parse.py s001.wee --header-from s000.wee --start-epoch 1794869160
```

The borrowed per-session fields (battery, flags, finalize counters) are set
to null in the JSON and `header_borrowed_from` names the donor.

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

## weecorder_check.py — pre-flight sensor check

`weecorder_ble.py check <device>` sends the BLE `CHECK` command: the
backpack captures 1.1 s of audio, IR and both IMUs (nothing is written to
the card), streams it back, and this module decodes it, judges it and
draws it: audio waveform and spectrum, IR waveform with the decoded sync
frames marked, accelerometer and gyroscope of both IMUs on the audio
timeline, and a PASS/WARN/FAIL panel. Everything is saved as
`check_<device>_<time>.npz` (arrays), `_audio.wav` (the 1.1 s of audio,
listenable), `.json` (header, verdicts, sync frames) and `.png`. `--no-show` for unattended use, `--all` for every
backpack in range. The verdicts:

| check | FAIL | WARN |
|---|---|---|
| audio | DC within 5 % of a rail (front end unpowered, mic open, bias fault) | clipping; or flat (RMS < 1.5 LSB) |
| IR sync | no modulation (emitter off, sensor shadowed or dead) | modulation but no valid frames; only 1 frame; saturating |
| body IMU | no WHO_AM_I answer, or no FIFO samples | sample count off by > 30 %, or |accel| outside 0.8 to 1.2 g |
| head | | detect line and head IMU disagree |
| battery | | gauge < 20 % or < 3.5 V |

The expected transfer time is 2 to 10 s depending on the central; Windows
usually settles at the slow end. `python test_check.py` exercises the
receiver, decoder and verdicts on a synthetic stream.

## weecorder_emitter.py — IR sync emitter control

The emitter (`firmware/sync_emitter/sync_emitter.ino` on an Arduino Uno)
starts by itself at power-up and answers one-line commands at 115200 baud:
`ID`, `STATUS` (`running=1 frame=1234 up_s=56`), `START` (counter to 0 and
run; `RESET` is the same thing), `STOP` (output low, counter frozen).

```powershell
python weecorder_emitter.py detect        # find the Arduino, print its state
python weecorder_emitter.py status
python weecorder_emitter.py start         # frame counter restarts at 0
python weecorder_emitter.py stop
python weecorder_emitter.py raw STATUS    # any command, raw reply
```

The port is opened with DTR low so the Arduino is not reset: a plain open
(Arduino IDE serial monitor, `serial.Serial("COM5")`) resets it and the
counter restarts at 0 in the middle of any recording in progress. Verified
on the lab's Uno 2026-11-18: counter 24385 → 24410 across a DTR-low open,
→ 12 after a plain one. Don't open the port with other tools during a
session.

Upload the sketch with arduino-cli (board `arduino:avr:uno`), e.g.

```powershell
arduino-cli compile -b arduino:avr:uno ..\firmware\sync_emitter
arduino-cli upload -b arduino:avr:uno -p COM5 ..\firmware\sync_emitter
```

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

## weecorder_poll.py — STATUS log for long unattended runs

```powershell
python weecorder_poll.py WEEC-f818e387 --minutes 30 --out C:\Users\GoldbergLab\WeecorderData\f818e387\poll_s009.csv
```

Polls STATUS over BLE every N minutes and appends every `key=value` field
as a CSV column (time first; a failed poll gets its error in the `error`
column). Stops after `--give-up` consecutive failures (default 4), which is
how a run to battery cut-off ends. Sends nothing but STATUS, so it is safe
on a recording board. Built for the first undocked endurance run
(2026-11-24): discharge curve from `batt_mv`/`soc`, card counters
(`card_fix`, `card_prev`, `card_dead`) and the time the board went quiet.

## rtt_card_events.py, rtt_pair_slow.py — card diagnostics from an RTT log

Both read a backpack RTT log captured through the dock's slot-1 J-Link
(`JLinkRTTLogger.exe`, see `../firmware/README.md`) and need no device.

```powershell
python rtt_card_events.py ..\notes\rtt_a002_v166_2026-11-18.txt   # one row per header mismatch: timing, sector, alignment
python rtt_pair_slow.py   ..\notes\rtt_a002_v172_2026-11-23.txt   # pair each mismatch with the slow write before it (fw v0.1-172+)
```

`rtt_card_events.py` tabulates every "chunk header ... read back wrong"
event with its interval, sector offset and sector modulo powers of two.
`rtt_pair_slow.py` adds the v0.1-172 probe results and the "slow chunk
write" lines and reports how many displaced chunks directly follow a slow
write; on 2026-11-23 that was 25 of 30 (`../notes/stress_test_2026-11-18.md`).
