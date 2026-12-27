"use strict";

/* ============================================================
   Riff House lessons - the parts that turn a chart into something you can
   study: your own fixes to it, what the guide guitar should play, stepping
   note by note, levels, and keeping a video in time.
   Pure logic, no DOM (tools/test_rh_lesson.js).
   ============================================================ */

(function (root, make) {
  if (typeof module === "object" && module.exports) module.exports = make();
  else root.RHLesson = make();
})(typeof self !== "undefined" ? self : this, function () {
  const LEGATO = 1 | 2 | 1024, SLIDE = 4;

  function blank() { return { version: 1, edits: {}, videoOffset: 0 }; }

  /** Saved text -> a lesson; anything unreadable is a clean start. */
  function read(text) {
    const out = blank();
    let raw = null;
    try { raw = typeof text === "string" && text ? JSON.parse(text) : null; } catch (e) { return out; }
    if (!raw || typeof raw !== "object") return out;
    if (isFinite(raw.videoOffset)) out.videoOffset = Number(raw.videoOffset) || 0;
    for (const [k, v] of Object.entries(raw.edits || {})) {
      if (!/^\d+$/.test(k) || !v || typeof v !== "object") continue;
      if (v.gone) out.edits[k] = { t: Number(v.t), gone: true };
      else if ([v.string, v.fret, v.midi].every(Number.isInteger) && v.string >= 0 && v.string < 8 && v.fret >= 0 && v.fret <= 24)
        out.edits[k] = { t: Number(v.t), string: v.string, fret: v.fret, midi: v.midi };
    }
    return out;
  }

  /**
   * The chart's notes with your fixes. Edits are keyed by the note's place in
   * the original file and checked against its time, so a re-imported chart
   * never gets someone else's fix. A moved note is marked .placed.
   */
  function applyEdits(notes, edits, tuning) {
    const out = [];
    notes.forEach((n, i) => {
      const e = edits[i], mine = e && Math.abs(e.t - n[0]) < 0.002;
      if (mine && e.gone) return;
      const copy = n.slice();
      copy.index = i;
      if (mine) {
        copy[2] = e.midi;
        if (tuning[e.string] + e.fret === e.midi) {
          copy[3] = e.string; copy[4] = e.fret; copy[5] = n[5] || 0; copy[6] = n.length >= 7 ? n[6] : -1;
          copy.placed = true;
        }
      }
      out.push(copy);
    });
    return out;
  }

  /** The note at this moment that a tap on (string) is meant for: same string first, else the nearest. */
  function noteToMove(moment, string) {
    if (!moment || !moment.items.length) return null;
    return moment.items.slice().sort((a, b) => Math.abs(a.string - string) - Math.abs(b.string - string))[0].note;
  }

  /** Rows for the guide guitar: [t, dur, midi, string, flags, slideTo]. */
  function guideRows(plan) {
    const rows = [];
    plan.forEach((m, i) => m.items.forEach((it) => {
      let slideTo = 0, dur = it.dur;
      // The next note on the same string ends this one; a slide goes to it.
      for (let j = i + 1; j < plan.length && plan[j].t < m.t + it.dur + 0.25; j++) {
        const next = plan[j].items.find((q) => q.string === it.string);
        if (!next) continue;
        if (it.flags & SLIDE) { slideTo = next.note[2]; dur = plan[j].t - m.t; }
        else if (next.flags & LEGATO) dur = plan[j].t - m.t + 0.02; // stay ringing so the hammer-on has something to hammer
        break;
      }
      rows.push([m.t, Math.max(0.05, dur), it.note[2], it.string, it.flags || 0, slideTo]);
    }));
    return rows;
  }

  /** Time of the next (+1) or previous (-1) moment. A little slack so repeated taps always move. */
  function stepTime(plan, pos, dir) {
    if (!plan.length) return null;
    if (dir > 0) { const m = plan.find((q) => q.t > pos + 0.02); return m ? m.t : null; }
    for (let i = plan.length - 1; i >= 0; i--) if (plan[i].t < pos - 0.02) return plan[i].t;
    return plan[0].t;
  }

  /** What the chart has decides what "Hear" can do. */
  function choices(audio) {
    const any = audio.backing || audio.part;
    return {
      original: any, guide: true, both: any,
      me: audio.part || !audio.backing, // one mixed recording always has the guitar in it
    };
  }

  /** Levels for the engine from the chosen mode. */
  function levels(hear, mix, audio) {
    const guide = hear === "guide" || hear === "both" ? mix.guide : 0;
    if (audio.part) return { song: mix.song, part: hear === "original" || hear === "both" ? mix.song : 0, guide };
    return { song: hear === "guide" ? 0 : mix.song, part: 0, guide }; // a single recording: the guide plays instead of it
  }

  /** What the video should do to match the song: { time, seek, rate } (seek only when it has really drifted). */
  function videoSync(pos, offset, rate, videoTime, duration, playing) {
    const time = Math.max(0, Math.min(duration || 0, pos + offset)), drift = videoTime - time;
    const outside = pos + offset < 0 || pos + offset > duration;
    if (!playing || outside) return { time, seek: Math.abs(drift) > 0.03, rate, run: false };
    if (Math.abs(drift) > 0.25) return { time, seek: true, rate, run: true };
    return { time, seek: false, rate: rate * (1 - Math.max(-0.08, Math.min(0.08, drift * 0.6))), run: true };
  }

  return { blank, read, applyEdits, noteToMove, guideRows, stepTime, choices, levels, videoSync };
});
