#!/usr/bin/env python3
"""Step 2: copy, convert and split the picked files into the dataset folder.

    python3 prepare.py --data ~/ace-data --manifest manifest.tsv [--root ICLOUD_ROOT]

For each manifest row: iCloud files are copied to <data>/_src first (reading them downloads them;
the original stays untouched), local files are read in place. Each is decoded to 48 kHz 16-bit
WAV and anything longer than --max seconds (ACE-Step's training limit, 240) is split into equal
parts. Output: <data>/dataset/<category> - <name>[ part N].wav, plus <data>/sources.tsv
(dataset file, category, source, part, seconds, absolute source path). Re-runnable: finished
sources are skipped, so a crash or reboot just means running it again."""
import argparse, math, re, shutil, sys
from pathlib import Path

import soundfile as sf

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audio_io import clean_name, decode_to_wav, read_tsv

ICLOUD = "com~apple~CloudDocs/"


def dataset_name(cat, path, root):
    rel = str(path)
    if root and rel.startswith(str(root)):
        rel = rel[len(str(root)):].lstrip("/")
    elif ICLOUD in rel:
        rel = rel.split(ICLOUD, 1)[1]
    if "/Audio Files/" in rel:
        proj = re.sub(r"/[^/]+\.(logicx|luna)/Media$", "", rel.split("/Audio Files/")[0])
        tag = clean_name(proj.split("/")[-1]) + " " + clean_name(Path(rel).stem)
    else:
        tag = clean_name(Path(rel).stem)
    return f"{cat} - {tag}", rel


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, type=lambda s: Path(s).expanduser())
    ap.add_argument("--manifest", default="manifest.tsv")
    ap.add_argument("--root", type=lambda s: Path(s).expanduser(), help="strip this prefix from names")
    ap.add_argument("--max", type=float, default=240.0, help="longest clip in seconds")
    ap.add_argument("--min", type=float, default=8.0, help="shorter files are skipped")
    a = ap.parse_args(argv)

    src_dir, tmp_dir, out = a.data / "_src", a.data / "_wav", a.data / "dataset"
    for d in (src_dir, tmp_dir, out):
        d.mkdir(parents=True, exist_ok=True)
    rows = read_tsv(a.data / a.manifest)
    prefix = "s" if "stems" in a.manifest else ""
    done = {r[5] if len(r) > 5 else r[2] for r in read_tsv(a.data / "sources.tsv")}
    failed = 0
    with (a.data / "sources.tsv").open("a", encoding="utf-8") as log:
        for i, (cat, size, path) in enumerate(rows, 1):
            p = Path(path)
            name, rel = dataset_name(cat, p, a.root)
            if path in done or rel in done:
                continue
            if (out / f"{name}.wav").exists() or (out / f"{name} part 1.wav").exists():
                name = f"{name} ({prefix}{i})"
            local = p
            if ICLOUD in path:
                local = src_dir / f"{prefix}{i:03d}{p.suffix.lower()}"
                if not local.exists() or local.stat().st_size != int(size):
                    shutil.copyfile(p, local)
            wav = tmp_dir / f"{prefix}{i:03d}.wav"
            try:
                decode_to_wav(local, wav)
            except Exception as e:
                failed += 1
                print(f"FAILED {rel}: {e}", flush=True)
                continue
            info = sf.info(str(wav))
            dur = info.frames / info.samplerate
            if dur < a.min:
                wav.unlink()
                print(f"skip short {dur:.1f}s {rel}", flush=True)
                continue
            parts = max(1, math.ceil(dur / a.max))
            seg = info.frames // parts
            for k in range(parts):
                data, sr = sf.read(str(wav), start=k * seg, stop=(k + 1) * seg if k < parts - 1 else info.frames)
                target = out / (f"{name} part {k + 1}.wav" if parts > 1 else f"{name}.wav")
                sf.write(str(target), data, sr, subtype="PCM_16")
                log.write(f"{target.name}\t{cat}\t{rel}\t{k + 1}/{parts}\t{len(data) / sr:.1f}\t{path}\n")
                log.flush()
            wav.unlink()
            print(f"[{i}/{len(rows)}] {cat} {dur:6.1f}s x{parts}  {rel}", flush=True)
    print(f"DONE ({failed} failed)", flush=True)
    return failed


if __name__ == "__main__":
    sys.exit(1 if main() else 0)
