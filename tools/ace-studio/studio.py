"""GHS ACE Studio. Standard library only. Loopback UI with optional, user-approved Claude subprocess."""
import producer, sessions
import http.client, json, os, re, secrets, shutil, struct, tempfile, threading, time
import urllib.parse, webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

HERE = Path(__file__).resolve().parent
BASE = Path.home() / "Music/GHS/Studio"
OUT = BASE / "ACE Renders"
ADDONS = BASE / "Style Add-ons"
ADDON_MARKERS = ("adapter_config.json", "lokr_weights.safetensors")
loaded_addon = None  # adapter path this Studio last loaded into ACE-Step
PORT = 8017
API = 8001
LIMIT = 256 * 1024**2
TOKEN = secrets.token_hex(24)
analyzing = threading.Lock()
lock = threading.Lock()
active = False

def save(path, data):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(data, indent=2))
    tmp.replace(path)

def api(path, body=None, typ="application/json", output=None):
    conn = http.client.HTTPConnection("127.0.0.1", API, timeout=4 if path=="/health" else 600)
    try:
        headers = {"Content-Type":typ}
        if os.getenv("ACESTEP_API_KEY"):
            headers["Authorization"] = "Bearer " + os.environ["ACESTEP_API_KEY"]
        if hasattr(body,"fileno"):
            headers["Content-Length"]=str(os.fstat(body.fileno()).st_size)
        conn.request("POST" if body is not None else "GET", path, body, headers)
        r = conn.getresponse()
        if r.status != 200:
            raise ValueError("ACE-Step HTTP %s. "%r.status + ("Set ACESTEP_API_KEY in Terminal." if r.status in (401,403) else r.read(200).decode(errors="replace")))
        if output:
            tmp = output.with_suffix(".part")
            try:
                with tmp.open("wb") as f:
                    while True:
                        block = r.read(262144)
                        if not block: break
                        if f.tell()+len(block)>LIMIT: raise ValueError("WAV exceeds 256 MiB.")
                        f.write(block)
                with tmp.open("rb") as f: check_wave(f,tmp.stat().st_size)
                tmp.replace(output)
            finally:
                if tmp.exists(): tmp.unlink()
            return
        obj = json.loads(r.read(2**21))
        if isinstance(obj,dict) and obj.get("error"): raise ValueError(str(obj["error"])[:240])
        return obj.get("data",obj) if isinstance(obj,dict) else obj
    finally: conn.close()

def check_wave(f,size):
    header=f.read(12)
    if header[:4]!=b"RIFF" or header[8:]!=b"WAVE" or int.from_bytes(header[4:8],"little")+8>size:
        raise ValueError("Use a complete PCM or float WAV file.")
    rate=0
    for _ in range(1024):
        if f.tell()+8>size: break
        tag,n=struct.unpack("<4sI",f.read(8))
        end=f.tell()+n
        if end>size: raise ValueError("Truncated audio.")
        if tag==b"fmt " and n>=16:
            fmt,ch,hz,rate,align,bits=struct.unpack("<HHIIHH",f.read(16))
            if fmt==65534:
                if n<40: raise ValueError("Invalid WAV extension.")
                extra=f.read(24)
                fmt=int.from_bytes(extra[8:12],"little")
                if extra[12:]!=bytes.fromhex("00001000800000aa00389b71"): raise ValueError("Unsupported WAV encoding.")
            if (fmt not in (1,3) or ch not in (1,2) or not hz or rate!=hz*align
                    or bits not in ((32,64) if fmt==3 else (8,16,24,32)) or align!=ch*(bits//8)):
                raise ValueError("Use mono or stereo PCM WAV.")
        if tag==b"data" and rate and n:
            if n%align: raise ValueError("Incomplete WAV sample frame.")
            return n/rate
        f.seek(end+n%2)
    raise ValueError("Missing WAV data.")

def params(d,duration=None):
    mode=d["mode"]
    if mode not in ("cover","text2music","repaint"): raise ValueError("Invalid mode")
    prompt=d["prompt"].strip()
    if not prompt or len(prompt)>3000: raise ValueError("Enter a sound description.")
    length=duration if mode!="text2music" else int(d["seconds"])
    if length is None or not 10<=length<=600: raise ValueError("Choose 10–600 seconds of audio.")
    p=dict(task_type=mode,prompt=prompt,audio_duration=round(length,3),audio_format="wav",
        batch_size=1,thinking=False,use_cot_caption=False,use_cot_language=False,
        inference_steps=int(d["steps"]), lyrics="[Instrumental]" if d["instrumental"] else d["lyrics"][:9000])
    if p["inference_steps"] not in (8,16,32,50): raise ValueError("Invalid step count.")
    if mode=="cover":
        p["audio_cover_strength"]=float(d["strength"])
        if not 0<=p["audio_cover_strength"]<=1: raise ValueError("Invalid cover strength.")
    if mode=="repaint":
        a,b=float(d["start"]),float(d["end"])
        if not 0<=a<b<=length+0.05: raise ValueError("Select the part to redo.")
        p.update(repainting_start=round(a,3),repainting_end=round(min(b,length),3),chunk_mask_mode="explicit")
    if d.get("key"): p["key_scale"]=str(d["key"])[:20]
    if d.get("bpm"):
        p["bpm"]=int(d["bpm"])
        if not 30<=p["bpm"]<=300: raise ValueError("BPM must be 30–300.")
    if str(d.get("seed","")).strip():
        p.update(use_random_seed=False,seed=int(d["seed"]))
        if not 0<=p["seed"]<=2147483647: raise ValueError("Invalid seed.")
    return p

def addons():
    """Trained style add-ons in Studio/Style Add-ons: LoRA folders (adapter_config.json) or LoKr
    folders (lokr_weights.safetensors), up to four levels deep, symlinked folders included.
    Returns (name, path) pairs, newest first; name is the path relative to the add-ons folder."""
    found, seen = [], set()
    if not ADDONS.is_dir(): return found
    for root, dirs, files in os.walk(ADDONS, followlinks=True):
        real = os.path.realpath(root)
        rel = Path(root).relative_to(ADDONS)
        if real in seen or len(rel.parts) > 4:
            dirs[:] = []
            continue
        seen.add(real)
        dirs[:] = sorted(x for x in dirs if not x.startswith("."))
        if rel.parts and any(m in files for m in ADDON_MARKERS):
            found.append((rel.as_posix(), Path(root)))
    found.sort(key=lambda a: max(a[1].stat().st_mtime, *((a[1]/m).stat().st_mtime for m in ADDON_MARKERS if (a[1]/m).exists())), reverse=True)
    return found

def addon_choice(d):
    name=str(d.get("addon") or "").strip()
    if not name: return None
    path=dict(addons()).get(name)
    if not path: raise ValueError("Choose a style add-on from the list.")
    scale=float(d.get("addon_scale",0.8))
    if not 0<=scale<=1: raise ValueError("Add-on strength must be 0–100%.")
    return dict(name=name,path=str(path),scale=round(scale,2))

def apply_addon(choice):
    """Put ACE-Step's adapter state in line with one take before it is submitted. The adapter is
    server-wide, so a take without an add-on switches a loaded one off rather than unloading it."""
    global loaded_addon
    try: status=api("/v1/lora/status")
    except ValueError as e:
        if "not initialized" not in str(e).lower(): raise
        if not choice: return
        api("/v1/init",b"{}")
        status=api("/v1/lora/status")
    if not choice:
        if status.get("lora_loaded") and status.get("use_lora"):
            api("/v1/lora/toggle",json.dumps({"use_lora":False}).encode())
        return
    if not status.get("lora_loaded") or loaded_addon!=choice["path"]:
        if status.get("lora_loaded"): api("/v1/lora/unload",b"{}")
        loaded_addon=None
        api("/v1/lora/load",json.dumps({"lora_path":choice["path"]}).encode())
        loaded_addon=choice["path"]
    api("/v1/lora/scale",json.dumps({"scale":choice["scale"]}).encode())
    api("/v1/lora/toggle",json.dumps({"use_lora":True}).encode())

def submit(p,src,voice=None):
    if p["task_type"]=="text2music":
        return api("/release_task",json.dumps(p).encode())
    boundary=secrets.token_hex(20)
    with tempfile.TemporaryFile() as body:
        for k,v in p.items():
            val=v if isinstance(v,str) else json.dumps(v)
            body.write((f'--{boundary}\r\nContent-Disposition: form-data; name="{k}"\r\n\r\n{val}\r\n').encode())
        body.write((f'--{boundary}\r\nContent-Disposition: form-data; name="src_audio"; filename="guide.wav"\r\nContent-Type: audio/wav\r\n\r\n').encode())
        src.seek(0)
        shutil.copyfileobj(src,body)
        if voice:
            body.write((f'\r\n--{boundary}\r\nContent-Disposition: form-data; name="reference_audio"; filename="voice.wav"\r\nContent-Type: audio/wav\r\n\r\n').encode())
            with voice.open("rb") as f: shutil.copyfileobj(f,body)
        body.write(f'\r\n--{boundary}--\r\n'.encode())
        body.seek(0)
        return api("/release_task",body,"multipart/form-data; boundary="+boundary)

def run(j,src):
    global active
    path=OUT/(j["id"]+".json")
    def update(stage,msg):
        with lock:
            j.update(stage=stage,msg=msg)
            save(path,j)
    try:
        if not j.get("task"):
            if j.get("addon"): update("sending","Loading style add-on "+j["addon"]["name"]+"…")
            apply_addon(j.get("addon"))
            update("sending","Submitting one take. First model load can take several minutes.")
            result=submit(j["params"],src,sessions.voice_path(BASE,j["voice"]) if j.get("voice") else None)
            j["task"]=result["task_id"]
            if not j["task"]: raise ValueError("Missing task ID.")
        update("working","Waiting for ACE-Step to finish.")
        for _ in range(1800):
            rows=api("/query_result",json.dumps({"task_id_list":[j["task"]]}).encode())
            if rows:
                row=rows[0]
                if row.get("task_id",j["task"])!=j["task"]: raise ValueError("Wrong task ID.")
                status=int(row["status"])
                if status==2:
                    update("failed",str(row.get("error") or row.get("result") or "Generation failed")[:300])
                    return
                if status==1:
                    result=row["result"]
                    if isinstance(result,str): result=json.loads(result)
                    url=urllib.parse.urlsplit(result[0]["file"])
                    if url.path!="/v1/audio" or not url.query: raise ValueError("Unexpected ACE-Step audio URL.")
                    update("download","Saving and verifying WAV…")
                    api("/v1/audio?"+url.query,output=path.with_suffix(".wav"))
                    update("ready","Saved to Music/GHS/Studio/ACE Renders.")
                    return
            time.sleep(4)
        raise TimeoutError("Still waiting after two hours.")
    except Exception as e:
        update("paused" if j.get("task") else "failed",str(e)[:240]+(" Resume to check the same task." if j.get("task") else " Check the ACE queue before trying again."))
    finally:
        if src: src.close()
        with lock: active=False

def jobs():
    for path in sorted(OUT.glob("take-*.json"),reverse=True):
        try:
            j=json.loads(path.read_text())
            if j["id"]!=path.stem or not re.fullmatch(r"take-[0-9]+-[a-f0-9]{8}",path.stem): continue
            if j["stage"]=="ready" and not path.with_suffix(".wav").exists():continue
            if not active and j["stage"] in ("working","sending","download"):
                j.update(stage="paused" if j.get("task") else "failed",msg="Studio restarted. Check the existing task.")
            yield j
        except (ValueError,KeyError,OSError,TypeError):continue

def drop(j):
    if j["stage"]!="ready": raise ValueError("Wait for a finished WAV.")
    folder=BASE/"Drop"
    folder.mkdir(parents=True,exist_ok=True)
    if j.get("sent"):return
    name=re.sub(r'[^\w -]', '',j["title"])[:52].strip() or "ACE"
    dest=folder/(name+" "+j["id"]+".wav")
    with tempfile.NamedTemporaryFile(dir=folder,suffix=".part",delete=False) as f:
        tmp=Path(f.name)
    try:
        shutil.copyfile(OUT/(j["id"]+".wav"),tmp)
        if dest.exists(): raise ValueError("Already in Drop.")
        tmp.replace(dest)
        j["sent"]=True
        save(OUT/(j["id"]+".json"),j)
    finally:
        if tmp.exists():tmp.unlink()

class Handler(BaseHTTPRequestHandler):
    def log_message(self,*a):pass
    def reply(self,data,status=200,typ="application/json"):
        if not isinstance(data,bytes): data=json.dumps(data).encode()
        self.send_response(status)
        self.send_header("Content-Type",typ)
        self.send_header("Content-Length",str(len(data)))
        self.send_header("Cache-Control","no-store")
        self.send_header("X-Frame-Options","DENY")
        self.send_header("X-Content-Type-Options","nosniff")
        self.send_header("Content-Security-Policy","default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'unsafe-inline'; media-src 'self' blob:; frame-ancestors 'none'; base-uri 'none'")
        self.end_headers()
        self.wfile.write(data)

    def audio(self,path):
        size=path.stat().st_size
        rng=self.headers.get("Range","")
        m=re.fullmatch(r"bytes=(\d*)-(\d*)",rng)
        start,end=0,size-1
        if m:
            if m[1]:
                start=int(m[1])
                if m[2]:end=min(end,int(m[2]))
            elif m[2]:start=max(0,size-int(m[2]))
            if start>end:return self.reply({},416)
        self.send_response(206 if m else 200)
        if m:self.send_header("Content-Range",f"bytes {start}-{end}/{size}")
        self.send_header("Accept-Ranges","bytes")
        self.send_header("Content-Type","audio/wav")
        self.send_header("Content-Length",str(end-start+1))
        self.send_header("Cross-Origin-Resource-Policy","same-origin")
        self.end_headers()
        with path.open("rb") as f:
            f.seek(start)
            while f.tell()<=end:
                data=f.read(min(131072,end+1-f.tell()))
                if not data:break
                self.wfile.write(data)

    def compare_audio(self,d,remaining):
        import match
        n = d.get('bytes')
        if type(n)!=int or not 0<n<=LIMIT or not 0<remaining-n<=LIMIT:
            raise ValueError("Select two WAV files up to 256 MiB each.")
        if not analyzing.acquire(False):return self.reply({"error":"Another comparison is running."},409)
        try:
            self.connection.settimeout(60)
            with tempfile.TemporaryDirectory() as tmp:
                paths = [Path(tmp)/name for name in ('mix.wav','ref.wav')]
                durations = []
                for path,count in zip(paths,(n,remaining-n)):
                    with path.open('wb+') as f:
                        while count:
                            chunk=self.rfile.read(min(262144,count))
                            if not chunk: raise ValueError("Incomplete WAV upload.")
                            f.write(chunk)
                            count-=len(chunk)
                        f.seek(0)
                        durations.append(check_wave(f,path.stat().st_size))
                report=match.compare(*(match.measure(p,t) for p,t in zip(paths,durations)),match.inventory())
                if d.get("publish") is True:
                    folder=BASE/"Flowave"/secrets.token_hex(8)
                    folder.mkdir(parents=True,exist_ok=False)
                    try:
                        shutil.copyfile(paths[0],folder/"Mix.wav")
                        report.update(id=folder.name,source_path=str(folder/"Mix.wav"),
                            recipe_path=str(folder/"Chain.json"))
                        save(folder/"Chain.json",report)
                    except Exception:
                        shutil.rmtree(folder,ignore_errors=True)
                        raise
                self.reply(report)
        finally: analyzing.release()

    def handle_call(self,post):
        global active
        host=f"127.0.0.1:{PORT}"
        if self.headers.get("Host")!=host:return self.reply({},403)
        if not post and self.path=="/favicon.ico":return self.reply(b"",200,"image/x-icon")
        if not post and self.path=="/producer.js":
            return self.reply((HERE/"producer.js").read_bytes(),200,"application/javascript")
        if not post and self.path in ("/session.js","/session-core.js","/session-worklet.js"):
            return self.reply((HERE/self.path[1:]).read_bytes(),200,"application/javascript")
        if not post and self.path=="/session":
            return self.reply((HERE/"Session.html").read_bytes().replace(b"__SESSION__",TOKEN.encode()),200,"text/html; charset=utf-8")
        if not post and self.path=="/":
            return self.reply((HERE/"Studio.html").read_bytes().replace(b"__SESSION__",TOKEN.encode()),200,"text/html; charset=utf-8")
        if not post and re.fullmatch(r"/take-\d+-[a-f0-9]{8}\.wav",self.path):
            return self.audio(OUT/self.path[1:])
        if self.headers.get("X-Studio")!=TOKEN or self.headers.get("Origin","http://"+host)!="http://"+host:
            return self.reply({},403)
        if not post:
            if self.path=="/producer":
                return self.reply({"claude":bool(producer.executable()),"budget":producer.budget(BASE,{})})
            if self.path=="/health":
                info=api("/health")
                if not isinstance(info,dict) or "ace" not in str(info.get("service","ACE-Step")).lower() or info.get("status") not in ("ok","healthy","ready"):raise ValueError("Unexpected /health response")
                return self.reply({"ok":True})
            if self.path=="/addons":
                return self.reply({"addons":[n for n,_ in addons()],"folder":str(ADDONS)})
            if self.path=="/jobs":
                with lock: result={"jobs":list(jobs()),"busy":active}
                return self.reply(result)
            if self.path=="/sessions":return self.reply({"sessions":sessions.listing(BASE),"voices":sessions.voices(BASE)})
            if self.path.startswith("/session/"):return self.reply(sessions.load(BASE,self.path[9:]))
            if self.path=="/library":return self.reply({"takes":sessions.library(OUT,check_wave)})
            if self.path.startswith("/audio?src="):
                return self.audio(sessions.audio_path(BASE,OUT,urllib.parse.unquote(self.path[11:])))
            return self.reply({},404)
        size=int(self.headers.get("Content-Length","0"))
        if size<1 or size>(2 if self.path=="/compare" else 1)*LIMIT+65536:return self.reply({"error":"Request too large or empty."},413)
        if self.path=="/session/save":
            if size>sessions.LIMIT_JSON:return self.reply({"error":"This session is too large to save."},413)
            return self.reply(sessions.store(BASE,json.loads(self.rfile.read(size)),save))
        header=self.rfile.readline(min(65536,size))
        d=json.loads(header)
        if not isinstance(d,dict):raise ValueError("Invalid request")
        if self.path in ("/clip","/voice"):
            if size-len(header)>LIMIT:return self.reply({"error":"WAV exceeds 256 MiB."},413)
            self.connection.settimeout(60)
            path,seconds=sessions.receive(self.rfile,size-len(header),sessions.folder(BASE,"Sessions/Audio" if self.path=="/clip" else "Voice"),check_wave)
            if self.path=="/voice":return self.reply({"voice":sessions.keep_voice(BASE,d.get("name"),path)})
            return self.reply({"src":"clip:"+path.stem,"seconds":seconds})
        if self.path=="/compare":return self.compare_audio(d,size-len(header))
        if self.path in ("/budget","/advise"):
            if size!=len(header) or self.headers.get("Origin")!="http://"+host:
                return self.reply({},403)
            return self.reply(producer.budget(BASE,d) if self.path=="/budget" else producer.advise(d))
        with lock:
            if self.path in ("/drop","/resume"):
                j=next((i for i in jobs() if i["id"]==d["id"]),None)
                if not j:raise ValueError("Take not found.")
                if self.path=="/drop":
                    drop(j)
                    return self.reply({"ok":True})
                if j["stage"]!="paused":raise ValueError("Cannot resume this job.")
            elif self.path!="/create":return self.reply({},404)
            if active:return self.reply({"error":"A render is already running."},409)
            active=True
        src=None
        try:
            if self.path=="/create":
                duration=None
                if d["mode"]!="text2music":
                    remaining=size-len(header)
                    if remaining>LIMIT:raise ValueError("WAV exceeds 256 MiB.")
                    src=tempfile.TemporaryFile()
                    self.connection.settimeout(30)
                    while remaining:
                        data=self.rfile.read(min(262144,remaining))
                        if not data:raise ValueError("Upload interrupted.")
                        src.write(data)
                        remaining-=len(data)
                    src.seek(0)
                    duration=check_wave(src,size-len(header))
                j=dict(id=f"take-{time.time_ns()}-{secrets.token_hex(4)}",title=d["title"].strip()[:72] or "Untitled",params=params(d,duration))
                addon=addon_choice(d)
                if addon:j["addon"]=addon
                if d.get("voice") and src:
                    sessions.voice_path(BASE,d["voice"])
                    j["voice"]=d["voice"]
            j.update(stage="working",msg="Preparing audio…")
            save(OUT/(j["id"]+".json"),j)
            threading.Thread(target=run,args=(j,src),daemon=True).start()
        except Exception:
            if src:src.close()
            with lock:active=False
            raise
        self.reply({"id":j["id"]})

    def serve(self,post):
        try:self.handle_call(post)
        except (BrokenPipeError,ConnectionResetError):pass
        except Exception as e:self.reply({"error":str(e)[:240]},400)
    def do_GET(self):self.serve(False)
    def do_POST(self):self.serve(True)

def main():
    os.umask(0o077)
    OUT.mkdir(parents=True,exist_ok=True)
    ADDONS.mkdir(parents=True,exist_ok=True)
    url=f"http://127.0.0.1:{PORT}/"
    with ThreadingHTTPServer(("127.0.0.1",PORT),Handler) as server:
        print("GHS ACE Studio  •  "+url+"\nKeep this open during a render. Control-C stops the interface.")
        if not os.environ.get("GHS_NO_BROWSER"):webbrowser.open(url)
        try:server.serve_forever()
        except KeyboardInterrupt:pass

if __name__=="__main__":main()
