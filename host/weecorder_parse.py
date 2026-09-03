#!/usr/bin/env python3
"""Parse Weecorder recordings into WAV + metadata JSON.

Successor to legacy/readWeecorderData.m. Accepts either:
  - a .wee session file from weecorder_offload.py (session header + data), or
  - a full raw disk image (superblock at sector 0), e.g. dd'd from a card —
    every session it lists is extracted.

For each session this writes:
  <stem>_audio.wav   channel 0 (bone-conduction mic), 16-bit mono
  <stem>_ir.wav      channel 1 (IR sync), 16-bit mono
  <stem>_meta.json   exact rational sample rate, device id, overruns, etc.

The WAV header sample rate is rounded to an integer (22039 Hz); use the exact
rational rate from the JSON (sample_rate_num / sample_rate_den) for cross-
device alignment against the IR sync sequence.

Usage:
    python weecorder_parse.py FILE [FILE ...] [--out DIR]

Requires numpy.
"""

import argparse
import json
import pathlib
import struct
import sys
import wave

import numpy as np

SECTOR = 512
SB_MAGIC = 0x43454557      # "WEEC"
SESSION_MAGIC = 0x53455357  # "WSES"

# storage.h struct session_header (little-endian)
SESSION_HDR = struct.Struct("<IHHIIHHIIIHH")


def parse_session_header(raw):
    (magic, version, num_channels, rate_num, rate_den,
     bits, _pad, overruns, device_id,
     start_epoch, start_battery_mv, _pad2) = SESSION_HDR.unpack_from(raw)
    if magic != SESSION_MAGIC:
        raise ValueError("not a session header (bad magic)")
    if bits != 16:
        raise ValueError(f"unsupported sample width: {bits}")
    return {
        "layout_version": version,
        "num_channels": num_channels,
        "sample_rate_num": rate_num,
        "sample_rate_den": rate_den,
        "sample_rate_hz": rate_num / rate_den,
        "bits_per_sample": bits,
        "overruns": overruns,
        "device_id": f"{device_id:08x}",
        "start_epoch": start_epoch,     # host wall-clock at START, 0 if unknown
        "start_battery_mv": start_battery_mv,
    }


def iter_sessions(path):
    """Yield (name, header_dict, data_bytes) for each session in the file."""
    blob = path.read_bytes()
    magic = int.from_bytes(blob[:4], "little")

    if magic == SESSION_MAGIC:  # single downloaded session
        yield path.stem, parse_session_header(blob), blob[SECTOR:]
    elif magic == SB_MAGIC:  # full disk image
        _magic, _ver, _pad, count = struct.unpack_from("<IHHI", blob)
        entries = struct.unpack_from(f"<{2 * count}I", blob, 12)
        for i in range(count):
            start, length = entries[2 * i], entries[2 * i + 1]
            hdr_off = start * SECTOR
            hdr = parse_session_header(blob[hdr_off:hdr_off + SECTOR])
            data = blob[hdr_off + SECTOR:hdr_off + SECTOR * (1 + length)]
            yield f"{path.stem}_s{i:03d}", hdr, data
    else:
        raise ValueError(f"{path}: unrecognized file (magic {magic:#010x})")


def write_wav(path, samples, rate_hz):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(round(rate_hz))
        w.writeframes(samples.astype("<i2").tobytes())


def extract(path, out_dir):
    for name, hdr, data in iter_sessions(path):
        samples = np.frombuffer(data, dtype="<i2")
        n_ch = hdr["num_channels"]
        samples = samples[:len(samples) - len(samples) % n_ch]
        frames = samples.reshape(-1, n_ch)
        audio, ir = frames[:, 0], frames[:, 1]

        hdr["num_frames"] = len(frames)
        hdr["duration_s"] = len(frames) / hdr["sample_rate_hz"]
        hdr["source_file"] = path.name

        write_wav(out_dir / f"{name}_audio.wav", audio, hdr["sample_rate_hz"])
        write_wav(out_dir / f"{name}_ir.wav", ir, hdr["sample_rate_hz"])
        (out_dir / f"{name}_meta.json").write_text(json.dumps(hdr, indent=2))
        print(f"{name}: {hdr['duration_s']:.1f} s, device {hdr['device_id']}, "
              f"{hdr['overruns']} overruns")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("files", nargs="+", type=pathlib.Path)
    ap.add_argument("--out", type=pathlib.Path, default=pathlib.Path("."),
                    help="output directory")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for f in args.files:
        try:
            extract(f, args.out)
        except ValueError as e:
            sys.exit(str(e))


if __name__ == "__main__":
    main()
