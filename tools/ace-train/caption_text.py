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


# The auto-captioner sometimes hears things that aren't there (a sung phone memo as "an
# instrumental piano piece"). We know what each clip is, so sentences that contradict it go.
# Whole words only: "sharp" is not a harp, "organic" is not an organ, "increasing" is not singing.
_DRUMS = r"\b(drum\w*|percussi\w+|kicks?|snares?|hi-hats?|cymbals?|beats?|808s?)\b"
_KEYS = (r"\b(pianos?|synth\w*|organs?|keyboards?|pads?|string section|violins?|cellos?|orchestra\w*|"
         r"brass|sax\w*|flutes?|harps?|bells?)\b")
_VOICE = r"\b(vocal\w*|voices?|sing|sings|singer\w*|singing|sung|raps?|rapper\w*|rapping|choirs?|lyrics?)\b"
CONTRADICTS = {
    "guitar": re.compile(rf"{_DRUMS}|{_KEYS}|{_VOICE}", re.I),
    "bass": re.compile(rf"{_DRUMS}|{_KEYS}|{_VOICE}", re.I),
    "vocal": re.compile(rf"{_DRUMS}|{_KEYS}|guitar|bass\b|instrumental", re.I),
}
SUNG_CONTRADICTS = re.compile(r"instrumental (piece|track|composition|song|loop)|no vocals|without vocals|\b(female|woman|soprano|alto)\b", re.I)


def consistent(cat, auto, sings):
    """The sentences of `auto` that fit what the clip is known to be. A sung clip described as an
    instrumental was misheard as a whole, so nothing of that description is kept."""
    if sings and (SUNG_CONTRADICTS.search(auto or "") or
                  (re.search(r"\binstrumental\b", auto or "", re.I) and not re.search(_VOICE, auto, re.I))):
        return ""
    bad = CONTRADICTS.get(cat)
    parts = re.split(r"(?<=[.!?])\s+", re.sub(r"\s+", " ", auto or "").strip())
    return " ".join(s for s in parts if s and not (bad and bad.search(s)))


def compose(cat, auto, voice, sings):
    auto = consistent(cat, auto, sings)
    parts = [SOURCE_TAGS.get(cat, "")]
    room = MAX_CAPTION - len(parts[0]) - (len(voice) + 2 if sings and voice else 0) - 2
    if auto:
        parts.append(sentences_within(auto, max(0, room)))
    if sings and voice:
        parts.append(voice)
    return ". ".join(p.rstrip(". ") for p in parts if p) + "."
