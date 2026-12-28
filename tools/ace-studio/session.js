"use strict";
/* GHS Sessions page. Rules are in session-core.js; this file draws, plays, records and talks to studio.py. */
(() => {
  const C = Core, $ = (s) => document.querySelector(s), $$ = (s) => [...document.querySelectorAll(s)], el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text != null) e.textContent = text; return e; };
  const RATE = 48000, MY_SOUND = "Soulful melancholic male baritone vocal, deep low chest voice, sustained notes with a slight wavering vibrato, bent notes and subtle inflections, intimate introspective delivery. Psychedelic, dreamy, glitchy trip-hop with neo-soul, country and gospel rhythms, chopped slow-motion Houston feel, minimalist drumming, dark swampy mood, warm bass, vocal upfront with vintage radio distortion.";
  let S = C.blank("New song"), hist = C.history(), px = 9, pos = 0, picked = null, clipSel = null, unticked = new Set(), playing = null, recording = null, making = false, dirty = false, saveTimer = 0;
  const audio = new Map(), waiting = new Map(), shapes = new Map();
  const prefs = Object.assign({ late: 0, side: "auto", mic: "", click: true, grid: "bar" }, (() => { try { return JSON.parse(localStorage.ghsSession || "{}"); } catch (e) { return {}; } })());
  const keepPrefs = () => { try { localStorage.ghsSession = JSON.stringify(Object.assign({}, prefs, { last: S.id })); } catch (e) { /* private window */ } };

  /* ---------- server ---------- */
  async function call(path, body, extra) {
    const o = { headers: { "X-Studio": TOKEN } };
    if (body !== undefined) { o.method = "POST"; o.body = extra ? new Blob([JSON.stringify(body) + "\n", extra]) : JSON.stringify(body); }
    const r = await fetch(path, o), j = await r.json().catch(() => ({}));
    if (!r.ok) throw new Error(j.error || "The studio isn't answering. Is its Terminal window still open?");
    return j;
  }
  let toastTimer; function toast(text, bad) { const t = $("#toast"); t.textContent = text; t.className = bad ? "bad" : ""; t.hidden = false; clearTimeout(toastTimer); toastTimer = setTimeout(() => { t.hidden = true; }, bad ? 7000 : 3500); }
  const guard = (f) => async (...a) => { try { await f(...a); } catch (e) { console.error(e); toast(e.message, true); } };

  let ctx, master;
  function engine() { if (!ctx) { ctx = new AudioContext({ sampleRate: RATE, latencyHint: "interactive" }); master = ctx.createGain(); master.connect(ctx.destination); } if (ctx.state === "suspended") ctx.resume(); return ctx; }
  function load(src) {
    if (audio.has(src)) return Promise.resolve(audio.get(src));
    if (!waiting.has(src)) waiting.set(src, (async () => {
      const r = await fetch("audio?src=" + encodeURIComponent(src), { headers: { "X-Studio": TOKEN } });
      if (!r.ok) throw new Error((await r.json().catch(() => ({}))).error || "Couldn't load that audio.");
      const b = await new OfflineAudioContext(2, 1, RATE).decodeAudioData(await r.arrayBuffer());
      audio.set(src, b); waiting.delete(src); return b;
    })().catch((e) => { waiting.delete(src); throw e; }));
    return waiting.get(src);
  }
  const channels = (b) => Array.from({ length: b.numberOfChannels }, (_, i) => b.getChannelData(i));
  async function keep(chs, rate, name) { const buf = C.wav(chs, rate), r = await call("clip", { name }, buf); await load(r.src); return r; }

  /* ---------- changes ---------- */
  function change(f) { hist.mark(S); f(); touched(); draw(); replay(); }
  function touched() { dirty = true; $("#saved").textContent = "Saving"; clearTimeout(saveTimer); saveTimer = setTimeout(save, 900); }
  let saving = Promise.resolve(true);
  /** One save at a time, so an older one can never land on top of a newer one. Resolves true once safe. */
  function save() { return (saving = saving.then(saveNow, saveNow)); }
  async function saveNow() { if (!dirty) return true; dirty = false; try { await call("session/save", S); if (!dirty) $("#saved").textContent = "Saved"; keepPrefs(); return true; } catch (e) { dirty = true; $("#saved").textContent = "Not saved"; toast("Couldn't save: " + e.message, true); clearTimeout(saveTimer); saveTimer = setTimeout(save, 5000); return false; } }
  function swap(next) { if (!next || recording) return; S = next; clipSel = null; touched(); fill(); draw(); replay(); }
  async function openSession(data) {
    await stop(); if (!(await save())) throw new Error("This song isn't saved yet, so it stays open. Check that the studio's Terminal window is running."); S = data; hist = C.history(); pos = 0; picked = S.tracks[0] ? S.tracks[0].id : null; clipSel = null; unticked = new Set(); fill(); draw(); keepPrefs();
    const lost = []; await Promise.all([...new Set(S.tracks.flatMap((t) => t.clips.map((c) => c.src)))].map((s) => load(s).catch(() => lost.push(s))));
    if (lost.length) toast(lost.length + (lost.length > 1 ? " audio files are" : " audio file is") + " missing from this song.", true);
    $("#fit").click(); draw();
  }

  /* ---------- playing ---------- */
  function wire(context, out, tracks, all) {
    const nodes = new Map();
    for (const t of tracks) { const g = context.createGain(), p = context.createStereoPanner(); g.gain.value = all && !C.audible(S).includes(t) ? 0 : t.gain; p.pan.value = t.pan; g.connect(p); p.connect(out); nodes.set(t.id, g); }
    return nodes;
  }
  /** Schedules everything between two song times. zero = the context time of song time `from`. */
  function schedule(context, nodes, tracks, from, to, zero) {
    const made = [];
    for (const t of tracks) for (const q of C.windowed(C.heard(t), from, to)) {
      const b = audio.get(q.src); if (!b) continue;
      const n = context.createBufferSource(), g = context.createGain(), at = zero + q.start - from, end = at + q.dur;
      n.buffer = b; n.connect(g); g.connect(nodes.get(t.id));
      g.gain.setValueAtTime(0, at); g.gain.linearRampToValueAtTime(q.gain, at + Math.min(q.in, q.dur / 2)); g.gain.setValueAtTime(q.gain, Math.max(at + Math.min(q.in, q.dur / 2), end - q.out)); g.gain.linearRampToValueAtTime(0, end);
      n.start(at, q.offset, q.dur); made.push(n);
    }
    return made;
  }
  const looping = () => S.loop.on && S.loop.b - S.loop.a > 0.1;
  function play(from, delay, muteId, straight) {
    engine(); halt();
    const t0 = ctx.currentTime + (delay || 0.06), tracks = S.tracks.filter((t) => t.id !== muteId), nodes = wire(ctx, master, tracks, true);
    playing = { nodes, tracks, made: [], passes: [], muteId };
    const pass = (songFrom, at) => { const to = !straight && looping() && songFrom < S.loop.b ? S.loop.b : C.END; playing.passes.push({ from: songFrom, to, at }); playing.made.push(...schedule(ctx, nodes, tracks, songFrom, to, at)); };
    playing.pass = pass; pass(from, t0); $("#play").textContent = "Pause"; requestAnimationFrame(frame);
    return t0;
  }
  function halt() { if (!playing) return; for (const n of playing.made) { try { n.stop(); } catch (e) { /* already done */ } } const old = playing.nodes; playing = null; for (const g of old.values()) g.disconnect(); }
  function where() { if (!playing) return pos; const now = ctx.currentTime; let p = playing.passes[0]; for (const q of playing.passes) if (q.at <= now) p = q; return Math.min(p.to, p.from + Math.max(0, now - p.at)); }
  function stop() { if (recording) return finishRecording(); if (playing) { pos = where(); halt(); } $("#play").textContent = "Play"; showPos(); }
  function toggle() { if (playing || recording) stop(); else { if (pos >= C.length(S) - 0.05 && C.length(S)) pos = looping() ? S.loop.a : 0; play(looping() && (pos < S.loop.a || pos >= S.loop.b) ? S.loop.a : pos); } }
  function replay() { if (playing && !recording) { const p = where(); play(p, 0.03); } }
  function levels() { if (!playing) return; const on = C.audible(S); for (const t of playing.tracks) playing.nodes.get(t.id).gain.setTargetAtTime(on.includes(t) ? t.gain : 0, ctx.currentTime, 0.01); }
  function frame() {
    if (!playing) return;
    const last = playing.passes[playing.passes.length - 1];
    if (!recording && last.to < C.END && ctx.currentTime > last.at + last.to - last.from - 0.4) playing.pass(S.loop.a, last.at + last.to - last.from);
    pos = where(); showPos(true);
    if (!recording && last.to === C.END && pos > C.length(S) + 0.3) { stop(); pos = 0; showPos(); return; }
    requestAnimationFrame(frame);
  }
  function seek(t) { const was = !!playing; if (recording) return; pos = Math.max(0, t); if (was) play(pos, 0.03); showPos(); }
  function showPos(follow) {
    const x = HEAD() + pos * px, sc = $("#scroll"); $("#head").style.transform = "translateX(" + x + "px)";
    $("#clock").innerHTML = "<b>" + C.place(S, pos) + "</b> " + C.clock(pos);
    if (follow && (x > sc.scrollLeft + sc.clientWidth - 30 || x < sc.scrollLeft + HEAD())) sc.scrollLeft = x - HEAD() - 40;
  }

  async function bounce(tracks, from, to, asHeard, raw) {
    await Promise.all(tracks.flatMap((t) => t.clips.map((c) => load(c.src))));
    const o = new OfflineAudioContext(2, Math.ceil((to - from) * RATE), RATE), nodes = wire(o, o.destination, tracks, asHeard);
    schedule(o, nodes, tracks, from, to, 0);
    const chs = channels(await o.startRendering()); let top = 0; for (const c of chs) for (const v of c) if (Math.abs(v) > top) top = Math.abs(v);
    if (top > 0.98 && !raw) for (const c of chs) for (let i = 0; i < c.length; i++) c[i] *= 0.98 / top; // never clip the file
    return { chs, peak: top };
  }

  /* ---------- recording ---------- */
  async function mics() { const list = (await navigator.mediaDevices.enumerateDevices()).filter((d) => d.kind === "audioinput"), s = $("#mic"); s.replaceChildren(...list.map((d, i) => { const o = el("option", "", d.label || "Microphone " + (i + 1)); o.value = d.deviceId; return o; })); if (list.some((d) => d.deviceId === prefs.mic)) s.value = prefs.mic; }
  async function record() {
    if (recording) return finishRecording();
    engine();
    let stream;
    try { stream = await navigator.mediaDevices.getUserMedia({ audio: { deviceId: prefs.mic ? { ideal: prefs.mic } : undefined, channelCount: { ideal: 2 }, echoCancellation: false, noiseSuppression: false, autoGainControl: false } }); }
    catch (e) { throw new Error(e.name === "NotAllowedError" ? "The browser needs permission to use your microphone. Allow it in the address bar, then press Record." : "No microphone found. Check the Mic tab."); }
    mics();
    if (!ctx.captureReady) { await ctx.audioWorklet.addModule("session-worklet.js"); ctx.captureReady = true; }
    let t = S.tracks.find((q) => q.id === picked);
    if (!t || (t.clips.length && !t.voice)) t = S.tracks.find((q) => q.voice);
    hist.mark(S);
    if (!t) { t = C.addTrack(S, "My voice"); draw(); }
    t.voice = true; picked = t.id;
    const src = ctx.createMediaStreamSource(stream), cap = new AudioWorkletNode(ctx, "ghs-capture", { numberOfOutputs: 1, channelCount: 2, channelCountMode: "explicit" }), mute = ctx.createGain();
    mute.gain.value = 0; src.connect(cap); cap.connect(mute); mute.connect(ctx.destination);
    const from = looping() ? S.loop.a : pos, beat = C.beat(S), lead = beat * S.beats, blocks = [];
    cap.port.onmessage = (e) => blocks.push(e.data);
    const at = play(from, lead + 0.15, t.id, true), inputLate = stream.getAudioTracks()[0].getSettings().latency || 0;
    recording = { stream, src, cap, mute, blocks, at, from, track: t, late: (ctx.outputLatency || ctx.baseLatency || 0) + inputLate + prefs.late / 1000 };
    const tick = (time, high) => { const o = ctx.createOscillator(), g = ctx.createGain(); o.frequency.value = high ? 1500 : 1000; g.gain.setValueAtTime(0.25, time); g.gain.exponentialRampToValueAtTime(0.001, time + 0.05); o.connect(g); g.connect(ctx.destination); o.start(time); o.stop(time + 0.06); };
    for (let i = 0; i < S.beats; i++) { tick(at - lead + i * beat, !i); const n = i + 1; setTimeout(() => { if (recording) { $("#count").textContent = n; $("#count").hidden = false; } }, 150 + i * beat * 1000); }
    setTimeout(() => { $("#count").hidden = true; }, 150 + lead * 1000);
    if (prefs.click) recording.clicks = setInterval(() => { recording.next = recording.next || 0; while (at + recording.next * beat < ctx.currentTime + 0.5) { tick(at + recording.next * beat, recording.next % S.beats === 0); recording.next++; } }, 150);
    $("#rec").classList.add("on"); $("#rec").textContent = "Stop"; draw();
  }
  const finishRecording = guard(async () => {
    const r = recording; if (!r) return; recording = null; clearInterval(r.clicks); $("#count").hidden = true;
    pos = where(); halt(); $("#play").textContent = "Play"; $("#rec").classList.remove("on"); $("#rec").textContent = "Record";
    await new Promise((ok) => setTimeout(ok, 60)); r.src.disconnect(); r.stream.getTracks().forEach((q) => q.stop()); r.cap.port.onmessage = null;
    const first = Math.round((r.at + r.late) * ctx.sampleRate), nch = r.blocks.reduce((m, b) => Math.max(m, b.data.length), 0), last = r.blocks.length ? r.blocks[r.blocks.length - 1].frame + r.blocks[r.blocks.length - 1].data[0].length : 0, len = last - first;
    if (len < ctx.sampleRate * 0.4) { toast("That was stopped before the count-in finished, so nothing was kept."); draw(); return; }
    let chs = Array.from({ length: nch }, () => new Float32Array(len));
    for (const b of r.blocks) for (let c = 0; c < nch; c++) { const d = b.data[c] || b.data[0], o = b.frame - first; for (let i = Math.max(0, -o); i < d.length && o + i < len; i++) chs[c][o + i] = d[i]; }
    chs = C.pickInput(chs, prefs.side);
    let top = 0; for (const v of chs[0]) if (Math.abs(v) > top) top = Math.abs(v);
    const name = "Voice take " + (r.track.lanes.length + 1), song = S; let k;
    for (let n = 0; !k; n++) try { k = await keep(chs, ctx.sampleRate, name); } catch (e) {
      if (n < 2) { await new Promise((ok) => setTimeout(ok, 800)); continue; }
      give(chs, S.name + " - " + name, ctx.sampleRate); throw new Error("The studio couldn't store that take, so it went to your Downloads folder instead. Drag it back in once the studio is running.");
    }
    if (S !== song && S.id !== song.id) { toast("That take was kept, but another song is open."); return; }
    hist.mark(S); let t = S.tracks.find((q) => q.id === r.track.id); if (!t) { t = C.addTrack(S, "My voice"); t.voice = true; picked = t.id; }
    C.addTake(t, k.src, name, r.from, k.seconds); if (looping()) pos = S.loop.a; touched(); fill(); draw();
    toast(top < 0.01 ? "Recorded, but it's almost silent. Check the Mic tab." : top > 0.99 ? "Recorded, but it clipped. Turn the input down a little." : name + " recorded.", top < 0.01 || top > 0.99);
  });

  /* ---------- bringing audio in ---------- */
  function trackFor(name) { let t = S.tracks.find((q) => q.id === picked); if (!t) { t = C.addTrack(S, name); picked = t.id; } return t; }
  async function addSource(src, name, seconds, fresh) { await load(src); change(() => { let t; if (fresh || !picked) { t = C.addTrack(S, name.slice(0, 40)); picked = t.id; } else t = trackFor(name); clipSel = C.addTake(t, src, name, 0, seconds).id; }); if (S.tracks.length === 1 && S.tracks[0].clips.length === 1) $("#fit").click(); }
  const addFiles = guard(async (files) => {
    for (const f of files) {
      toast("Adding " + f.name);
      let b; try { b = await new OfflineAudioContext(2, 1, RATE).decodeAudioData(await f.arrayBuffer()); } catch (e) { throw new Error("Couldn't read " + f.name + ". Try a WAV, MP3 or M4A."); }
      const name = f.name.replace(/\.[^.]+$/, ""), k = await keep(channels(b).slice(0, 2), RATE, name); await addSource(k.src, name, k.seconds, true);
    }
    toast("Added on " + (files.length > 1 ? "new tracks." : "a new track."));
  });
  let preview; const library = guard(async () => {
    const { takes } = await call("library"), box = $("#lib"); box.replaceChildren(...takes.map((q) => {
      const row = el("div", "item"), listen = el("button", "", "Play"), info = el("div"), add = el("button", "", "Add");
      info.append(el("b", "", q.name), el("div", "small dim", C.clock(q.seconds)));
      listen.onclick = guard(async () => { const mine = preview && preview.b === listen; if (preview) { preview.n.stop(); preview.b.textContent = "Play"; preview = null; } if (mine) return; stop(); engine(); const n = ctx.createBufferSource(); n.buffer = await load(q.src); n.connect(master); n.start(); preview = { n, b: listen }; listen.textContent = "Stop"; n.onended = () => { listen.textContent = "Play"; if (preview && preview.n === n) preview = null; }; });
      add.onclick = guard(async () => { add.disabled = true; try { await addSource(q.src, q.name, q.seconds); toast("Added to " + S.tracks.find((t) => t.id === picked).name + ". Drag across a take to hear it there."); } finally { add.disabled = false; } });
      row.append(listen, info, add); return row;
    })); if (!takes.length) box.append(el("p", "dim", "No finished takes yet."));
  });

  /* ---------- making takes ---------- */
  const say = (t, bad) => { $("#say").textContent = t; $("#say").className = "small" + (bad ? " bad" : ""); };
  /** The server frees its slot a moment after a take is ready, so give the next one a few tries. */
  async function submit(req, body) { for (let n = 0; ; n++) { try { return await call("create", req, body); } catch (e) { if (n > 4 || !/already running/.test(e.message)) throw e; await new Promise((ok) => setTimeout(ok, 700)); } } }
  async function make() {
    if (making) return;
    const p = C.plan(S, S.tracks.filter((t) => !unticked.has(t.id)).map((t) => t.id)); if (p.error) { say(p.error, true); return; }
    making = true; $("#make").disabled = true; const count = Number(S.make.takes) || 1, sid = S.id;
    try {
      await call("health").catch(() => { throw new Error("ACE-Step isn't running. Start its server, then try again."); });
      let body; if (p.request.mode !== "text2music") { say("Preparing what ACE-Step will hear"); const b = await bounce(p.tracks, p.from, p.to); if (b.peak < 0.002) throw new Error("The part you picked is silent."); body = C.wav(b.chs, RATE); }
      for (let i = 0; i < count; i++) {
        const label = count > 1 ? "Take " + (i + 1) + " of " + count + ". " : "", req = Object.assign({}, p.request); if (req.seed !== "" && i) req.seed = Number(req.seed) + i;
        req.title = S.name + " - " + p.land; const { id } = await submit(req, body || new Blob([])), t0 = Date.now(); let j;
        for (;;) { await new Promise((ok) => setTimeout(ok, 1500)); j = (await call("jobs")).jobs.find((q) => q.id === id); say(label + (j ? j.msg : "Working") + " " + Math.round((Date.now() - t0) / 1000) + "s"); if (j && ["ready", "failed", "paused"].includes(j.stage)) break; }
        if (j.stage !== "ready") throw new Error(j.msg);
        const src = "render:" + id + ".wav", b = await load(src); if (S.id !== sid) { toast("Your take is in the Library."); return; }
        change(() => {
          let t = S.tracks.find((q) => q.land === p.land) || C.addTrack(S, p.land); t.land = p.land; picked = t.id; const name = p.land + " " + (t.lanes.length + 1);
          if (p.keep) { clipSel = C.addTake(t, src, name, p.keep[0], Math.min(b.duration, p.keep[1]) - p.keep[0], p.keep[0]).id; for (const q of p.tracks) if (q !== t) cover(q, p.keep[0], p.keep[1]); }
          else { clipSel = C.addTake(t, src, name, p.from, b.duration).id; unticked.add(t.id); if (S.make.mode !== "new") for (const q of p.tracks) if (q !== t) q.mute = true; }
        });
      }
      say(p.keep ? "Done. The new part plays instead of the old one there. Undo brings it back." : "Done. The tracks it listened to are muted so you hear the new one. Unmute any you want back."); library();
    } catch (e) { say(e.message, true); } finally { making = false; $("#make").disabled = false; }
  }
  /** Silences a track between two times without deleting anything: an empty take is chosen there. */
  function cover(t, a, b) { let l = t.lanes.indexOf("(silence)"); if (l < 0) l = t.lanes.push("(silence)") - 1; C.choose(t, a, b, l); }

  /* ---------- drawing ---------- */
  const HEAD = () => parseFloat(getComputedStyle(document.documentElement).getPropertyValue("--head")), span = () => Math.max(C.length(S) + C.bar(S) * 8, ($("#scroll").clientWidth - HEAD()) / px, S.loop.b);
  function wave(c, w, h, color) {
    const cv = el("canvas"), b = audio.get(c.src); cv.width = Math.min(3000, Math.max(8, Math.round(w * devicePixelRatio))); cv.height = Math.round(h * devicePixelRatio); if (!b) return cv;
    if (!shapes.has(c.src)) shapes.set(c.src, C.peaks(b.getChannelData(0), Math.min(12000, Math.ceil(b.duration * 60))));
    const p = shapes.get(c.src), k = p.length / b.duration, g = cv.getContext("2d"), step = 2; g.fillStyle = color;
    for (let x = 0; x < cv.width; x += step) { const i0 = Math.floor((c.offset + x / cv.width * c.dur) * k), i1 = Math.max(i0 + 1, Math.floor((c.offset + (x + step) / cv.width * c.dur) * k)); let v = 0; for (let i = i0; i < i1 && i < p.length; i++) if (p[i] > v) v = p[i]; v = Math.max(1, Math.sqrt(v * c.gain) * cv.height * 0.44); g.fillRect(x, cv.height / 2 - v, step - 0.6, v * 2); }
    return cv;
  }
  function draw() {
    const w = span() * px, box = $("#tracks"); $("#empty").hidden = S.tracks.length > 0; $("#lanes").style.width = HEAD() + w + "px"; rule(w);
    box.replaceChildren(...S.tracks.map((t) => {
      const row = el("div", "track" + (t.id === picked ? " pick" : "")), head = el("div", "head"), body = el("div", "body"), main = el("div", "main"); row.style.setProperty("--c", t.color); body.style.width = w + "px"; row.dataset.id = t.id;
      const nm = el("input"); nm.type = "text"; nm.value = t.name; nm.setAttribute("aria-label", "Track name"); nm.onchange = () => change(() => { t.name = nm.value || "Track"; });
      const r = el("div", "row"), m = el("button", "m" + (t.mute ? " on" : ""), "M"), s = el("button", "s" + (t.solo ? " on" : ""), "S"), vol = el("input", "vol"); m.title = "Mute"; s.title = "Solo"; m.setAttribute("aria-pressed", t.mute); s.setAttribute("aria-pressed", t.solo);
      m.onclick = () => { hist.mark(S); t.mute = !t.mute; touched(); levels(); draw(); }; s.onclick = () => { hist.mark(S); t.solo = !t.solo; touched(); levels(); draw(); };
      Object.assign(vol, { type: "range", min: 0, max: 1.25, step: 0.01, value: t.gain, title: "Volume" }); vol.setAttribute("aria-label", t.name + " volume"); vol.onpointerdown = () => hist.mark(S); vol.oninput = () => { t.gain = Number(vol.value); levels(); touched(); };
      r.append(m, s, vol); head.append(nm, r);
      const real = t.lanes.filter((l) => l !== "(silence)").length; if (real > 1) { main.style.height = "100px"; const o = el("button", "tg" + (t.open ? " on" : ""), (t.open ? "Hide " : "Show ") + real + " takes"); o.style.minHeight = "26px"; o.onclick = () => { t.open = !t.open; touched(); draw(); }; head.append(o); }
      head.addEventListener("pointerdown", () => { if (picked !== t.id) { picked = t.id; $$(".track").forEach((q) => q.classList.toggle("pick", q.dataset.id === t.id)); foot(); } });
      const heard = C.heard(t);
      for (const q of heard) main.append(block(t, q, heard, 66)); body.append(main);
      if (t.open && real > 1) t.lanes.forEach((name, i) => { if (name === "(silence)") return; body.append(lane(t, name, i, w)); const tag = label(t, name, i); tag.style.top = body.querySelectorAll(".lane").length * 52 + 48 + "px"; head.append(tag); });
      row.append(head, body); return row;
    }));
    $("#head").style.height = $("#sel").style.height = ""; const sel = $("#sel"), on = S.loop.b - S.loop.a > 0.02; sel.hidden = !on; if (on) { sel.style.left = HEAD() + S.loop.a * px + "px"; sel.style.width = (S.loop.b - S.loop.a) * px + "px"; sel.classList.toggle("off", !S.loop.on && S.make.mode !== "redo"); }
    $("#loop").classList.toggle("on", S.loop.on); $("#loop").setAttribute("aria-pressed", S.loop.on); listenList(); foot(); showPos();
  }
  function block(t, q, heard, h) {
    const d = el("div", "clip" + (q.clip === clipSel ? " on" : "")), w = q.dur * px; d.style.left = q.start * px + "px"; d.style.width = Math.max(3, w) + "px"; d.dataset.clip = q.clip; d.append(wave(q, w, h, t.color), el("p", "", q.name));
    const c = t.clips.find((k) => k.id === q.clip), only = heard.filter((k) => k.clip === q.clip).length === 1 && Math.abs(q.dur - c.dur) < 0.02;
    if (only) { d.append(el("i"), el("i")); }
    d.addEventListener("pointerdown", (e) => { if (e.button) return; e.stopPropagation(); clipSel = q.clip; picked = t.id; const edge = e.target.tagName === "I" ? (e.target.previousElementSibling.tagName === "I" ? "right" : "left") : null; $$(".clip.on").forEach((k) => k.classList.remove("on")); d.classList.add("on"); foot(); if (!only || recording) return; dragClip(e, d, t, c, edge); });
    return d;
  }
  function dragClip(e, d, t, c, edge) {
    const x0 = e.clientX, was = C.copy(c), before = JSON.stringify(S), total = audio.get(c.src) ? audio.get(c.src).duration : c.offset + c.dur; let moved = false; d.setPointerCapture(e.pointerId);
    d.onpointermove = (m) => { const dt = (m.clientX - x0) / px; if (!moved && Math.abs(m.clientX - x0) < 4) return; moved = true; Object.assign(c, was); const g = m.altKey ? "off" : prefs.grid;
      if (edge) C.trim(c, edge, C.snap(S, (edge === "left" ? was.start : was.start + was.dur) + dt, g), total); else c.start = C.snap(S, was.start + dt, g); d.style.left = c.start * px + "px"; d.style.width = c.dur * px + "px"; };
    d.onpointerup = d.onpointercancel = () => { d.onpointermove = d.onpointerup = d.onpointercancel = null; if (!moved) return; const after = C.copy(c); S = JSON.parse(before); change(() => { const f = C.find(S, c.id); Object.assign(f.clip, after); C.moved(f.track, f.clip, was); }); };
  }
  function label(t, name, i) {
    const tag = el("div", "tag"), all = el("button", "", "All"), del = el("button", "", "\u00d7"), nm = el("span", "", name); nm.title = name; all.title = "Use all of " + name; del.title = "Delete " + name; del.setAttribute("aria-label", del.title); all.setAttribute("aria-label", all.title);
    all.onclick = () => change(() => { const c = t.clips.filter((k) => k.lane === i); C.choose(t, Math.min(...c.map((k) => k.start)), Math.max(...c.map((k) => k.start + k.dur)), i); }); del.onclick = () => change(() => C.dropLane(t, i)); tag.append(nm, all, del); return tag;
  }
  function lane(t, name, i, w) {
    const l = el("div", "lane"); l.dataset.lane = i;
    for (const c of t.clips.filter((k) => k.lane === i)) { const d = el("div", "clip"); d.style.left = c.start * px + "px"; d.style.width = c.dur * px + "px"; d.append(wave(c, c.dur * px, 40, t.color)); l.append(d); }
    for (const r of C.heard(t).filter((k) => k.lane === i)) { const b = el("div", "heardbit"); b.style.left = r.start * px + "px"; b.style.width = r.dur * px + "px"; l.append(b); }
    l.addEventListener("pointerdown", (e) => { if (e.button || recording) return; const left = l.getBoundingClientRect().left, at = (m) => Math.max(0, (m.clientX - left) / px), a0 = at(e), sw = el("div", "swipe"); l.append(sw); l.setPointerCapture(e.pointerId); let a = a0, b = a0;
      const move = (m) => { const g = m.altKey ? "off" : prefs.grid, x = at(m), lo = Math.min(a0, x), hi = Math.max(a0, x), u = g === "bar" ? C.bar(S) : g === "beat" ? C.beat(S) : g === "sixteenth" ? C.beat(S) / 4 : 0; a = u ? Math.floor(lo / u + 0.2) * u : lo; b = u ? Math.ceil(hi / u - 0.2) * u : hi; sw.style.left = a * px + "px"; sw.style.width = (b - a) * px + "px"; }; move(e);
      l.onpointermove = move; l.onpointerup = l.onpointercancel = (m) => { l.onpointermove = l.onpointerup = l.onpointercancel = null; sw.remove(); if (m.type === "pointerup" && b > a) change(() => C.choose(t, a, b, i)); }; });
    return l;
  }
  function rule(w) {
    const r = $("#rule"), cv = r.firstElementChild, dpr = Math.min(devicePixelRatio, 16000 / w); r.style.width = w + "px"; cv.style.width = w + "px"; cv.style.height = "33px"; cv.width = w * dpr; cv.height = 33 * dpr; const g = cv.getContext("2d"); g.scale(dpr, dpr); g.font = "12px system-ui"; const bw = C.bar(S) * px, every = Math.max(1, Math.pow(2, Math.ceil(Math.log2(38 / bw))));
    for (let i = 0; i * bw < w; i++) { const big = i % every === 0; g.fillStyle = big ? "#7d8c95" : "#36424a"; g.fillRect(i * bw, big ? 16 : 25, 1, 20); if (big) { g.fillStyle = "#c3ced4"; g.fillText(i + 1, i * bw + 5, 14); } if (bw > 60) for (let k = 1; k < S.beats; k++) { g.fillStyle = "#36424a"; g.fillRect(i * bw + k * bw / S.beats, 28, 1, 6); } }
  }
  $("#rule").addEventListener("pointerdown", (e) => { const r = $("#rule"), left = r.getBoundingClientRect().left, at = (m) => Math.max(0, (m.clientX - left) / px), a0 = at(e); let moved = false, before = C.copy(S.loop); r.setPointerCapture(e.pointerId);
    r.onpointermove = (m) => { if (!moved && Math.abs(at(m) - a0) * px < 5) return; if (!moved) { hist.mark(S); moved = true; } const g = m.altKey ? "off" : prefs.grid; S.loop.a = C.snap(S, Math.min(a0, at(m)), g); S.loop.b = C.snap(S, Math.max(a0, at(m)), g); const s = $("#sel"); s.hidden = false; s.classList.remove("off"); s.style.left = HEAD() + S.loop.a * px + "px"; s.style.width = (S.loop.b - S.loop.a) * px + "px"; };
    r.onpointerup = r.onpointercancel = (m) => { r.onpointermove = r.onpointerup = r.onpointercancel = null; if (m.type !== "pointerup") { S.loop = before; draw(); return; } if (moved) { S.loop.on = S.make.mode !== "redo" && S.loop.b > S.loop.a; touched(); draw(); replay(); } else { if (S.loop.b > S.loop.a && (a0 < S.loop.a || a0 > S.loop.b)) { S.loop = { on: false, a: 0, b: 0 }; touched(); } seek(C.snap(S, a0, e.altKey ? "off" : prefs.grid)); draw(); } }; });
  $("#tracks").addEventListener("pointerdown", (e) => { const m = e.target.closest(".main"); if (!m || e.target.closest(".clip")) return; picked = m.closest(".track").dataset.id; clipSel = null; seek(C.snap(S, (e.clientX - m.getBoundingClientRect().left) / px, prefs.grid)); draw(); });

  function foot() {
    const f = $("#foot"), hit = clipSel && C.find(S, clipSel), t = S.tracks.find((q) => q.id === picked), b = (text, fn, title) => { const x = el("button", "", text); if (title) x.title = title; x.onclick = fn; return x; };
    if (hit) { const c = hit.clip, st = el("input"), g = el("input"); Object.assign(st, { type: "number", step: 0.25, min: 1, value: +(c.start / C.bar(S) + 1).toFixed(3) }); st.setAttribute("aria-label", "Starts at bar"); st.onchange = () => change(() => { const was = C.copy(c); c.start = Math.max(0, (Number(st.value) - 1) * C.bar(S)); C.moved(hit.track, c, was); });
      Object.assign(g, { type: "range", min: 0, max: 2, step: 0.01, value: c.gain }); g.setAttribute("aria-label", "Clip volume"); g.onchange = () => change(() => { c.gain = Number(g.value); });
      f.replaceChildren(el("b", "", c.name), el("span", "dim small", "Bar"), st, el("span", "dim small", "Volume"), g, b("Split here", splitHere, "S"), b("Copy to end", () => change(() => { const n = Object.assign(C.copy(c), { id: C.uid("c"), start: c.start + c.dur }); hit.track.clips.push(n); C.choose(hit.track, n.start, n.start + n.dur, n.lane); clipSel = n.id; })), b("Remove", removeClip, "Delete"), b("Use as my voice", guard(useVoice), "Saves up to 30 seconds of this clip as the voice ACE-Step copies"));
    } else if (t) f.replaceChildren(el("b", "", t.name), b("Delete track", () => change(() => { S.tracks = S.tracks.filter((q) => q !== t); picked = S.tracks[0] ? S.tracks[0].id : null; })), el("span", "dim small", t.lanes.length > 1 ? "Drag across a take to use that part. Hold Option to ignore the grid." : "Library takes you add will go on this track."));
    else f.replaceChildren();
    const add = b("New track", () => change(() => { picked = C.addTrack(S).id; clipSel = null; })); add.style.marginLeft = "auto"; f.append(add);
  }
  function splitHere() { const f = clipSel && C.find(S, clipSel), p = where(); if (!f || p <= f.clip.start || p >= f.clip.start + f.clip.dur) { toast("Put the playhead inside the clip first."); return; } change(() => { C.split(S, clipSel, p); }); }
  function removeClip() { if (clipSel) { const id = clipSel; clipSel = null; change(() => C.remove(S, id)); } }
  async function useVoice() { const c = C.find(S, clipSel).clip, b = await load(c.src), chs = channels(b); // the loudest 30 seconds: where you're really singing
    const want = Math.min(30, c.dur), n = Math.floor(want * b.sampleRate), from = Math.floor(c.offset * b.sampleRate), end = Math.min(b.length, Math.floor((c.offset + c.dur) * b.sampleRate)), hop = b.sampleRate; if (want < 5) throw new Error("Use a clip with at least 5 seconds of singing."); let best = from, e0 = -1; for (let s = from; s + n <= end + 1; s += hop) { let e = 0; for (let i = s; i < s + n; i += 97) e += Math.abs(chs[0][i] || 0); if (e > e0) { e0 = e; best = s; } }
    const r = await call("voice", { name: S.name + " voice" }, C.wav(chs.map((q) => q.slice(best, best + n)), b.sampleRate)); await lists(); S.make.voice = r.voice; touched(); fill(); toast("Saved as \"" + r.voice + "\" and chosen in Make."); }
  function listenList() { const box = $("#listen div"); box.replaceChildren(...S.tracks.filter((t) => t.clips.length).map((t) => { const l = el("label"), i = el("input"); i.type = "checkbox"; i.checked = !unticked.has(t.id); i.onchange = () => { if (i.checked) unticked.delete(t.id); else unticked.add(t.id); }; l.append(i, el("span", "", t.name)); return l; })); if (!box.children.length) box.append(el("span", "dim small", "Add or record something first.")); }

  /* ---------- controls ---------- */
  function fill() {
    $("#name").value = S.name; $("#bpm").value = S.bpm; $("#key").value = S.key; $("#grid").value = prefs.grid; const m = S.make; for (const k of ["style", "lyrics", "closeness", "addonScale", "takes", "seed", "addon", "voice"]) $("#" + k).value = m[k];
    $$("#modes button").forEach((b) => { b.classList.toggle("on", b.dataset.mode === m.mode); b.setAttribute("aria-pressed", b.dataset.mode === m.mode); }); $("#closeOut").textContent = m.closeness + "%"; $("#scaleOut").textContent = m.addonScale + "%"; $("#scaleBox").hidden = !m.addon;
    $("#listen").hidden = m.mode === "new"; $("#closeBox").hidden = m.mode === "new" || m.mode === "redo"; $("#wordsBox").hidden = m.mode === "backing"; $("#voiceBox").hidden = m.mode === "backing" || m.mode === "new"; $("#late").value = prefs.late; $("#lateOut").textContent = prefs.late + " ms"; $("#side").value = prefs.side; $("#click").checked = prefs.click;
  }
  async function lists() { const [a, s] = await Promise.all([call("addons"), call("sessions")]); const put = (id, items) => { const x = $(id), v = S.make[id.slice(1)]; x.replaceChildren(...["", ...items].map((n) => { const o = el("option", "", n || "None"); o.value = n; return o; })); x.value = items.includes(v) ? v : ""; }; put("#addon", a.addons); put("#voice", s.voices); return s.sessions; }
  $$("#modes button").forEach((b) => { b.onclick = () => { S.make.mode = b.dataset.mode; S.make.closeness = b.dataset.mode === "sing" ? 80 : 60; if (b.dataset.mode === "redo") { S.loop.on = false; const on = C.audible(S); unticked = new Set(S.tracks.filter((t) => !on.includes(t) || t.voice).map((t) => t.id)); } touched(); fill(); draw(); }; });
  for (const k of ["style", "lyrics", "closeness", "addonScale", "takes", "seed", "addon", "voice"]) $("#" + k).addEventListener("input", (e) => { S.make[k] = e.target.type === "range" ? Number(e.target.value) : e.target.value; if (k === "closeness" || k === "addonScale" || k === "addon") fill(); touched(); });
  $("#mine").onclick = () => { S.make.style = MY_SOUND; touched(); fill(); }; $("#make").onclick = make;
  $("#name").onchange = (e) => change(() => { S.name = e.target.value.trim() || "Untitled"; }); $("#key").onchange = (e) => change(() => { S.key = e.target.value.trim(); }); $("#bpm").onchange = (e) => { const v = Number(e.target.value); if (v >= 30 && v <= 300) { change(() => C.retempo(S, v)); if (C.length(S)) toast("Clips moved to the new bars. The audio itself keeps its speed."); } else fill(); };
  $("#grid").onchange = (e) => { prefs.grid = e.target.value; keepPrefs(); }; $("#mic").onchange = (e) => { prefs.mic = e.target.value; keepPrefs(); }; $("#side").onchange = (e) => { prefs.side = e.target.value; keepPrefs(); }; $("#late").oninput = (e) => { prefs.late = Number(e.target.value); $("#lateOut").textContent = prefs.late + " ms"; keepPrefs(); }; $("#click").onchange = (e) => { prefs.click = e.target.checked; keepPrefs(); };
  $("#play").onclick = toggle; $("#start").onclick = () => seek(0); $("#rec").onclick = guard(record); $("#loop").onclick = () => { if (!(S.loop.b > S.loop.a)) { toast("Drag on the ruler to pick the part to repeat."); return; } S.loop.on = !S.loop.on; touched(); draw(); replay(); }; $("#undo").onclick = () => swap(hist.undo(S)); $("#redo").onclick = () => swap(hist.redo(S));
  const zoom = (k) => { const sc = $("#scroll"), mid = where(), x = HEAD() + mid * px - sc.scrollLeft; px = C.clamp(px * k, 1.5, 160); draw(); sc.scrollLeft = HEAD() + mid * px - x; }; $("#zoomIn").onclick = () => zoom(1.5); $("#zoomOut").onclick = () => zoom(1 / 1.5); $("#fit").onclick = () => { px = C.clamp(($("#scroll").clientWidth - HEAD() - 20) / Math.max(C.length(S), 8), 1.5, 160); draw(); $("#scroll").scrollLeft = 0; };
  $$(".tabs button").forEach((b) => { b.onclick = () => { $$(".tabs button").forEach((q) => q.classList.toggle("on", q === b)); for (const n of ["make", "library", "setup"]) $("#tab-" + n).hidden = n !== b.dataset.tab; if (b.dataset.tab === "library") library(); if (b.dataset.tab === "setup") mics().catch(() => {}); }; });
  $("#addFile").onclick = $("#emptyAdd").onclick = () => $("#file").click(); $("#file").onchange = (e) => { addFiles([...e.target.files]); e.target.value = ""; };
  let over = 0; addEventListener("dragenter", (e) => { if ([...e.dataTransfer.types].includes("Files")) { over++; $("#drop").hidden = false; } }); addEventListener("dragleave", () => { if (--over <= 0) { over = 0; $("#drop").hidden = true; } }); addEventListener("dragover", (e) => e.preventDefault()); addEventListener("drop", (e) => { e.preventDefault(); over = 0; $("#drop").hidden = true; if (e.dataTransfer.files.length) addFiles([...e.dataTransfer.files]); });
  $("#open").onclick = guard(async () => { const list = await lists(); $("#songList").replaceChildren(...list.map((s) => { const r = el("div", "item"), o = el("button", "", "Open"); r.append(el("span"), el("b", "", s.name + (s.id === S.id ? " (open now)" : "")), o); o.onclick = guard(async () => { $("#songs").close(); await openSession(await call("session/" + s.id)); }); return r; })); if (!list.length) $("#songList").append(el("p", "dim", "Nothing saved yet.")); $("#songs").showModal(); });
  $("#newSong").onclick = guard(async () => { $("#songs").close(); const keepMake = S.make, bpm = S.bpm; const n = C.blank("New song"); n.bpm = bpm; n.make = Object.assign(C.copy(keepMake), { lyrics: "" }); await openSession(n); }); $("#closeSongs").onclick = () => $("#songs").close(); $("#closeOutBox").onclick = () => $("#out").close();
  $("#export").onclick = () => { if (!C.length(S)) { toast("There's nothing to export yet."); return; } $("[data-out=part]").disabled = !(S.loop.b - S.loop.a > 0.1); $("#out").showModal(); };
  const give = (chs, name, rate) => { const a = el("a"), u = URL.createObjectURL(new Blob([C.wav(chs, rate || RATE)], { type: "audio/wav" })); a.href = u; a.download = name.replace(/[^\w .()-]/g, "") + ".wav"; document.body.append(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(u), 60000); };
  $$("[data-out]").forEach((b) => { b.onclick = guard(async () => { $("#out").close(); toast("Exporting"); const tag = S.name + " - " + S.bpm + " BPM"; if (b.dataset.out === "stems") {
    const list = S.tracks.filter((q) => q.clips.length), end = C.length(S), made = []; let top = 0; for (const t of list) { const m = await bounce([t], 0, end, false, true); top = Math.max(top, m.peak); made.push(m); }
    const k = Math.min(1, 0.98 / top); for (let i = 0; i < made.length; i++) { for (const c of made[i].chs) for (let x = 0; x < c.length; x++) c[x] *= k; give(made[i].chs, tag + " - " + (i + 1) + " " + list[i].name); await new Promise((ok) => setTimeout(ok, 400)); } // one level change for all, so they still add up to the mix
  } else if (b.dataset.out === "part") give((await bounce(C.audible(S), S.loop.a, S.loop.b)).chs, tag + " - part"); else give((await bounce(C.audible(S), 0, C.length(S))).chs, tag); toast("Exported to your Downloads folder."); }); });
  addEventListener("keydown", (e) => { const tag = document.activeElement.tagName, typing = /INPUT|TEXTAREA|SELECT/.test(tag) && document.activeElement.type !== "range" && document.activeElement.type !== "checkbox"; if (typing || document.querySelector("dialog[open]")) return; const k = e.key.toLowerCase(), cmd = e.metaKey || e.ctrlKey;
    if (cmd && k === "z") { e.preventDefault(); swap(e.shiftKey ? hist.redo(S) : hist.undo(S)); } else if (cmd) return; else if (k === " ") { e.preventDefault(); if (document.activeElement !== document.body) document.activeElement.blur(); toggle(); } else if (k === "r") guard(record)(); else if (k === "s") splitHere(); else if (k === "l") $("#loop").click(); else if (k === "enter" && tag !== "BUTTON") seek(0); else if (k === "delete" || k === "backspace") removeClip(); });
  addEventListener("resize", () => draw()); addEventListener("beforeunload", (e) => { if (recording || dirty) { save(); e.preventDefault(); } });
  const pulse = async () => { try { await call("health"); $("#server").textContent = "ACE-Step is running."; } catch (e) { $("#server").textContent = "ACE-Step isn't running. You can still record, edit and export."; } };
  guard(async () => { fill(); draw(); pulse(); setInterval(() => { if (!document.hidden && !making) pulse(); }, 15000); const list = await lists(), last = list.find((s) => s.id === prefs.last) || list[0]; if (last) await openSession(await call("session/" + last.id)); else $("#saved").textContent = ""; })();
  window.__S = { get s() { return S; }, where, bounce, C, get playing() { return playing; }, get rec() { return recording; }, audio, get px() { return px; } };
})();
