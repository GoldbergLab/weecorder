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
