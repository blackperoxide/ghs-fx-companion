#!/usr/bin/env python3
"""Step 5: balance the mix of clip types so the add-on doesn't learn mostly solo stems.

    python3 rebalance.py --data ~/ace-data --cap guitar=60 --cap vocal=40

For raw stem categories (guitar, vocal by default) it keeps one clip per source take (the most
active part), then the best N per category, preferring amped/re-amped guitar takes. Songs and
memos are never touched. Extras move with their sidecars to <data>/_extra-stems, nothing is
deleted, so they can be moved back for a second training round."""
import argparse, re, sys
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audio_io import category_of, move_with_sidecars, read_tsv

AMPED = re.compile(r"re ?amp|bugera|thr|amp ", re.I)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, type=lambda s: Path(s).expanduser())
    ap.add_argument("--cap", action="append", default=[], help="category=N, e.g. guitar=60")
    a = ap.parse_args(argv)
    caps = {k: int(v) for k, v in (c.split("=", 1) for c in a.cap)} or {"guitar": 60, "vocal": 40}
    ds, extra = a.data / "dataset", a.data / "_extra-stems"
    act = {r[0]: float(r[1]) for r in read_tsv(a.data / "clean-checked.tsv")}
    src = {r[0]: r[2] for r in read_tsv(a.data / "sources.tsv")}
    by_source = defaultdict(list)
    for p in ds.glob("*.wav"):
        cat = category_of(p.name)
        if cat in caps:
            by_source[(cat, src.get(p.name, p.name))].append((act.get(p.name, 0.0), p.name))
    keep, moved = defaultdict(list), 0
    for (cat, _), items in by_source.items():
        items.sort(reverse=True)
        for _, name in items[1:]:
            move_with_sidecars(ds / name, extra)
            moved += 1
        keep[cat].append(items[0])
    for cat, limit in caps.items():
        ranked = sorted(keep[cat], key=lambda t: (bool(AMPED.search(t[1])), t[0]), reverse=True)
        for _, name in ranked[limit:]:
            move_with_sidecars(ds / name, extra)
            moved += 1
    counts = Counter(category_of(p.name) for p in ds.glob("*.wav"))
    print(f"moved {moved} to _extra-stems; now {dict(sorted(counts.items()))}")
    return counts


if __name__ == "__main__":
    main()
