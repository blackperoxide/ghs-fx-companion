"use strict";

/* ============================================================
   Riff House coach - plain logic, no drawing and no DOM, so it runs in
   Node too (tools/test_rh_coach.js):
   - which finger plays each note, and where the hand is at any moment
   - results for a run: accuracy, stars, sections, weakest section
   - saved bests and the venue ladder
   Fingerings are a suggestion worked out from the notes. Charts carry the
   string and fret, not the finger, unless a player filmed it.
   ============================================================ */

(function (root, factory) {
  if (typeof module === "object" && module.exports) module.exports = factory();
  else root.RHCoach = factory();
})(typeof self !== "undefined" ? self : this, function () {
  // Technique bits, same as Source/ArrangementImport.h
  const T = { hammer: 1, pull: 2, slide: 4, bend: 8, palmMute: 16, harmonic: 32, fretMute: 64, tap: 1024 };
  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, v));

  /* ---------------- fingering ---------------- */

  /** Notes that sound together become one moment. posOf(note) -> { string, fret } or null. */
  function groupMoments(notes, posOf) {
    const out = [];
    for (const n of notes) {
      const p = posOf(n);
      if (!p) continue;
      const last = out[out.length - 1];
      const item = { string: p.string, fret: p.fret, flags: n[5] || 0, dur: n[1], finger: 0, note: n };
      if (last && Math.abs(last.t - n[0]) < 0.02) { last.items.push(item); last.dur = Math.max(last.dur, n[1]); }
      else out.push({ t: n[0], dur: n[1], items: [item], hand: 1, stroke: "" });
    }
    return out;
  }

  /** Chord: lowest fret takes finger 1 (a barre when several strings share it), the rest climb. */
  function fingerChord(items) {
    const fretted = items.filter((i) => i.fret > 0).sort((a, b) => a.fret - b.fret || a.string - b.string);
    items.forEach((i) => { if (i.fret === 0) i.finger = 0; });
    if (!fretted.length) return null;
    const low = fretted[0].fret;
    const atLow = fretted.filter((i) => i.fret === low);
    const barre = atLow.length > 1 && fretted.length > 4 - (atLow.length - 1) || (atLow.length > 1 && fretted.length > atLow.length);
    let next = 1;
    fretted.forEach((i) => {
      if (barre && i.fret === low) { i.finger = 1; next = 2; return; }
      // Leave a finger free for each skipped fret when there are enough to go round.
      const want = clamp(i.fret - low + 1, next, 4);
      const left = fretted.length - fretted.indexOf(i) - 1;
      i.finger = Math.min(want, Math.max(next, 4 - left));
      next = Math.min(4, i.finger + 1);
    });
    return low;
  }

  /**
   * Cheapest finger per single note over the whole line (dynamic programming).
   * State = finger 1-4; the hand sits at fret - (finger - 1).
   */
  function assignFingers(moments) {
    let run = [];
    const flush = (before, after) => { if (run.length) solveRun(run, before, after); run = []; };
    let anchor = null;
    for (const m of moments) {
      if (m.items.length > 1) {
        const low = fingerChord(m.items);
        if (low != null) { flush(anchor, low); m.hand = low; anchor = low; }
        else m.open = true;
      } else if (m.items[0].fret > 0) run.push(m);
      else { m.items[0].finger = 0; m.open = true; }
    }
    flush(anchor, null);
    // Open strings: the hand stays where it was, or gets ready for what's next.
    let prev = null;
    for (let i = 0; i < moments.length; i++) {
      if (!moments[i].open) { prev = moments[i].hand; continue; }
      let nxt = null;
      for (let j = i + 1; j < moments.length; j++) if (!moments[j].open) { nxt = moments[j].hand; break; }
      moments[i].hand = prev != null ? prev : nxt != null ? nxt : 1;
    }
    return moments;
  }

  const FINGER_COST = [0, 0, 0.05, 0.12, 0.3]; // the little finger is a last resort, not a habit

  function solveRun(run, before, after) {
    const F = [1, 2, 3, 4];
    const table = [];
    run.forEach((m, k) => {
      const it = m.items[0];
      const row = F.map((f) => {
        const hand = it.fret - (f - 1);
        let base = FINGER_COST[f] + (hand < 1 ? 6 * (1 - hand) : 0);
        if (k === 0) return { cost: base + (before != null ? Math.abs(hand - before) * 0.35 : 0), from: -1 };
        const pm = run[k - 1], pi = pm.items[0];
        const gap = Math.max(0.03, m.t - pm.t);
        let best = { cost: Infinity, from: 0 };
        F.forEach((g, gi) => {
          const prevHand = pi.fret - (g - 1);
          let c = table[k - 1][gi].cost + base;
          const df = it.fret - pi.fret, sameString = it.string === pi.string;
          const slid = sameString && (pi.flags & T.slide || it.flags & T.slide);
          if (slid) { c += f === g ? 0 : 2.5; }
          else {
            const move = Math.abs(hand - prevHand);
            c += move * (0.55 + 0.12 / gap); // moving the hand costs more when there's less time
            if (it.flags & (T.hammer | T.pull)) c += move * 0.9; // hammer-ons and pull-offs need a planted hand
            if (f === g && it.fret !== pi.fret) c += 1.4 + (gap < 0.25 ? 0.8 : 0); // hopping one finger between frets
            if (f === g && it.fret === pi.fret && !sameString) c += 0.35; // rolling across strings
            // Fingers don't cross: a higher fret needs a higher finger while the hand stays put.
            if (move < 1.5 && df > 0 && f < g) c += 4;
            if (move < 1.5 && df < 0 && f > g) c += 4;
          }
          if (c < best.cost) best = { cost: c, from: gi };
        });
        return best;
      });
      table.push(row);
    });
    let end = 0;
    table[run.length - 1].forEach((c, i) => {
      const hand = run[run.length - 1].items[0].fret - i;
      const cost = c.cost + (after != null ? Math.abs(hand - after) * 0.35 : 0);
      c.end = cost;
      if (cost < table[run.length - 1][end].end || i === 0) end = i;
    });
    for (let k = run.length - 1; k >= 0; k--) {
      const it = run[k].items[0];
      it.finger = F[end];
      run[k].hand = Math.max(1, it.fret - end);
      end = table[k][end].from;
    }
  }

  /** Down for a note with room before it, alternating when notes come fast; "" when nothing is picked. */
  function assignStrokes(moments) {
    let last = "U", lastT = -10;
    for (const m of moments) {
      const legato = m.items.every((i) => i.flags & (T.hammer | T.pull | T.tap));
      m.palm = m.items.some((i) => i.flags & T.palmMute);
      m.dead = m.items.every((i) => i.flags & T.fretMute);
      if (legato) { m.stroke = ""; continue; }
      m.stroke = m.t - lastT > 0.34 ? "D" : last === "D" ? "U" : "D";
      last = m.stroke; lastT = m.t;
    }
    return moments;
  }

  function buildPlan(notes, posOf) { return assignStrokes(assignFingers(groupMoments(notes, posOf))); }

  function momentIndex(plan, time) {
    let lo = 0, hi = plan.length;
    while (lo < hi) { const mid = (lo + hi) >> 1; if (plan[mid].t <= time) lo = mid + 1; else hi = mid; }
    return lo - 1;
  }

  const ease = (x) => 1 - Math.pow(1 - clamp(x, 0, 1), 3);

  /**
   * The hand at one instant. Each finger: { fret (may be fractional), string, press 0-1, target }.
   * The hand leaves for the next note late enough to let the last one ring.
   */
  function handAt(plan, time) {
    if (!plan.length) return null;
    const i = momentIndex(plan, time);
    const cur = i >= 0 ? plan[i] : null, next = plan[i + 1] || null;
    const base = cur || next;
    const gap = cur && next ? next.t - cur.t : 1;
    const lead = clamp(gap * 0.55, 0.05, 0.3);
    const e = next ? ease((time - (next.t - lead)) / lead) : 0;
    const hand = next ? base.hand + (next.hand - base.hand) * e : base.hand;
    const ringing = cur && time <= cur.t + Math.max(0.12, cur.dur);
    const fingers = [];
    for (let f = 1; f <= 4; f++) {
      const a = cur && cur.items.filter((x) => x.finger === f);
      const b = next && next.items.filter((x) => x.finger === f);
      const rest = { fret: hand + f - 1, string: null, press: 0 };
      const from = a && a.length ? { fret: a[0].fret, string: mean(a), press: ringing || e > 0 ? 1 : 0.35 } : rest;
      const to = b && b.length ? { fret: b[0].fret, string: mean(b), press: 1 } : rest;
      const k = next ? e : 0;
      const press = from.press * (1 - k) + to.press * k;
      fingers.push({
        finger: f,
        fret: from.fret + (to.fret - from.fret) * k,
        string: from.string == null ? to.string : to.string == null ? from.string : from.string + (to.string - from.string) * k,
        press,
        span: spanOf((k > 0.5 ? b : a) || []),
        upcoming: !!(b && b.length) && k < 1,
      });
    }
    return { hand, fingers, current: cur, next, index: i };
  }
  const mean = (items) => items.reduce((s, x) => s + x.string, 0) / items.length;
  const spanOf = (items) => items.length > 1 ? [Math.min(...items.map((x) => x.string)), Math.max(...items.map((x) => x.string))] : null;

  /** One plain sentence for the next thing the hand does. */
  function describeMove(cur, next) {
    if (!next) return "";
    const one = next.items[0];
    if (next.items.length > 1) {
      const used = Array.from(new Set(next.items.map((x) => x.finger).filter(Boolean))).sort();
      return used.length ? "Chord: finger" + (used.length > 1 ? "s " : " ") + used.join(", ") + " from fret " + next.hand : "Open strings";
    }
    if (one.fret === 0) return "Open string";
    const prev = cur && cur.items.length === 1 ? cur.items[0] : null;
    if (prev && prev.string === one.string && prev.finger === one.finger && prev.fret !== one.fret) return "Slide finger " + one.finger + " to fret " + one.fret;
    if (cur && Math.abs(next.hand - cur.hand) >= 2) return "Shift the hand to fret " + next.hand + ", finger " + one.finger;
    return "Finger " + one.finger + ", fret " + one.fret;
  }

  /* ---------------- tuning for charts that don't say ---------------- */

  const DROPS = [["drop C#", 37], ["drop C", 36], ["drop B", 35], ["drop A#", 34], ["drop A", 33]];

  /**
   * Charts made from audio carry pitches only. When some sit below the chosen tuning they'd have no
   * place on the neck, so use the highest drop tuning that reaches them. Stray low
   * detections (under 7%) don't count - audio transcription often drops a note too far. Returns { name, notes } or null to keep the chosen tuning.
   */
  function reachTuning(notes, tuning) {
    if (!notes.length || tuning.length !== 6) return null;
    const midi = notes.map((n) => n[2]).sort((a, b) => a - b);
    const low = midi[Math.floor(midi.length * 0.07)];
    if (low >= tuning[0]) return null;
    const d = DROPS.find((x) => x[1] <= low) || DROPS[DROPS.length - 1];
    return { name: d[0], notes: [0, 7, 12, 17, 21, 26].map((k) => d[1] + k) };
  }

  /* ---------------- sections, results, stars ---------------- */

  function lastTime(notes) { return notes.reduce((m, n) => Math.max(m, n[0] + n[1]), 0); }

  /** The chart's own sections, else 8-bar parts, so every song has something to master. */
  function sectionsOf(chart) {
    const end = lastTime(chart.notes) + 0.01;
    let starts = (chart.sections || []).map((s) => [s[0], String(s[1])]);
    if (starts.length < 2) {
      const bar = 240 / (chart.bpm > 30 ? chart.bpm : 120);
      const len = Math.max(8, bar * 8);
      starts = [];
      for (let t = 0, k = 1; t < end; t += len, k++) starts.push([t, "Part " + k]);
    }
    const seen = {};
    return starts.map(([t, name], i) => {
      const stop = i + 1 < starts.length ? starts[i + 1][0] : end;
      seen[name] = (seen[name] || 0) + 1;
      return { start: t, end: stop, name: seen[name] > 1 ? name + " " + seen[name] : name };
    }).filter((s) => chart.notes.some((n) => n[0] >= s.start && n[0] < s.end));
  }

  /** Notes that count once each: a chord is one strum. */
  function strums(notes) {
    const seen = new Set();
    return notes.filter((n) => {
      const c = n.length >= 7 ? n[6] : -1;
      if (c < 0) return true;
      if (seen.has(c)) return false;
      seen.add(c);
      return true;
    });
  }

  /** marks: Map(note -> 0 miss, 1 hit, 2 perfect). */
  function tally(notes, marks) {
    let total = 0, judged = 0, hits = 0, perfects = 0;
    for (const n of notes) {
      total++;
      if (!marks.has(n)) continue;
      judged++;
      const v = marks.get(n);
      if (v > 0) hits++;
      if (v > 1) perfects++;
    }
    return { total, judged, hits, perfects, accuracy: judged ? hits / judged : 0, done: total > 0 && judged === total };
  }

  /** Five stars at speed. Slower runs still count, they just top out lower. */
  function starsFor(accuracy, rate) {
    const raw = accuracy >= 0.95 ? 5 : accuracy >= 0.85 ? 4 : accuracy >= 0.7 ? 3 : accuracy >= 0.55 ? 2 : accuracy >= 0.35 ? 1 : 0;
    const cap = rate >= 0.95 ? 5 : rate >= 0.75 ? 4 : 3;
    return Math.min(raw, cap);
  }

  function summarize(run) {
    const counted = strums(run.chart.notes);
    const all = tally(counted, run.marks);
    const sections = sectionsOf(run.chart).map((s) =>
      Object.assign({}, s, tally(counted.filter((n) => n[0] >= s.start && n[0] < s.end), run.marks)));
    const played = sections.filter((s) => s.done);
    const weakest = played.length ? played.reduce((a, b) => (b.accuracy < a.accuracy ? b : a)) : null;
    return {
      total: all.total, judged: all.judged, hits: all.hits, perfects: all.perfects,
      accuracy: all.total ? all.hits / all.total : 0,
      complete: !!run.fromTop && all.done,
      stars: starsFor(all.total ? all.hits / all.total : 0, run.rate),
      rate: run.rate, score: run.score || 0, maxCombo: run.maxCombo || 0,
      sections, weakest: weakest && weakest.accuracy < 0.999 ? weakest : null,
    };
  }

  /* ---------------- saved bests ---------------- */

  function blankStats() { return { version: 1, songs: {} }; }
  function readStats(text) {
    try {
      const s = typeof text === "string" ? JSON.parse(text) : text;
      return s && typeof s === "object" && s.songs && typeof s.songs === "object" ? s : blankStats();
    } catch (e) { return blankStats(); }
  }

  /**
   * Fold a run into the saved bests. Bests only ever go up. Assisted runs (wait mode, thinned
   * notes) are practice: they count as a play but never set a best.
   */
  function record(stats, id, title, sum, opts) {
    const o = opts || {};
    const song = stats.songs[id] || (stats.songs[id] = { title, plays: 0, stars: 0, best: null, sections: {} });
    song.title = title;
    const out = { newBest: false, newStars: 0, sections: [] };
    if (o.assisted) { if (sum.complete) song.plays++; return out; }
    sum.sections.filter((s) => s.done).forEach((s) => {
      const was = song.sections[s.name];
      if (!was || s.accuracy > was.accuracy || (s.accuracy === was.accuracy && sum.rate > was.rate)) {
        song.sections[s.name] = { accuracy: s.accuracy, rate: sum.rate };
        out.sections.push(s.name);
      }
    });
    if (!sum.complete) return out;
    song.plays++;
    const b = song.best;
    if (!b || sum.stars > b.stars || (sum.stars === b.stars && (sum.accuracy > b.accuracy || (sum.accuracy === b.accuracy && sum.rate > b.rate)))) {
      song.best = { accuracy: sum.accuracy, stars: sum.stars, score: sum.score, maxCombo: sum.maxCombo, rate: sum.rate, at: o.now || Date.now() };
      out.newBest = true;
    }
    out.newStars = Math.max(0, sum.stars - song.stars);
    song.stars = Math.max(song.stars, sum.stars);
    return out;
  }

  // Playing earns bigger rooms. Songs are never locked.
  const VENUES = [
    { id: "studio", name: "Home studio", stars: 0 },
    { id: "garage", name: "Garage", stars: 4 },
    { id: "club", name: "Small club", stars: 10 },
    { id: "theater", name: "Theater", stars: 20 },
    { id: "festival", name: "Festival", stars: 35 },
  ];
  function totalStars(stats) { return Object.values(stats.songs).reduce((a, s) => a + (s.stars || 0), 0); }
  function venueFor(stars) {
    let i = 0;
    VENUES.forEach((v, k) => { if (stars >= v.stars) i = k; });
    const next = VENUES[i + 1] || null;
    return { index: i, venue: VENUES[i], next, toNext: next ? next.stars - stars : 0 };
  }

  /* ---------------- difficulty (an estimate) ---------------- */

  function difficulty(plan) {
    if (plan.length < 4) return { level: 1, label: "Very easy", reasons: [] };
    let peak = 0, j = 0, shifts = 0, chords = 0;
    for (let i = 0; i < plan.length; i++) {
      while (plan[i].t - plan[j].t > 4) j++;
      peak = Math.max(peak, (i - j + 1) / 4);
      if (i && Math.abs(plan[i].hand - plan[i - 1].hand) >= 3) shifts++;
      if (plan[i].items.filter((x) => x.fret > 0).length >= 3) chords++;
    }
    const minutes = Math.max(0.2, (plan[plan.length - 1].t - plan[0].t) / 60);
    const parts = [["fast passages", peak * 0.42], ["big hand shifts", Math.min(1.6, shifts / minutes * 0.05)], ["full chords", chords / plan.length * 1.2]];
    const score = parts.reduce((a, p) => a + p[1], 0);
    const level = clamp(1 + Math.floor(score), 1, 5);
    return { level, label: ["Very easy", "Easy", "Medium", "Hard", "Expert"][level - 1], reasons: parts.filter((p) => p[1] > 0.6).sort((a, b) => b[1] - a[1]).map((p) => p[0]) };
  }

  return { T, groupMoments, assignFingers, assignStrokes, reachTuning, buildPlan, momentIndex, handAt, describeMove,
    sectionsOf, strums, tally, starsFor, summarize, blankStats, readStats, record, VENUES, totalStars, venueFor, difficulty, lastTime };
});
