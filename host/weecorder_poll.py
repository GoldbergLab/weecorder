"""Poll a backpack's STATUS over BLE at a fixed interval and append it to a CSV.

Usage:
  python weecorder_poll.py WEEC-f818e387 --minutes 30 --out ~/WeecorderData/f818e387/poll_s009.csv
  python weecorder_poll.py WEEC-f818e387 --minutes 30 --out poll.csv --give-up 4

Each poll writes one row: wall-clock time, then every key=value field of
the STATUS reply as its own column (the header is taken from the first
successful reply; later replies with new keys get extra columns appended).
A failed poll writes a row with the error text in the `error` column and
nothing else. The script exits after --give-up consecutive failures
(default 4), which is how an undocked board running to battery cut-off
ends the log. It never sends anything but STATUS.

Why: the first undocked endurance run (2026-11-24) needed the discharge
curve (batt_mv, soc) and the card counters (card_fix, card_prev, card_dead)
over 10+ hours with nobody watching, and the end of the file tells when
and at what voltage the board stopped answering.
"""
import argparse
import asyncio
import csv
import datetime as dt
import pathlib
import sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from weecorder_gui import transport  # noqa: E402


class _Quiet:
    def report(self, *a, **k):
        pass


def parse_status(reply):
    fields = {}
    for tok in reply.split():
        if "=" in tok:
            k, v = tok.split("=", 1)
            fields[k] = v
    return fields


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("name", help="BLE name (WEEC-xxxxxxxx) or address")
    ap.add_argument("--minutes", type=float, default=30, help="poll interval (default 30)")
    ap.add_argument("--out", type=pathlib.Path, required=True, help="CSV to append to")
    ap.add_argument("--give-up", type=int, default=4, help="stop after this many consecutive failures")
    ap.add_argument("--timeout", type=float, default=25, help="per-poll BLE timeout, s")
    ap.add_argument("--once", action="store_true", help="one poll, then exit (a test of the setup)")
    args = ap.parse_args()

    addr = args.name
    if addr.upper().startswith("WEEC-"):
        found = asyncio.run(transport.ble_scan(_Quiet(), timeout_s=10))
        match = [d for d in found if d["name"].lower() == addr.lower()]
        if not match:
            sys.exit(f"{addr} not found in a BLE scan")
        addr = match[0]["address"]

    args.out.parent.mkdir(parents=True, exist_ok=True)
    header = None
    failures = 0
    if args.out.exists() and args.out.stat().st_size:
        with open(args.out, newline="") as f:
            header = next(csv.reader(f), None)

    while True:
        now = dt.datetime.now().isoformat(timespec="seconds")
        try:
            reply = asyncio.run(transport.ble_command(_Quiet(), addr, "STATUS", timeout_s=args.timeout))
            row = {"time": now, **parse_status(reply)}
            failures = 0
        except Exception as e:  # noqa: BLE001  (any BLE failure is a data point)
            row = {"time": now, "error": str(e)}
            failures += 1
        if header is None or any(k not in header for k in row):
            header = ["time", "error"] + [k for k in (header or []) if k not in ("time", "error")]
            header += [k for k in row if k not in header]
            rewrite = args.out.exists() and args.out.stat().st_size > 0
            rows = []
            if rewrite:
                with open(args.out, newline="") as f:
                    rows = list(csv.DictReader(f))
            with open(args.out, "w", newline="") as f:
                w = csv.DictWriter(f, fieldnames=header)
                w.writeheader()
                for r in rows:
                    w.writerow(r)
        with open(args.out, "a", newline="") as f:
            csv.DictWriter(f, fieldnames=header).writerow(row)
        print(now, row.get("error") or " ".join(f"{k}={row[k]}" for k in
              ("state", "up_s", "batt_mv", "soc", "written_mib", "overruns", "card_fix", "card_prev", "card_dead")
              if k in row), flush=True)
        if failures >= args.give_up:
            print(f"{failures} consecutive failures; stopping", flush=True)
            return
        if args.once:
            return
        try:
            asyncio.run(asyncio.sleep(args.minutes * 60))
        except KeyboardInterrupt:
            return


if __name__ == "__main__":
    main()
