"""How a training caption is worded: what the clip is + how it sounds + your voice."""
import re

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
