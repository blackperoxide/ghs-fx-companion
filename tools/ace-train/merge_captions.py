#!/usr/bin/env python3
"""Step 9: build the final training JSON from ACE-Step's auto-captions, your lyrics and tags.

    python3 merge_captions.py --data ~/ace-data --labeled labeled.json \
        --voice voice-profile.txt --out dataset.json [--relative] [--tag mysound]

--labeled   the JSON ACE-Step's auto-labeller saved (/v1/dataset/auto_label save_path, or the
            Gradio "Save dataset"). Optional: without it, captions are built from the tags below.
--voice     one or two sentences describing your voice, added to every clip with singing.

Each caption = what the clip IS (finished mix, phone memo, raw guitar take...) + ACE-Step's
description of how it sounds + your voice description where you sing. The source tag is what
lets you ask for "finished studio mix" later and not get a phone-memo sound. Lyrics and
instrumental flags come from the .lyrics.txt files, tempo/key from the measured .json files.
The labeled JSON is never changed; the result is written to --out (Side-Step's --dataset-json,
or ACE-Step's /v1/dataset/load). --relative writes audio paths relative to --out, for copying
the folder to a rented GPU."""
import argparse, json, os, re, sys, uuid
from datetime import datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from audio_io import category_of
import soundfile as sf

SOURCE_TAGS = {
    "song": "finished studio mix",
    "memo": "lo-fi phone voice memo sketch, roomy and raw",
    "guitar": "raw solo electric guitar recording through an amp, no band",
    "vocal": "isolated raw lead vocal take, a cappella, dry",
    "bass": "raw solo bass guitar through an amp, no band",
}
SINGS = {"song", "memo", "vocal"}
MAX_CAPTION = 600


def sentences_within(text, limit):
    """Whole sentences of `text` that fit in `limit` characters (at least the first clause)."""
    text = re.sub(r"\s+", " ", text or "").strip()
    if len(text) <= limit:
        return text
    out = ""
    for s in re.split(r"(?<=[.!?])\s+", text):
        if len(out) + len(s) + 1 > limit:
            break
        out = (out + " " + s).strip()
    return out or text[:limit].rsplit(" ", 1)[0]


def compose(cat, auto, voice, sings):
    parts = [SOURCE_TAGS.get(cat, "")]
    room = MAX_CAPTION - len(parts[0]) - (len(voice) + 2 if sings and voice else 0) - 2
    if auto:
        parts.append(sentences_within(auto, max(0, room)))
    if sings and voice:
        parts.append(voice)
    return ". ".join(p.rstrip(". ") for p in parts if p) + "."


def merge(data, labeled, voice, relative_to=None, tag=""):
    ds = data / "dataset"
    by_name = {}
    if labeled:
        for s in labeled.get("samples", []):
            by_name[s.get("filename") or Path(s.get("audio_path", "")).name] = s
    samples = []
    for wav in sorted(ds.glob("*.wav")):
        cat = category_of(wav.name)
        base = dict(by_name.get(wav.name, {}))
        lyr_file = ds / (wav.stem + ".lyrics.txt")
        lyrics = lyr_file.read_text().strip() if lyr_file.exists() else "[Instrumental]"
        instrumental = not lyrics or lyrics.startswith("[Instrumental]")
        meta_file = wav.with_suffix(".json")
        meta = json.loads(meta_file.read_text()) if meta_file.exists() else {}
        audio_path = os.path.relpath(wav, relative_to) if relative_to else str(wav)
        base.update(
            id=base.get("id") or uuid.uuid4().hex[:8],
            audio_path=audio_path, filename=wav.name,
            caption=compose(cat, base.get("caption", ""), voice, sings=cat in SINGS and not instrumental),
            genre=base.get("genre", ""),
            lyrics="[Instrumental]" if instrumental else lyrics,
            raw_lyrics="" if instrumental else lyrics,
            formatted_lyrics="",
            bpm=meta.get("bpm"), keyscale=meta.get("keyscale", ""),
            timesignature=meta.get("timesignature", "4"),
            language="unknown" if instrumental else meta.get("language", "en"),
            is_instrumental=instrumental, custom_tag=tag, labeled=True, prompt_override=None,
        )
        if not base.get("duration"):
            info = sf.info(str(wav))
            base["duration"] = int(round(info.frames / info.samplerate))
        samples.append(base)
    metadata = dict((labeled or {}).get("metadata", {}))
    metadata.update(name=metadata.get("name") or data.name, custom_tag=tag, tag_position="prepend",
                    created_at=datetime.now().isoformat(), num_samples=len(samples),
                    all_instrumental=all(s["is_instrumental"] for s in samples), genre_ratio=0)
    return {"metadata": metadata, "samples": samples}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--data", required=True, type=lambda s: Path(s).expanduser())
    ap.add_argument("--labeled", type=Path)
    ap.add_argument("--voice", type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--relative", action="store_true")
    ap.add_argument("--tag", default="")
    a = ap.parse_args(argv)
    labeled = json.loads(a.labeled.read_text()) if a.labeled and a.labeled.exists() else None
    voice = re.sub(r"\s+", " ", a.voice.read_text()).strip() if a.voice and a.voice.exists() else ""
    if a.out.resolve() == (a.labeled.resolve() if a.labeled else None):
        sys.exit("--out must be a new file; the labeled JSON is kept as it is.")
    result = merge(a.data, labeled, voice, a.out.resolve().parent if a.relative else None, a.tag)
    a.out.write_text(json.dumps(result, indent=2, ensure_ascii=False), encoding="utf-8")
    sung = sum(not s["is_instrumental"] for s in result["samples"])
    names = {x.get("filename") for x in labeled["samples"]} if labeled else set()
    labeled_n = sum(s["filename"] in names for s in result["samples"])
    print(f"{len(result['samples'])} clips ({sung} with lyrics, {labeled_n} with ACE captions) -> {a.out}")
    return result


if __name__ == "__main__":
    main()
