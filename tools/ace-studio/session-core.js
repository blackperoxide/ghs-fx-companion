"use strict";
/* GHS Sessions - the rules behind the timeline, with no page in them (test-session.cjs).
   A track holds clips on one or more take lanes. `comp` says which lane is heard when:
   a list of {a, b, lane} in seconds that covers the whole song with no gaps. */
(function (root, make) {
  if (typeof module === "object" && module.exports) module.exports = make();
  else root.Core = make();
})(typeof self !== "undefined" ? self : this, function () {
  const END = 1e6, JOIN = 0.012, EDGE = 0.004, COLORS = ["#7fe3c4", "#f2b866", "#9db7ff", "#ef8fa8", "#c9e06f", "#c79bf2", "#6fd0ea", "#f09a6a"];
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v)), copy = (o) => JSON.parse(JSON.stringify(o));
  let n = 0;
  const uid = (p) => p + Date.now().toString(36) + (n++).toString(36);

  function blank(name) {
    return { version: 1, id: uid("s"), name: name || "Untitled", bpm: 74, key: "", beats: 4, loop: { on: false, a: 0, b: 0 }, tracks: [],
      make: { mode: "backing", style: "", lyrics: "", closeness: 60, addon: "", addonScale: 70, voice: "", takes: 1, seed: "" } };
  }
  const beat = (s) => 60 / s.bpm, bar = (s) => beat(s) * s.beats;
  function snap(s, t, grid) { const g = grid === "bar" ? bar(s) : grid === "beat" ? beat(s) : grid === "sixteenth" ? beat(s) / 4 : 0; return Math.max(0, g ? Math.round(t / g) * g : t); }
  function place(s, t) { const b = Math.floor(t / bar(s) + 1e-6), r = t - b * bar(s); return (b + 1) + "." + (Math.floor(r / beat(s) + 1e-6) + 1); }
  function clock(t) { return Math.floor(t / 60) + ":" + String(Math.floor(t % 60)).padStart(2, "0") + "." + Math.floor(t * 10 % 10); }

  function addTrack(s, name) {
    const t = { id: uid("t"), name: name || "Track " + (s.tracks.length + 1), color: COLORS[s.tracks.length % COLORS.length], gain: 0.8, pan: 0, mute: false, solo: false, open: false,
      lanes: [], clips: [], comp: [{ a: 0, b: END, lane: 0 }] };
    s.tracks.push(t);
    return t;
  }
  /** Puts audio on a new take lane and makes it the one you hear for its length. */
  function addTake(t, src, name, start, dur, offset) {
    const lane = t.lanes.length;
    t.lanes.push(name);
    const c = { id: uid("c"), src, name, start, offset: offset || 0, dur, gain: 1, lane };
    t.clips.push(c);
    if (lane) { choose(t, start, start + dur, lane); t.open = true; }
    return c;
  }
  /** Hear `lane` between a and b. This is how two takes become one. */
  function choose(t, a, b, lane) {
    if (!(b > a)) return;
    const out = [];
    for (const r of t.comp) {
      if (r.b <= a || r.a >= b) { out.push(r); continue; }
      if (r.a < a) out.push({ a: r.a, b: a, lane: r.lane });
      if (r.b > b) out.push({ a: b, b: r.b, lane: r.lane });
    }
    out.push({ a, b, lane });
    out.sort((x, y) => x.a - y.a);
    t.comp = out.reduce((l, r) => { const p = l[l.length - 1]; if (p && p.lane === r.lane && Math.abs(p.b - r.a) < 1e-6) p.b = r.b; else l.push(Object.assign({}, r)); return l; }, []);
  }
  function dropLane(t, lane) {
    t.clips = t.clips.filter((c) => c.lane !== lane).map((c) => Object.assign(c, { lane: c.lane > lane ? c.lane - 1 : c.lane }));
    t.lanes.splice(lane, 1);
    const old = t.comp;
    t.comp = [{ a: 0, b: END, lane: 0 }];
    for (const r of old) if (r.lane !== lane) choose(t, r.a, r.b, r.lane > lane ? r.lane - 1 : r.lane);
  }

  /** What actually sounds on a track: [{src, name, lane, clip, start, offset, dur, gain, in, out}], joins crossfaded. */
  function heard(t) {
    const out = [];
    for (const c of t.clips) for (const r of t.comp) {
      if (r.lane !== c.lane) continue;
      const a = Math.max(c.start, r.a), b = Math.min(c.start + c.dur, r.b);
      if (b - a < 0.002) continue;
      // At a switch between takes both sides run on a little and cross over, so there is no click or hole.
      const early = a > c.start + 1e-6 ? Math.min(JOIN / 2, a - c.start) : 0, late = b < c.start + c.dur - 1e-6 ? Math.min(JOIN / 2, c.start + c.dur - b) : 0;
      out.push({ src: c.src, name: c.name, lane: c.lane, clip: c.id, start: a - early, offset: c.offset + a - early - c.start, dur: b - a + early + late, gain: c.gain,
        in: early ? early * 2 : EDGE, out: late ? late * 2 : EDGE });
    }
    return out.sort((x, y) => x.start - y.start);
  }
  /** The part of those between from and to. */
  function windowed(list, from, to) {
    return list.filter((q) => q.start < to && q.start + q.dur > from).map((q) => {
      const cut = Math.max(0, from - q.start), end = Math.min(to, q.start + q.dur);
      return Object.assign({}, q, { start: q.start + cut, offset: q.offset + cut, dur: end - q.start - cut, in: cut ? EDGE : q.in, out: end < q.start + q.dur ? EDGE : q.out });
    }).filter((q) => q.dur > 0.001);
  }
  const audible = (s) => { const solo = s.tracks.some((t) => t.solo); return s.tracks.filter((t) => solo ? t.solo : !t.mute); };
  const length = (s) => Math.max(0, ...s.tracks.flatMap((t) => t.clips.map((c) => c.start + c.dur)));

  function find(s, id) { for (const t of s.tracks) { const c = t.clips.find((q) => q.id === id); if (c) return { track: t, clip: c }; } return null; }
  function split(s, id, at) {
    const f = find(s, id); if (!f) return null;
    const c = f.clip, d = at - c.start;
    if (d < 0.02 || d > c.dur - 0.02) return null;
    const right = Object.assign({}, c, { id: uid("c"), start: at, offset: c.offset + d, dur: c.dur - d });
    c.dur = d; f.track.clips.push(right);
    return right;
  }
  /** Trim either edge without moving the sound inside. `total` is how long the audio file is. */
  function trim(c, edge, at, total) {
    if (edge === "left") { const d = clamp(at - c.start, -Math.min(c.offset, c.start), c.dur - 0.05); c.start += d; c.offset += d; c.dur -= d; }
    else c.dur = clamp(at - c.start, 0.05, total - c.offset);
  }
  function remove(s, id) {
    const f = find(s, id); if (!f) return;
    f.track.clips = f.track.clips.filter((c) => c !== f.clip);
    if (!f.track.clips.some((c) => c.lane === f.clip.lane)) dropLane(f.track, f.clip.lane);
  }

  /** After a clip moves or is trimmed, what you hear moves with it. `was` is the clip before. */
  function moved(t, c, was) {
    if (t.lanes.length < 2) { t.comp = [{ a: 0, b: END, lane: 0 }]; return; }
    const dt = (c.start - c.offset) - (was.start - was.offset), end = was.start + was.dur, now = c.start + c.dur;
    const on = t.comp.filter((r) => r.lane === c.lane && r.b > was.start && r.a < end).map((r) => ({ a: Math.max(r.a, was.start), b: Math.min(r.b, end) }));
    const other = t.clips.find((q) => q.lane !== c.lane && q.start < end && q.start + q.dur > was.start);
    if (other) for (const r of on) choose(t, r.a, r.b, other.lane);
    for (const r of on) choose(t, r.a <= was.start + 1e-6 ? c.start : Math.max(c.start, r.a + dt), r.b >= end - 1e-6 ? now : Math.min(now, r.b + dt), c.lane);
  }

  /** A change of tempo moves clips with their bars. The audio isn't stretched, so the pieces of a
      split clip stay joined and the switches between takes stay on the same words. */
  function retempo(s, bpm) {
    const k = s.bpm / bpm; s.bpm = bpm;
    for (const t of s.tracks) {
      const old = new Map(t.clips.map((c) => [c, c.start])), order = t.clips.slice().sort((x, y) => x.start - y.start);
      for (const c of order) {
        const p = order.find((q) => q !== c && q.lane === c.lane && q.src === c.src && Math.abs(old.get(q) + q.dur - old.get(c)) < 1e-4 && Math.abs(q.offset + q.dur - c.offset) < 1e-4);
        c.start = p ? p.start + p.dur : c.start * k;
      }
      const at = (x, lanes) => { for (const l of lanes) { const c = order.find((q) => q.lane === l && x >= old.get(q) - 1e-6 && x <= old.get(q) + q.dur + 1e-6); if (c) return c.start + x - old.get(c); } return x * k; };
      const cuts = t.comp.slice(1).map((r, i) => at(r.a, [r.lane, t.comp[i].lane])), next = [{ a: 0, b: END, lane: t.comp[0].lane }];
      t.comp.slice(1).forEach((r, i) => { const p = next[next.length - 1], a = Math.max(cuts[i], p.a); if (a - p.a < 1e-6) p.lane = r.lane; else { p.b = a; next.push({ a, b: END, lane: r.lane }); } });
      t.comp = next;
    }
    s.loop.a *= k; s.loop.b *= k;
  }

  /** What to send ACE-Step. Returns {error} or {request, from, to, tracks, land}. */
  function plan(s, picked) {
    const m = s.make, sel = s.loop.b - s.loop.a > 0.05, end = length(s);
    if (!m.style.trim()) return { error: "Describe the sound first." };
    const req = { mode: m.mode === "redo" ? "repaint" : m.mode === "new" ? "text2music" : "cover", prompt: m.style.trim(), steps: 8, bpm: Math.round(s.bpm), key: s.key,
      instrumental: m.mode === "backing" || !m.lyrics.trim(), lyrics: m.lyrics, strength: m.closeness / 100, seed: m.seed, addon: m.addon, addon_scale: m.addonScale / 100, voice: m.mode === "backing" ? "" : m.voice };
    let from = sel ? s.loop.a : 0, to = sel ? s.loop.b : end;
    if (m.mode === "new") {
      if (!sel) to = from + bar(s) * 32;
      req.seconds = Math.round(to - from);
      if (req.seconds < 10) return { error: "Select at least 10 seconds on the ruler, or nothing for 32 bars." };
      return { request: req, from, to: from + req.seconds, tracks: [], land: "New song" };
    }
    const tracks = s.tracks.filter((t) => picked.includes(t.id) && t.clips.length);
    if (!tracks.length) return { error: "Tick at least one track for ACE-Step to listen to." };
    if (m.mode === "redo") {
      if (!sel) return { error: "Drag on the ruler to select the part to redo." };
      if (s.loop.a >= end) return { error: "That selection is past the end of the song." };
      Object.assign(req, { start: s.loop.a, end: Math.min(s.loop.b, end) });
      if (end < 10) return { error: "The song needs to be at least 10 seconds long." };
      return { request: req, from: 0, to: end, keep: [req.start, req.end], tracks, land: "Redone parts" };
    }
    if (to - from < 10) return { error: "ACE-Step needs at least 10 seconds. Select a longer part, or nothing for the whole song." };
    if (to - from > 600) return { error: "ACE-Step takes up to 10 minutes. Select a shorter part." };
    return { request: req, from, to, tracks, land: m.mode === "backing" ? "AI music" : "AI vocal take" };
  }

  /** Float channels to a 24-bit WAV. */
  function wav(channels, rate) {
    const len = channels[0].length, ch = channels.length, size = len * ch * 3, b = new ArrayBuffer(44 + size), v = new DataView(b), u = new Uint8Array(b);
    const str = (o, x) => { for (let i = 0; i < x.length; i++) u[o + i] = x.charCodeAt(i); };
    str(0, "RIFF"); v.setUint32(4, 36 + size, true); str(8, "WAVEfmt "); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, ch, true);
    v.setUint32(24, rate, true); v.setUint32(28, rate * ch * 3, true); v.setUint16(32, ch * 3, true); v.setUint16(34, 24, true); str(36, "data"); v.setUint32(40, size, true);
    for (let i = 0, o = 44; i < len; i++) for (let c = 0; c < ch; c++, o += 3) { const x = Math.round(clamp(channels[c][i], -1, 1) * 8388607); u[o] = x; u[o + 1] = x >> 8; u[o + 2] = x >> 16; }
    return b;
  }
  /** An interface often gives the mic on one side only: keep the side with the sound. */
  function pickInput(channels, want) {
    if (channels.length < 2) return channels;
    if (want === "left") return [channels[0]]; if (want === "right") return [channels[1]]; if (want === "stereo") return channels.slice(0, 2);
    const e = channels.slice(0, 2).map((c) => { let x = 0; for (let i = 0; i < c.length; i += 7) x += c[i] * c[i]; return x; });
    if (e[0] < e[1] / 100) return [channels[1]]; if (e[1] < e[0] / 100) return [channels[0]];
    return channels.slice(0, 2);
  }
  function peaks(ch, count) { const out = new Float32Array(count), k = ch.length / count; for (let i = 0; i < count; i++) { let p = 0; const e = Math.min(ch.length, Math.ceil((i + 1) * k)); for (let j = Math.floor(i * k), st = Math.max(1, Math.floor(k / 60)); j < e; j += st) { const a = Math.abs(ch[j]); if (a > p) p = a; } out[i] = p; } return out; }

  /** Undo that stores whole sessions: small enough here, and never half-applies. */
  function history(limit) {
    const back = [], fwd = [];
    return { mark(s) { const j = JSON.stringify(s); if (back[back.length - 1] !== j) back.push(j); if (back.length > (limit || 80)) back.shift(); fwd.length = 0; },
      undo(s) { const now = JSON.stringify(s); while (back.length) { const j = back.pop(); if (j !== now) { fwd.push(now); return JSON.parse(j); } } return null; },
      redo(s) { if (!fwd.length) return null; back.push(JSON.stringify(s)); return JSON.parse(fwd.pop()); } };
  }
  return { END, JOIN, COLORS, clamp, copy, uid, blank, beat, bar, snap, place, clock, addTrack, addTake, choose, dropLane, heard, windowed, audible, length, find, split, trim, remove, moved, retempo, plan, wav, pickInput, peaks, history };
});
