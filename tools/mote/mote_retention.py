#!/usr/bin/env python3
"""Mote raw-capture retention (raw kept 30 days by default).

For every sealed night (<root>/<device>/<night>/NIGHT_COMPLETE):

- age > --delete-days (30) and transcribed: delete the RAW files and their
  .sha256 sidecars. NIGHT_COMPLETE and RECORDS.CSV stay as a small tombstone.
- age > --delete-days but NOT transcribed: HOLD. Raw audio is the only copy
  until a downstream consumer confirms it, so deletion waits for its ack (fail-safe:
  holding keeps data longer, deleting would lose it for good).
- age > --warn-days (25) and not transcribed: WARN.

"Transcribed" means <acks>/<device>/<night>.TRANSCRIBED exists and lists every
sha256 in the night's manifest (one hex digest per line; other text ignored).

Unsealed nights (an interrupted session) are reported once they are older
than --warn-days and never deleted here.

Writes <root>/_status/retention.json (readable through the read-only pull) and
exits 1 when anything warns or holds, so the systemd unit shows failed.
`--dry-run` deletes nothing.
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
import os
import re
import sys
from pathlib import Path

NIGHT_RE = re.compile(r"^(\d{4}-\d{2}-\d{2})(?:-\d{1,3})?$")
HEX64 = re.compile(r"\b[0-9a-f]{64}\b")
MANIFEST = "NIGHT_COMPLETE"


def manifest_digests(path: Path) -> dict[str, str]:
    out = {}
    for line in path.read_text().splitlines()[1:]:
        cells = line.strip().split(",")
        if len(cells) == 3:
            out[cells[0]] = cells[2]
    return out


def acked(ack: Path, digests: dict[str, str]) -> bool:
    try:
        have = set(HEX64.findall(ack.read_text()))
    except OSError:   # missing or unreadable: not acked, so never deleted
        return False
    return bool(digests) and set(digests.values()) <= have


def sweep(root: Path, acks: Path, today: dt.date, warn_days: int = 25,
          delete_days: int = 30, dry_run: bool = False) -> dict:
    report = {"today": today.isoformat(), "deleted": [], "held": [], "warn": [],
              "unsealed": [], "unreadable_acks": [], "kept": 0}
    # An ack dir this account cannot list would read as "never transcribed"
    # and hold every night silently; name it instead (rsync -a from the ack
    # writer can copy a 0700 mode onto it).
    if acks.exists():
        if not os.access(acks, os.R_OK | os.X_OK):
            report["unreadable_acks"].append(str(acks))
        else:
            report["unreadable_acks"] += [str(d) for d in sorted(acks.iterdir())
                                          if d.is_dir() and not os.access(d, os.R_OK | os.X_OK)]
    for dev in sorted(p for p in root.iterdir() if p.is_dir() and not p.name.startswith("_")):
        for night in sorted(p for p in dev.iterdir() if p.is_dir()):
            m = NIGHT_RE.match(night.name)
            if not m:
                continue
            age = (today - dt.date.fromisoformat(m.group(1))).days
            key = f"{dev.name}/{night.name}"
            manifest = night / MANIFEST
            if not manifest.exists():
                if age > warn_days:
                    report["unsealed"].append(key)
                continue
            digests = manifest_digests(manifest)
            raws = [night / name for name in digests if (night / name).exists()]
            if not raws:
                continue   # already pruned
            done = acked(acks / dev.name / f"{night.name}.TRANSCRIBED", digests)
            if age > delete_days and done:
                if not dry_run:
                    for raw in raws:
                        raw.unlink()
                        side = raw.with_name(raw.name + ".sha256")
                        if side.exists():
                            side.unlink()
                report["deleted"].append(key)
            elif age > delete_days:
                report["held"].append(key)
            elif age > warn_days and not done:
                report["warn"].append(key)
            else:
                report["kept"] += 1
    return report


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    ap.add_argument("--root", type=Path, required=True)
    ap.add_argument("--acks", type=Path, required=True)
    ap.add_argument("--warn-days", type=int, default=25)
    ap.add_argument("--delete-days", type=int, default=30)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args(argv)
    report = sweep(args.root, args.acks, dt.datetime.now(dt.timezone.utc).date(),
                   args.warn_days, args.delete_days, args.dry_run)
    report["dry_run"] = args.dry_run
    text = json.dumps(report, indent=1)
    print(text)
    if not args.dry_run:
        status = args.root / "_status"
        status.mkdir(exist_ok=True)
        tmp = status / "retention.json.tmp"
        tmp.write_text(text + "\n")
        os.replace(tmp, status / "retention.json")
    return 1 if (report["held"] or report["warn"] or report["unsealed"]
                 or report["unreadable_acks"]) else 0


if __name__ == "__main__":
    sys.exit(main())
