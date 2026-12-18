"""Shared helpers for the ACE-Step training pipeline: decoding, naming, activity, manifests."""
import re, shutil, subprocess
from pathlib import Path

import numpy as np
import soundfile as sf

CATEGORIES = ("song", "memo", "guitar", "vocal", "bass")
AUDIO = {".wav", ".aif", ".aiff", ".mp3", ".m4a", ".flac", ".caf", ".ogg", ".opus"}


def clean_name(s, limit=80):
    """File-name-safe text: letters, digits, space . _ - only (macOS, Linux and the Claude app agree)."""
    s = re.sub(r"[^A-Za-z0-9 ._-]+", " ", s)
    return re.sub(r"\s+", " ", s).strip(" .")[:limit]


def category_of(name):
    head = Path(name).name.split(" - ", 1)[0]
    return head if head in CATEGORIES else None


def decode_to_wav(src, dst, rate=48000):
    """Decode any supported audio file to 16-bit PCM WAV at `rate`, keeping its channel count.
    macOS: afconvert (CoreAudio). Fallback everywhere, and for codecs afconvert can't read
    (Opus inside .m4a, from some phone recorders): PyAV, which bundles FFmpeg's decoders."""
    src, dst = Path(src), Path(dst)
    if shutil.which("afconvert"):
        r = subprocess.run(["afconvert", "-f", "WAVE", "-d", f"LEI16@{rate}", str(src), str(dst)],
                           capture_output=True)
        if r.returncode == 0:
            return dst
    import av
    with av.open(str(src)) as c:
        stream = c.streams.audio[0]
        layout = "stereo" if stream.codec_context.channels > 1 else "mono"
        rs = av.AudioResampler(format="fltp", layout=layout, rate=rate)
        chunks = [f.to_ndarray() for fr in c.decode(stream) for f in rs.resample(fr)]
        chunks += [f.to_ndarray() for f in rs.resample(None)]
    if not chunks:
        raise ValueError(f"No audio decoded from {src}")
    sf.write(str(dst), np.concatenate(chunks, axis=1).T, rate, subtype="PCM_16")
    return dst


def activity(path, floor_db=-45.0, window_s=0.05):
    """Share of 50 ms windows louder than `floor_db` dBFS (mono sum). 0 = silent file."""
    a, sr = sf.read(str(path), dtype="float32", always_2d=True)
    m = a.mean(axis=1)
    w = max(1, int(sr * window_s))
    n = len(m) // w
    if n == 0:
        return 0.0
    rms = np.sqrt((m[: n * w].reshape(n, w) ** 2).mean(axis=1) + 1e-12)
    return float((20 * np.log10(rms) > floor_db).mean())


def read_tsv(path):
    path = Path(path)
    if not path.exists():
        return []
    with path.open(encoding="utf-8") as f:
        return [line.rstrip("\n").split("\t") for line in f if line.strip()]


def move_with_sidecars(wav, dest_dir):
    """Move a dataset WAV and its .lyrics.txt / .json sidecars into dest_dir (never deletes)."""
    wav, dest_dir = Path(wav), Path(dest_dir)
    dest_dir.mkdir(parents=True, exist_ok=True)
    moved = []
    for side in (wav, wav.with_name(wav.stem + ".lyrics.txt"), wav.with_suffix(".json")):
        if side.exists():
            target = dest_dir / side.name
            if target.exists():
                target = dest_dir / f"{side.stem} (dup){side.suffix}"
            shutil.move(str(side), target)
            moved.append(target)
    return moved
