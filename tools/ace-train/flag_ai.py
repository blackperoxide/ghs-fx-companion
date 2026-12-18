#!/usr/bin/env python3
"""Step 3: keep AI-generated renders out of the training set.

    python3 flag_ai.py --data ~/ace-data            # report only
    python3 flag_ai.py --data ~/ace-data --move     # move their clips to _held-ai

Suno's terms forbid using its outputs to train other AI models, on every plan, and a set full of
generated audio teaches the generator's sound instead of yours. Suno, Udio and similar services
tag their exports; this looks for those tags at the start and end of each source file (where
WAV/MP3/M4A metadata lives) and moves every dataset clip cut from a flagged source, with its
sidecars, to <data>/_held-ai. Nothing is deleted. A re-recording you made yourself carries no
such tag. Untagged AI audio is not detected, so still list only your own work in songs.txt."""
import argparse, re, sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audio_io import move_with_sidecars, read_tsv

MARKERS = re.compile(rb"suno|udio\.com|\budio\b|riffusion|mubert|soundraw|aiva\.ai|boomy|stable ?audio", re.I)
SPAN = 300_000


def metadata_bytes(path):
    """WAV/AIFF: every chunk except the audio itself (so sample values can't spell a marker by
    chance). Other formats: the first and last 300 kB, where ID3 tags and MP4 atoms sit."""
    with open(path, "rb") as f:
        head = f.read(12)
        if head[:4] in (b"RIFF", b"FORM") and head[8:12] in (b"WAVE", b"AIFF", b"AIFC"):
            little = head[:4] == b"RIFF"
            parts, size = [], f.seek(0, 2)
            f.seek(12)
            while f.tell() + 8 <= size:
                tag, n = f.read(4), f.read(4)
                n = int.from_bytes(n, "little" if little else "big")
                if tag in (b"data", b"SSND"):
                    f.seek(n + (n % 2), 1)
                    continue
                parts.append(f.read(min(n, 4_000_000)))
                f.seek(f.tell() + max(0, n - 4_000_000) + (n % 2))
            return b"".join(parts)
        f.seek(0)
        first = f.read(SPAN)
        f.seek(max(0, f.seek(0, 2) - SPAN))
        return first + f.read(SPAN)


def ai_markers(path):
    """Marker strings in a file's metadata ([] when none, or unreadable)."""
    try:
        meta = metadata_bytes(path)
    except OSError:
        return []
    return sorted({m.group(0).decode("latin1").lower() for m in MARKERS.finditer(meta)})


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, type=lambda s: Path(s).expanduser())
    ap.add_argument("--move", action="store_true")
    a = ap.parse_args(argv)
    flagged = {}
    for row in read_tsv(a.data / "sources.tsv"):
        if len(row) < 6 or row[5] in flagged:
            continue
        hits = ai_markers(row[5])
        if hits:
            flagged[row[5]] = hits
    report = a.data / "ai-flagged.tsv"
    report.write_text("".join(f"{p}\t{','.join(h)}\n" for p, h in flagged.items()), encoding="utf-8")
    moved = 0
    if a.move:
        for row in read_tsv(a.data / "sources.tsv"):
            if len(row) > 5 and row[5] in flagged and (a.data / "dataset" / row[0]).exists():
                move_with_sidecars(a.data / "dataset" / row[0], a.data / "_held-ai")
                moved += 1
    for p, h in flagged.items():
        print(f"AI tags {','.join(h):20s} {Path(p).name}")
    print(f"{len(flagged)} source files flagged" + (f", {moved} clips moved to _held-ai" if a.move else " (report only)"))
    return flagged


if __name__ == "__main__":
    main()
