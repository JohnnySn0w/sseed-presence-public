"""Summarize a Mote power sweep from a `>gauge.sd` console capture (T-5856).

    python3 tools/esp32/mote_gauge_sweep.py <capture.log|sweep.csv> [boot_id]

Accepts raw console output (lines prefixed `@gsd `, interleaved log noise is
skipped) or a cleaned CSV. Columns: id,t,cur_mA,avg,mV,soc,rem,full,usb,asleep,
wifi,cfg. Prints one row per (boot id, cfg) over the on-battery samples
(usb == 0): cfg is the sweep step, 254 done, 253 aborted, 255 normal running.
`mean_tail` drops each step's first quarter (settling); the `wifi` count flags
steps where Wi-Fi was still associated, which inflates them a few mA.
"""
import collections
import sys


def rows(path):
    for line in open(path, errors="replace"):
        line = line.strip().replace("\r", "")
        if line.startswith("@gsd "):
            line = line[5:]
        fields = line.split(",")
        if len(fields) != 12:
            continue
        try:
            yield [fields[0]] + [int(x) for x in fields[1:]]
        except ValueError:
            continue


def main(argv):
    if len(argv) < 2:
        sys.exit(__doc__)
    boot = argv[2] if len(argv) > 2 else None
    steps = collections.OrderedDict()
    for r in rows(argv[1]):
        if (boot and r[0] != boot) or r[8] != 0:
            continue
        steps.setdefault((r[0], r[11]), []).append(r)
    for (bid, cfg), rs in steps.items():
        cur = [abs(r[2]) for r in rs]
        tail = cur[len(cur) // 4:] or cur
        print(f"{bid} cfg={cfg:3d} n={len(rs):3d} mean_all={sum(cur) / len(cur):6.1f} "
              f"mean_tail={sum(tail) / len(tail):6.1f} asleep={sum(r[9] for r in rs)}/{len(rs)} "
              f"wifi={sum(r[10] for r in rs)}/{len(rs)} mV {rs[0][4]}->{rs[-1][4]}")


if __name__ == "__main__":
    main(sys.argv)
