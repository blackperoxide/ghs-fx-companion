"""Real Chrome with a fake microphone against studio.py and a pretend ACE-Step.
python3 test_session_browser.py [guide.wav takeA.wav takeB.wav] [--shots DIR]"""
import io, math, os, struct, sys, tempfile, threading, time, wave, json
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from playwright.sync_api import sync_playwright
import studio as s

def tone(sec, hz, rate=48000):
    b = io.BytesIO()
    with wave.open(b, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(rate)
        w.writeframes(b"".join(struct.pack("<h", int(9000 * math.sin(6.28318 * hz * i / rate))) for i in range(int(sec * rate))))
    return b.getvalue()
args = [a for a in sys.argv[1:]]; shots = None
if "--shots" in args: i = args.index("--shots"); shots = Path(args[i + 1]); del args[i:i + 2]
tmp = Path(tempfile.mkdtemp()); s.BASE = tmp; s.OUT = tmp / "ACE Renders"; s.OUT.mkdir(parents=True)
names = ["Loop", "Take A", "Take B"]
for n, k in zip(names, range(3)): (s.OUT / (n + ".wav")).write_bytes(Path(args[k]).read_bytes() if len(args) > k else tone(26, 220 * (k + 1)))
sent = []
def fake_run(j, src):
    sent.append(dict(j, bytes=0 if src is None else (src.seek(0, 2), src.tell())[1])); time.sleep(.3)
    (s.OUT / (j["id"] + ".wav")).write_bytes(tone(26, 700)); j.update(stage="ready", msg="Ready"); s.save(s.OUT / (j["id"] + ".json"), j); time.sleep(.5); s.active = False
s.api = lambda *a, **k: {"status": "ok"}
s.run = fake_run
s.apply_addon = lambda *a, **k: None
srv = ThreadingHTTPServer(("127.0.0.1", 0), s.Handler); s.PORT = srv.server_port
threading.Thread(target=srv.serve_forever, daemon=True).start()
done = 0
def ok(what, good, extra=""):
    global done
    print(("ok   " if good else "FAIL ") + what, extra); done += 1
    if not good: raise SystemExit(1)
def shot(page, name):
    if shots: shots.mkdir(exist_ok=True, parents=True); page.screenshot(path=str(shots / (name + ".png")))
def poll(page):  # the page's security policy rules out wait_for_function
    def wait(js):
        for _ in range(250):
            try:
                if page.evaluate(js): return
            except Exception: pass
            time.sleep(.1)
        raise SystemExit("FAIL never happened: " + js + "\n" + page.inner_text("#toast") + page.inner_text("#say"))
    return wait
with sync_playwright() as pw:
    b = pw.chromium.launch(executable_path=os.environ.get("CHROME", "/usr/bin/google-chrome"), args=["--use-fake-device-for-media-stream", "--use-fake-ui-for-media-stream", "--autoplay-policy=no-user-gesture-required"])
    c = b.new_context(viewport=dict(width=1440, height=860), accept_downloads=True, permissions=["microphone"]); page = c.new_page(); page.set_default_timeout(20000)
    errors = []; page.on("response", lambda q: errors.append("%d %s" % (q.status, q.url)) if q.status >= 400 else None); page.on("pageerror", lambda e: errors.append(str(e))); page.on("console", lambda m: errors.append(m.text) if m.type == "error" else None)
    url = "http://127.0.0.1:%d/session" % s.PORT; page.goto(url); wait = poll(page); J = page.evaluate
    page.wait_for_selector("#empty"); shot(page, "0-empty")
    page.click("[data-tab=library]"); add = lambda n: page.locator(".item", has=page.get_by_text(n, exact=True)).get_by_role("button", name="Add").click()
    add("Loop"); wait("__S.s.tracks.length===1"); page.get_by_role("button", name="New track").click(); add("Take A"); wait("__S.s.tracks[1].lanes.length===1"); add("Take B"); wait("__S.s.tracks[1].lanes.length===2")
    ok("library takes land on tracks as lanes", J("__S.C.heard(__S.s.tracks[1]).map(q=>q.name).join()") == "Take B")
    lane = page.locator(".lane").first; box = lane.bounding_box(); px = J("__S.px"); bar = J("__S.C.bar(__S.s)")
    page.mouse.move(box["x"] + px * bar * .1, box["y"] + 30); page.mouse.down(); page.mouse.move(box["x"] + px * bar * 1.9, box["y"] + 30, steps=5); page.mouse.up()
    ok("drag across a take mashes it in on the bar", J("__S.C.heard(__S.s.tracks[1]).map(q=>q.name).join()") == "Take A,Take B", J("JSON.stringify(__S.s.tracks[1].comp.map(r=>[+(r.a/__S.C.bar(__S.s)).toFixed(2),r.lane]))"))
    ok("switch points sit on bars", J("__S.s.tracks[1].comp.slice(1,2).every(r=>Math.abs(r.a/__S.C.bar(__S.s)-Math.round(r.a/__S.C.bar(__S.s)))<1e-6)"))
    ok("the mix has no hole or click at the joins", J("""async()=>{const S=__S.s,j=S.tracks[1].comp[1].a,{chs}=await __S.bounce([S.tracks[1]],j-.05,j+.05),c=chs[0];let step=0,low=9;for(let i=1;i<c.length;i++)step=Math.max(step,Math.abs(c[i]-c[i-1]));for(let i=0;i+240<c.length;i+=240){let e=0;for(let k=i;k<i+240;k++)e=Math.max(e,Math.abs(c[k]));low=Math.min(low,e)}return step<.35&&low>1e-4}"""))
    shot(page, "1-mashup")
    page.keyboard.press("Control+z"); ok("undo puts it back", J("__S.C.heard(__S.s.tracks[1]).length") == 1); page.keyboard.press("Shift+Control+z"); ok("redo", J("__S.C.heard(__S.s.tracks[1]).length") == 2)
    page.click("#play"); time.sleep(1); t = J("__S.where()"); ok("plays in time", .5 < t < 1.4, t); page.click("#play"); ok("pauses", J("!__S.playing"))
    r = page.locator("#rule").bounding_box()
    page.mouse.move(r["x"] + 2, r["y"] + 10); page.mouse.down(); page.mouse.move(r["x"] + px * bar * 4, r["y"] + 10, steps=5); page.mouse.up()
    ok("ruler drag selects and loops", J("__S.s.loop.on && Math.abs(__S.s.loop.b-4*__S.C.bar(__S.s))<1e-6"))
    J("()=>{__S.s.loop.a=0;__S.s.loop.b=1.2}"); page.click("#start"); page.click("#play"); time.sleep(3); ok("loop keeps going round", J("!!__S.playing && __S.where()<=1.21 && __S.playing.passes.length>=3")); page.click("#play"); J("()=>{__S.s.loop.on=false;__S.s.loop.a=__S.s.loop.b=0}"); page.click("#start")
    page.click("#rec"); wait("!!__S.rec"); time.sleep(6.5); shot(page, "2-recording"); page.click("#rec"); wait("__S.s.tracks.some(t=>t.voice&&t.clips.length)")
    d = J("__S.s.tracks.find(t=>t.voice).clips[0].dur"); ok("recording lands at bar 1 after the count-in", 2.2 < d < 4.2, d)
    ok("the recording has sound in it", J("()=>{const b=__S.audio.get(__S.s.tracks.find(t=>t.voice).clips[0].src).getChannelData(0);let p=0;for(const v of b)p=Math.max(p,Math.abs(v));return p>.05}"))
    page.click("#rec"); wait("!!__S.rec"); time.sleep(5); page.click("#rec"); wait("__S.s.tracks.find(t=>t.voice).lanes.length===2"); ok("a second recording is a second take, same track", J("__S.s.tracks.filter(t=>t.voice).length") == 1)
    page.click("#rec"); wait("!!__S.rec"); time.sleep(4.5); page.click("#undo"); page.click("#rec"); wait("__S.s.tracks.find(t=>t.voice).lanes.length===3"); page.click("#redo"); ok("undo during a recording can't lose it", J("__S.s.tracks.find(t=>t.voice).lanes.length") == 3)
    page.route("**/clip", lambda q: q.abort()); page.click("#rec"); wait("!!__S.rec"); time.sleep(4.5)
    with page.expect_download() as dl: page.click("#rec")
    ok("if the studio can't store a take it's downloaded, not lost", dl.value.suggested_filename.endswith("Voice take 4.wav")); page.unroute("**/clip")
    page.route("**/session/save", lambda q: q.abort()); page.click("#undo"); page.click("#open"); page.click("#newSong"); time.sleep(1); ok("an unsaved song stays open", J("__S.s.tracks.length") == 3); page.unroute("**/session/save"); wait("document.querySelector('#saved').textContent==='Saved'"); errors.clear()
    # drag a clip one bar later
    clip = page.locator(".track").first.locator(".main .clip").first; cb = clip.bounding_box(); before = J("__S.s.tracks[0].clips[0].start"); px = J("__S.px")
    page.mouse.move(cb["x"] + 120, cb["y"] + 40); page.mouse.down(); page.mouse.move(cb["x"] + 120 + px * bar, cb["y"] + 40, steps=6); page.mouse.up()
    ok("clip drags to the next bar", abs(J("__S.s.tracks[0].clips[0].start") - bar) < 1e-6); page.keyboard.press("Control+z")
    page.click("[data-tab=make]"); page.click("#make"); ok("asks for a description first", "Describe" in page.inner_text("#say"))
    page.click("#mine"); page.locator("#listen label", has_text="My voice").locator("input").uncheck(); page.click("#make"); wait("__S.s.tracks.some(t=>t.name==='AI music')")
    ok("new music follows what's ticked, as a real file", sent[0]["params"]["task_type"] == "cover" and sent[0]["bytes"] > 1e6, sent[0]["params"].get("bpm")); wait("document.querySelector('#say').textContent.startsWith('Done')")
    ok("sources are muted, the voice isn't", J("__S.s.tracks.filter(t=>t.mute).map(t=>t.name).join()") == "Loop,Track 2")
    page.click("[data-mode=redo]"); page.click("#make"); ok("redo needs a selection", "ruler" in page.inner_text("#say"))
    r = page.locator("#rule").bounding_box(); px = J("__S.px"); page.mouse.move(r["x"] + px * bar * 1, r["y"] + 10); page.mouse.down(); page.mouse.move(r["x"] + px * bar * 3, r["y"] + 10, steps=5); page.mouse.up(); page.click("#make"); wait("__S.s.tracks.some(t=>t.name==='Redone parts')")
    p = sent[-1]["params"]; ok("redo sends just that range", p["task_type"] == "repaint" and abs(p["repainting_start"] - bar) < .01 and abs(p["repainting_end"] - 3 * bar) < .01)
    ok("old part goes quiet only there", J("()=>{const h=__S.C.heard(__S.s.tracks.find(t=>t.name==='AI music'));return h.length===2}")); wait("document.querySelector('#say').textContent.startsWith('Done')"); shot(page, "3-made")
    page.click("#export")
    with page.expect_download() as dl: page.click("[data-out=mix]")
    f = Path(dl.value.path()); w = wave.open(str(f)); ok("export is a 24-bit 48k WAV", w.getsampwidth() == 3 and w.getframerate() == 48000, dl.value.suggested_filename)
    page.fill("#name", "Hold Me"); page.press("#name", "Enter"); wait("document.querySelector('#saved').textContent==='Saved'"); state = J("JSON.stringify(__S.s)"); page.reload(); wait("window.__S&&__S.s.name==='Hold Me'&&document.querySelectorAll('.track').length>3")
    ok("everything is there after a reload", json.loads(J("JSON.stringify(__S.s)")) == json.loads(state))
    page.set_viewport_size(dict(width=390, height=844)); time.sleep(.5); ok("fits a phone width", J("document.documentElement.scrollWidth") <= 390); shot(page, "4-phone")
    ok("no page errors", not errors, errors[:4]); b.close()
print("\n%d checks passed" % done)
