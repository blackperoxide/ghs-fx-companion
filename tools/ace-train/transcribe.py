#!/usr/bin/env python3
"""Step 6: write <clip>.lyrics.txt for every dataset clip with local Whisper (MLX, Apple GPU).

    python3 transcribe.py --data ~/ace-data [--redo]

Needs mlx-whisper (pip install mlx-whisper soundfile) on Apple Silicon; the model
(whisper-large-v3-turbo, ~1.6 GB) downloads once into HF_HOME. Nothing leaves the Mac.

Whisper invents words over instrumentals ("Thank you.", ". . .", "piano plays softly"), so
weak or no-speech segments and those stock phrases are dropped, runaway repeats collapsed, and
guitar/bass takes need far more confident speech before they get lyrics. Otherwise the clip gets
[Instrumental]. Raw segments are cached in <data>/_transcripts, so --redo only re-filters.
Review the lyrics of finished songs by hand: they are the ones the add-on learns most from."""
import argparse, json, re, subprocess, sys, tempfile
from pathlib import Path

MODEL = "mlx-community/whisper-large-v3-turbo"
STOCK = re.compile(r"^(thank you|thanks|thanks for watching|bye|you|okay|oh|uh|um|hmm|mm)[.!?]*$|subscribe|"
                   r"amara\.org|transcri|plays softly|music|applause|instrumental|♪|^\W*$", re.I)


def lyrics_from_segments(segs, strict):
    """Filtered lyric text from Whisper segments, and its count of distinct words.
    strict (raw guitar/bass takes): tighter confidence limits and 25 distinct words minimum."""
    lines = []
    for s in segs:
        t = s["text"].strip()
        if (STOCK.search(t) or s["no_speech_prob"] > (0.3 if strict else 0.6)
                or s["avg_logprob"] < (-0.6 if strict else -1.0) or s.get("compression_ratio", 1) > 2.4):
            continue
        if len(lines) >= 2 and lines[-1] == t and lines[-2] == t:
            continue
        lines.append(t)
    uniq = len({w.lower().strip(".,!?'\"") for l in lines for w in l.split()})
    if uniq < (25 if strict else 8):
        return "[Instrumental]", uniq
    return "\n".join(lines), uniq


def whisper_segments(wav, cache):
    if cache.exists():
        return json.loads(cache.read_text())
    import mlx_whisper
    import soundfile as sf
    with tempfile.NamedTemporaryFile(suffix=".wav") as t:
        subprocess.run(["afconvert", "-f", "WAVE", "-d", "LEI16@16000", "-c", "1", str(wav), t.name],
                       check=True, capture_output=True)
        audio, _ = sf.read(t.name, dtype="float32")
    r = mlx_whisper.transcribe(audio, path_or_hf_repo=MODEL, language="en", temperature=0.0,
                               condition_on_previous_text=False, no_speech_threshold=0.6,
                               compression_ratio_threshold=2.4, logprob_threshold=-1.0)
    segs = [{k: s[k] for k in ("start", "end", "text", "no_speech_prob", "avg_logprob", "compression_ratio")}
            for s in r["segments"]]
    cache.write_text(json.dumps(segs, indent=1))
    return segs


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, type=lambda s: Path(s).expanduser())
    ap.add_argument("--redo", action="store_true", help="rewrite existing .lyrics.txt (uses the cache)")
    a = ap.parse_args(argv)
    ds, raw = a.data / "dataset", a.data / "_transcripts"
    raw.mkdir(exist_ok=True)
    files = sorted(p for p in ds.glob("*.wav") if a.redo or not (ds / (p.stem + ".lyrics.txt")).exists())
    print(f"{len(files)} to transcribe", flush=True)
    for n, wav in enumerate(files, 1):
        if not wav.exists():
            continue  # moved by a cleanup step meanwhile
        strict = wav.name.startswith(("guitar - ", "bass - "))
        text, uniq = lyrics_from_segments(whisper_segments(wav, raw / (wav.stem + ".json")), strict)
        (ds / (wav.stem + ".lyrics.txt")).write_text(text + "\n")
        print(f"[{n}/{len(files)}] {uniq:4d} words  {'INSTR ' if text.startswith('[Instr') else 'lyrics'}  {wav.name}", flush=True)
    print("DONE", flush=True)


if __name__ == "__main__":
    main()
