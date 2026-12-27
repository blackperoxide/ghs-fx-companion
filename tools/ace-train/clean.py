#!/usr/bin/env python3
"""Step 4: drop silence and duplicates, and stop one long session from dominating.

    python3 clean.py --data ~/ace-data [--cap 4] [--min-active 0.25]

1. Clips where under 25% of the time is louder than -45 dBFS go to <data>/_rejected.
2. Exact duplicates (same audio bytes, e.g. the same Logic take on iCloud and on a drive)
   keep one copy, preferring names without a "(sN)" collision suffix.
3. Long non-song sources split into many parts keep their --cap most active parts.
Everything moves with its sidecars to _rejected; nothing is deleted. Activity is cached in
<data>/clean-checked.tsv so re-runs only measure new clips."""
import argparse, hashlib, sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audio_io import activity, move_with_sidecars, read_tsv


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, type=lambda s: Path(s).expanduser())
    ap.add_argument("--cap", type=int, default=4)
    ap.add_argument("--min-active", type=float, default=0.25)
    a = ap.parse_args(argv)
    ds, rej = a.data / "dataset", a.data / "_rejected"
    cache = a.data / "clean-checked.tsv"
    act = {r[0]: float(r[1]) for r in read_tsv(cache)}
    src = {r[0]: (r[1], r[2]) for r in read_tsv(a.data / "sources.tsv")}
    with cache.open("a", encoding="utf-8") as log:
        for p in sorted(ds.glob("*.wav")):
            if p.name not in act:
                act[p.name] = activity(p)
                log.write(f"{p.name}\t{act[p.name]:.3f}\n")
                log.flush()
    silent = dupes = capped = 0
    for p in sorted(ds.glob("*.wav")):
        if act.get(p.name, 1.0) < a.min_active:
            move_with_sidecars(p, rej)
            silent += 1
    seen = {}
    for p in sorted(ds.glob("*.wav"), key=lambda q: (" (s" in q.name, q.name)):
        h = hashlib.md5(p.read_bytes()).hexdigest()
        if h in seen:
            move_with_sidecars(p, rej)
            dupes += 1
        else:
            seen[h] = p.name
    groups = defaultdict(list)
    for p in ds.glob("*.wav"):
        cat, rel = src.get(p.name, ("?", p.name))
        if cat != "song":
            groups[rel].append((act.get(p.name, 0.0), p.name))
    for items in groups.values():
        for _, name in sorted(items, reverse=True)[a.cap:]:
            move_with_sidecars(ds / name, rej)
            capped += 1
    left = len(list(ds.glob("*.wav")))
    print(f"silent {silent}, duplicates {dupes}, over cap {capped} -> _rejected; {left} clips remain")
    return dict(silent=silent, dupes=dupes, capped=capped, left=left)


if __name__ == "__main__":
    main()
