#!/usr/bin/env python3
"""Put label_pod.py's captions into a dataset JSON that already has lyrics, tempo and key.
Standard library only, so it runs on a bare pod. Same caption recipe as merge_captions.py."""
import argparse, json, re
from pathlib import Path
from caption_text import SINGS, compose


def apply(data, labeled, voice):
    by = {s["filename"]: s for s in labeled["samples"]}
    for s in data["samples"]:
        cat = s["filename"].split(" - ", 1)[0]
        hit = by.get(s["filename"], {})
        s["caption"] = compose(cat, hit.get("caption", ""), voice, sings=cat in SINGS and not s["is_instrumental"])
        s["genre"] = hit.get("genre", "")
        s["labeled"] = True
    return data


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    for n in ("json", "labeled", "voice", "out"):
        ap.add_argument("--" + n, required=True, type=Path)
    a = ap.parse_args()
    voice = re.sub(r"\s+", " ", a.voice.read_text(encoding="utf-8")).strip() if a.voice.exists() else ""
    out = apply(json.loads(a.json.read_text(encoding="utf-8")), json.loads(a.labeled.read_text(encoding="utf-8")), voice)
    a.out.write_text(json.dumps(out, indent=1, ensure_ascii=False), encoding="utf-8")
    print(f"{len(out['samples'])} clips -> {a.out}")
