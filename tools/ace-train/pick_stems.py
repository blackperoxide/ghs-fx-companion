#!/usr/bin/env python3
"""Step 1b: pick raw stems from a drive of Logic/LUNA projects (e.g. the Extreme SSD).

    python3 pick_stems.py --root "/Volumes/Extreme SSD" --out manifest-stems.tsv

Per project it keeps the LONGEST raw vocal take (Main Vx / Vox / Lead...) and the longest amped
guitar take (re-amped / amp captures preferred over plain "Guitar N"), plus a bass-amp take.
DI tracks, templates, vocal-preset demos, bounces and prints are skipped, as are takes under
3 MB. Writes manifest-stems.tsv: category, size, absolute path."""
import argparse, os, re
from collections import defaultdict
from pathlib import Path

BAD = re.compile(r"preset|big drip|recording track|untitled|^audio|test|tails|instrumental|"
                 r"beat|sample|loop|bounce|print|mixdown|master|^di\b|^di ?#", re.I)
VOX = re.compile(r"^(main ?vx|vocal|vox|lead|mn v|dbl|double|harm)", re.I)
AMP = re.compile(r"^(re ?amp|bugera|thr|amp|guitar \d|guitar$|bass amp)", re.I)
AMPED = re.compile(r"^(re ?amp|bugera|thr|amp)", re.I)
EXT = re.compile(r"\.(wav|aiff?|caf)$", re.I)
MIN = 3 * 1024 * 1024


def project_audio(root):
    """Yield every audio file in an 'Audio Files' folder of a .logicx/.luna project or beside one."""
    for dirpath, dirs, files in os.walk(root):
        dirs[:] = [d for d in dirs if not d.startswith(".")]
        if os.path.basename(dirpath) != "Audio Files":
            continue
        for f in files:
            if EXT.search(f) and not f.startswith("._"):
                yield os.path.join(dirpath, f)


def project_of(path):
    p = path.split("/Media/Audio Files/")[0] if "/Media/Audio Files/" in path else path.split("/Audio Files/")[0]
    return re.sub(r"/[^/]+\.(logicx|luna)$", "", p)


def pick(paths):
    best = defaultdict(dict)
    for path in paths:
        name = os.path.basename(path)
        stem = EXT.sub("", name)
        stem_base = re.sub(r" ?#\d+$", "", stem)
        if BAD.search(stem_base):
            continue
        lane = "vocal" if VOX.search(stem) else "guitar" if AMP.search(stem) else None
        if lane == "guitar" and stem.lower().startswith("bass"):
            lane = "bass"
        if not lane:
            continue
        size = os.path.getsize(path)
        if size < MIN:
            continue
        rank = 1 if AMPED.search(stem) else 0
        proj = project_of(path)
        cur = best[proj].get(lane)
        if cur is None or (rank, size) > (cur[0], cur[1]):
            best[proj][lane] = (rank, size, path)
    return best


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", required=True, type=lambda s: os.path.expanduser(s))
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args(argv)
    best = pick(project_audio(a.root))
    counts, total = defaultdict(int), 0
    with a.out.open("w", encoding="utf-8") as f:
        for proj, lanes in sorted(best.items()):
            for lane, (rank, size, path) in sorted(lanes.items()):
                f.write(f"{lane}\t{size}\t{path}\n")
                counts[lane] += 1
                total += size
    print(dict(counts), f"{total / 1048576:.0f} MB from {len(best)} projects")
    return best


if __name__ == "__main__":
    main()
