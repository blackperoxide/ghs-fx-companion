#!/usr/bin/env python3
"""Pack the training set for a rented GPU: lossless FLAC (about half the size) + JSON + scripts.

    python3 pack.py --data ~/ace-data/dataset --json ~/ace-data/dataset.json --voice voice-profile.txt --out ~/ace-data/pack

The WAVs stay where they are. Re-running only converts what is missing, and drops pack files whose
WAV has since been removed from the dataset."""
import argparse, json, shutil, sys
from pathlib import Path

import soundfile as sf

SCRIPTS = ("train_pod.sh", "label_pod.py", "apply_captions.py", "caption_text.py")


def pack(ds, data_json, voice, out):
    (out / "dataset").mkdir(parents=True, exist_ok=True)
    want, samples = set(), []
    for s in data_json["samples"]:
        wav = ds / s["filename"]
        flac = out / "dataset" / (wav.stem + ".flac")
        want.add(flac.name)
        info = sf.info(str(wav))
        if not flac.exists() or sf.info(str(flac)).frames != info.frames:
            audio, rate = sf.read(str(wav), dtype="int16", always_2d=True)
            tmp = flac.with_suffix(".part")
            sf.write(str(tmp), audio, rate, format="FLAC", subtype="PCM_16")
            tmp.replace(flac)
        samples.append({**s, "filename": flac.name, "audio_path": f"dataset/{flac.name}"})
    for f in (out / "dataset").iterdir():
        if f.name not in want:
            f.unlink()  # only ever a copy made by this script
    (out / "dataset.json").write_text(json.dumps({**data_json, "samples": samples}, indent=1, ensure_ascii=False), encoding="utf-8")
    if voice and voice.exists():
        shutil.copy(voice, out / "voice-profile.txt")
    for n in SCRIPTS:
        shutil.copy(Path(__file__).resolve().parent / n, out / n)
    return len(samples)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, type=Path)
    ap.add_argument("--json", required=True, type=Path)
    ap.add_argument("--voice", type=Path)
    ap.add_argument("--out", required=True, type=Path)
    a = ap.parse_args()
    n = pack(a.data, json.loads(a.json.read_text(encoding="utf-8")), a.voice, a.out)
    size = sum(f.stat().st_size for f in a.out.rglob("*") if f.is_file())
    print(f"{n} clips packed, {size / 1e9:.2f} GB -> {a.out}")
