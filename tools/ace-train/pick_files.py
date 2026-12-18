#!/usr/bin/env python3
"""Step 1a: pick training audio from a music folder (e.g. iCloud Drive) by name only.

    python3 pick_files.py --root "~/Library/Mobile Documents/com~apple~CloudDocs" \
        --songs songs.txt --exclude exclude.txt --out manifest.tsv

songs.txt   one finished song per line, a path relative to --root (your own recordings only)
exclude.txt optional, one regular expression per line for names to skip (other artists' beats,
            messages from other people, sample-pack demos...)

Everything else under --dirs is sorted by name: guitar/riff/loop/amp takes -> "guitar",
phone memos (.m4a) and sketch-style names -> "memo". Exact duplicates (same type and size)
are listed once. Writes manifest.tsv: category, size, absolute path. Reads names and sizes only,
so cloud-only iCloud files are not downloaded here."""
import argparse, re, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audio_io import AUDIO

BUILTIN_EXCLUDE = (r"instrumental|lalal|split_by|voicemail-|meditat|mixing \+ recording template|"
                   r"recording track|demo sample|\bsample pack\b")
GUITAR = re.compile(r"guitar|riff|loop|bugera|re ?amp|loiop", re.I)
SKETCH = re.compile(r" - SH|idea|rough|demo|raw|sketch|take|jam|scratch", re.I)
RAW_TONE = re.compile(r"^(bugera|re ?amp|guitar)", re.I)


def audio_files(folder, recursive):
    it = folder.rglob("*") if recursive else folder.iterdir()
    for p in it:
        s = str(p)
        if (p.is_file() and p.suffix.lower() in AUDIO and ".logicx" not in s
                and ".photoslibrary" not in s and not p.name.startswith("._")):
            yield p


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", required=True, type=lambda s: Path(s).expanduser())
    ap.add_argument("--songs", type=Path, help="finished songs, one relative path per line")
    ap.add_argument("--exclude", type=Path, help="extra name patterns to skip, one regex per line")
    ap.add_argument("--dirs", nargs="*", default=["", "Unknown Album", "music"],
                    help="folders under --root to sort; '' = the top level only")
    ap.add_argument("--recursive-dirs", nargs="*", default=["music"])
    ap.add_argument("--project-dirs", nargs="*", default=["Logic"],
                    help="folders whose 'Audio Files' hold raw amp/guitar takes")
    ap.add_argument("--out", type=Path, required=True)
    a = ap.parse_args(argv)

    patterns = [BUILTIN_EXCLUDE]
    if a.exclude and a.exclude.exists():
        patterns += [l.strip() for l in a.exclude.read_text().splitlines() if l.strip() and not l.startswith("#")]
    exclude = re.compile("|".join(f"(?:{p})" for p in patterns), re.I)

    rows, seen, song_names = [], set(), set()

    def add(cat, p):
        key = (p.suffix.lower(), p.stat().st_size)
        if key in seen:
            return
        seen.add(key)
        rows.append((cat, p))

    if a.songs:
        for line in a.songs.read_text().splitlines():
            if not line.strip() or line.startswith("#"):
                continue
            p = a.root / line.rstrip("\n")
            if not p.exists():
                print("MISSING song:", line, file=sys.stderr)
                continue
            add("song", p)
            song_names.add(p.name)

    other = []
    for d in a.dirs:
        folder = a.root / d
        if not folder.is_dir():
            continue
        for p in sorted(audio_files(folder, d in a.recursive_dirs)):
            if p.name in song_names or exclude.search(p.name):
                continue
            if GUITAR.search(p.name):
                add("guitar", p)
            elif p.suffix.lower() == ".m4a" or SKETCH.search(p.name):
                add("memo", p)
            else:
                other.append(p)

    for d in a.project_dirs:
        folder = a.root / d
        if folder.is_dir():
            for p in sorted(folder.rglob("*")):
                if (p.is_file() and p.suffix.lower() in AUDIO and "/Audio Files/" in str(p)
                        and ".logicx" not in str(p) and RAW_TONE.search(p.name)
                        and not exclude.search(p.name)):
                    add("guitar", p)

    with a.out.open("w", encoding="utf-8") as f:
        for cat, p in rows:
            f.write(f"{cat}\t{p.stat().st_size}\t{p}\n")
    counts = {c: sum(r[0] == c for r in rows) for c in ("song", "memo", "guitar")}
    print("picked", counts)
    if other:
        print("not used, check by hand:")
        for p in other:
            print("  ", p.relative_to(a.root), f"{p.stat().st_size / 1048576:.1f} MB")
    return rows


if __name__ == "__main__":
    main()
