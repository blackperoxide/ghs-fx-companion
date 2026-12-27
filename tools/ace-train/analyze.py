#!/usr/bin/env python3
"""Step 7: measure tempo and key for every clip and write <clip>.json for ACE-Step.

    python3 analyze.py --data ~/ace-data

ACE-Step's own labeller guesses BPM and key badly (its docs say so), so they are measured here
with librosa: beat tracking for tempo (folded into 70-180 BPM), Krumhansl-Schmuckler key profiles
on the chroma for key. A key is only written when the match is clear (correlation > 0.6), and no
tempo is written for a cappella vocal takes. Loudness and brightness go to <data>/_analysis.tsv.
Re-runnable: clips already in _analysis.tsv are skipped."""
import argparse, json, sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audio_io import category_of, read_tsv

NOTES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
MAJOR = np.array([6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88])
MINOR = np.array([6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17])


def key_of(chroma):
    """(key name, correlation) of the best-matching major/minor profile for a 12 x T chroma."""
    c = chroma.mean(axis=1) if chroma.ndim == 2 else chroma
    best = (-2.0, "")
    for i in range(12):
        for prof, mode in ((MAJOR, "major"), (MINOR, "minor")):
            r = float(np.corrcoef(np.roll(prof, i), c)[0, 1])
            if r > best[0]:
                best = (r, f"{NOTES[i]} {mode}")
    return best[1], best[0]


def fold_bpm(bpm):
    while bpm and bpm < 70:
        bpm *= 2
    while bpm > 180:
        bpm /= 2
    return int(round(bpm))


def analyze(path):
    import librosa
    y, sr = librosa.load(str(path), sr=22050, mono=True)
    if len(y) < sr * 2:
        return None
    meta = {"timesignature": "4", "language": "en"}
    if category_of(Path(path).name) != "vocal":
        tempo, _ = librosa.beat.beat_track(y=y, sr=sr)
        bpm = fold_bpm(float(np.atleast_1d(tempo)[0]))
        if bpm:
            meta["bpm"] = bpm
    key, conf = key_of(librosa.feature.chroma_stft(y=y, sr=sr))
    if conf > 0.6:
        meta["keyscale"] = key
    rms_db = float(20 * np.log10(np.sqrt(np.mean(y ** 2)) + 1e-9))
    bright = float(np.mean(librosa.feature.spectral_centroid(y=y, sr=sr)))
    return meta, conf, rms_db, bright


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, type=lambda s: Path(s).expanduser())
    a = ap.parse_args(argv)
    ds, out = a.data / "dataset", a.data / "_analysis.tsv"
    done = {r[0] for r in read_tsv(out)}
    with out.open("a", encoding="utf-8") as log:
        for wav in sorted(ds.glob("*.wav")):
            if wav.name in done or not wav.exists():
                continue
            res = analyze(wav)
            if not res:
                continue
            meta, conf, rms_db, bright = res
            wav.with_suffix(".json").write_text(json.dumps(meta))
            log.write(f"{wav.name}\t{meta.get('bpm', '')}\t{meta.get('keyscale', '')}\t{conf:.2f}\t{rms_db:.1f}\t{bright:.0f}\n")
            log.flush()
            print(wav.name, meta, flush=True)
    print("DONE", flush=True)


if __name__ == "__main__":
    main()
