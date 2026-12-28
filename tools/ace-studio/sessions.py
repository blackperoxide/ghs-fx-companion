"""Files behind the Sessions page: songs you save, audio you record or import, and voice references.
Everything stays in ~/Music/GHS/Studio. Names from the page are never used as paths."""
import hashlib, json, re, shutil, tempfile, time
from pathlib import Path

ID = re.compile(r"s[a-z0-9]{6,40}")
AUDIO = re.compile(r"[a-f0-9]{40}")
LIMIT_JSON = 4 * 1024**2

def folder(base, name):
    f = base / name
    f.mkdir(parents=True, exist_ok=True)
    return f

def listing(base):
    out = []
    for p in folder(base, "Sessions").glob("*.json"):
        try:
            d = json.loads(p.read_text())
            out.append(dict(id=d["id"], name=str(d["name"])[:72], changed=p.stat().st_mtime))
        except (ValueError, KeyError, OSError, TypeError): continue
    return sorted(out, key=lambda x: -x["changed"])

def load(base, sid):
    if not ID.fullmatch(sid): raise ValueError("Session not found.")
    p = folder(base, "Sessions") / (sid + ".json")
    if not p.is_file(): raise ValueError("Session not found.")
    return json.loads(p.read_text())

def store(base, d, save):
    if not isinstance(d, dict) or not ID.fullmatch(str(d.get("id"))) or not isinstance(d.get("tracks"), list): raise ValueError("Not a session.")
    p = folder(base, "Sessions") / (d["id"] + ".json")
    if p.exists():  # one step back, in case a save goes wrong
        shutil.copyfile(p, p.with_suffix(".previous"))
    save(p, d)
    return dict(ok=True, saved=time.time())

def receive(rfile, count, dest_folder, check):
    """Streams an uploaded WAV to disk and names it by its contents, so the same audio is kept once."""
    digest = hashlib.sha1()
    with tempfile.NamedTemporaryFile(dir=dest_folder, suffix=".part", delete=False) as f:
        tmp = Path(f.name)
        try:
            while count:
                chunk = rfile.read(min(262144, count))
                if not chunk: raise ValueError("Upload interrupted.")
                f.write(chunk); digest.update(chunk); count -= len(chunk)
            f.flush()
            with tmp.open("rb") as g: seconds = check(g, tmp.stat().st_size)
        except Exception:
            tmp.unlink(); raise
    dest = dest_folder / (digest.hexdigest() + ".wav")
    tmp.replace(dest)
    return dest, seconds

def audio_path(base, out, src):
    """'clip:<hash>' is session audio, 'render:<file name>' is a finished take. Nothing else resolves."""
    kind, _, name = str(src).partition(":")
    if kind == "clip" and AUDIO.fullmatch(name): p = folder(base, "Sessions/Audio") / (name + ".wav")
    elif kind == "render": p = next((q for q in out.glob("*.wav") if q.name == name), None)
    else: p = None
    if not p or not p.is_file(): raise ValueError("That audio has been moved or deleted.")
    return p

def library(out, check):
    rows = []
    for p in out.glob("*.wav"):
        try:
            with p.open("rb") as f: seconds = check(f, p.stat().st_size)
            title = p.stem
            side = p.with_suffix(".json")
            if side.is_file(): title = str(json.loads(side.read_text()).get("title") or p.stem)
            rows.append(dict(src="render:" + p.name, name=title[:90], seconds=round(seconds, 2), made=p.stat().st_mtime))
        except (ValueError, OSError, AttributeError): continue
    return sorted(rows, key=lambda x: -x["made"])[:300]

def voices(base): return sorted((p.stem for p in folder(base, "Voice").glob("*.wav")), key=str.lower)

def voice_path(base, name):
    p = next((q for q in folder(base, "Voice").glob("*.wav") if q.stem == name), None)
    if not p: raise ValueError("Choose a voice from the list.")
    return p

def keep_voice(base, name, tmp):
    clean = re.sub(r"[^\w -]", "", str(name)).strip()[:40] or "My voice"
    dest, k = folder(base, "Voice") / (clean + ".wav"), 2
    while dest.exists():
        dest = folder(base, "Voice") / f"{clean} {k}.wav"; k += 1
    tmp.replace(dest)
    return dest.stem
