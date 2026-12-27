"use strict";

/* ============================================================
   Riff House stage - drawing only, onto the Play canvas:
   - the venue behind the notes and an original guitarist who plays
     when the chart does and reacts to how it's going
   - the fretting hand on the neck (numbered fingers)
   - a close-up of the picking hand
   Everything is plain canvas shapes: no images, no 3D library, so it
   adds almost nothing to the plugin's size or a busy Logic session.
   All timing comes from the song position passed in.
   ============================================================ */

(function () {
  const TAU = Math.PI * 2;
  const FINGER_COLORS = [null, "#6fd3ff", "#ffd23f", "#ff8a70", "#c9a6ff"];
  const SKIN = "219,165,141";
  const calm = window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  const clamp = (v, a, b) => Math.max(a, Math.min(b, v));

  function rounded(ctx, x, y, w, h, r) {
    r = Math.max(0, Math.min(r, w / 2, h / 2));
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.arcTo(x + w, y, x + w, y + h, r); ctx.arcTo(x + w, y + h, x, y + h, r);
    ctx.arcTo(x, y + h, x, y, r); ctx.arcTo(x, y, x + w, y, r);
    ctx.closePath();
  }
  function limb(ctx, pts, width, color) {
    ctx.strokeStyle = color; ctx.lineWidth = width; ctx.lineCap = "round"; ctx.lineJoin = "round";
    ctx.beginPath(); pts.forEach((p, i) => (i ? ctx.lineTo(p[0], p[1]) : ctx.moveTo(p[0], p[1]))); ctx.stroke();
  }

  /* ---------------- venue ---------------- */

  const ROOMS = {
    studio: { wall: "#2b1520", floor: "#1b0d14", light: "255,190,110" },
    garage: { wall: "#2a221c", floor: "#17120e", light: "255,214,150" },
    club: { wall: "#26102e", floor: "#140818", light: "255,92,138" },
    theater: { wall: "#3a0f16", floor: "#1c070b", light: "255,226,170" },
    festival: { wall: "#0d2340", floor: "#07131f", light: "120,200,255" },
  };

  /** s: { venue, beat (0-1 through the beat), rock 0-100, star, energy 0-1 } */
  function drawVenue(ctx, w, h, s) {
    const room = ROOMS[s.venue] || ROOMS.studio;
    const floorY = h * 0.6, pulse = calm ? 0.5 : Math.pow(1 - s.beat, 2), mood = s.rock / 100;
    const light = s.star ? "180,140,255" : room.light;
    ctx.fillStyle = room.wall; ctx.fillRect(0, 0, w, floorY);
    ctx.fillStyle = room.floor; ctx.fillRect(0, floorY, w, h - floorY);

    if (s.venue === "studio" || !ROOMS[s.venue]) {
      // Home studio: lamp glow, a shelf, a lit screen.
      const g = ctx.createRadialGradient(w * 0.03, h * 0.1, 0, w * 0.03, h * 0.1, h * 0.6);
      g.addColorStop(0, `rgba(${light},${0.35 + 0.1 * pulse})`); g.addColorStop(1, "rgba(0,0,0,0)");
      ctx.fillStyle = g; ctx.fillRect(0, 0, w, floorY);
      ctx.fillStyle = "rgba(0,0,0,0.35)"; ctx.fillRect(w * 0.27, h * 0.34, w * 0.09, h * 0.012);
      ["#6fd3ff", "#ff8a70", "#ffd23f", "#8fc7a0"].forEach((c, i) => { ctx.globalAlpha = 0.35; ctx.fillStyle = c; ctx.fillRect(w * (0.275 + i * 0.02), h * (0.26 + (i % 2) * 0.02), w * 0.013, h * (0.08 - (i % 2) * 0.02)); });
      ctx.globalAlpha = 1;
    } else {
      // Stage lights: more of them, and brighter, as the room gets bigger and the playing gets better.
      const beams = { garage: 2, club: 4, theater: 6, festival: 8 }[s.venue];
      for (let i = 0; i < beams; i++) {
        const x = w * ((i + 0.5) / beams), sway = calm ? 0 : Math.sin(s.time * 0.8 + i * 1.7) * w * 0.05;
        const g = ctx.createLinearGradient(0, 0, 0, floorY);
        const a = (0.06 + 0.13 * mood) * (0.6 + 0.4 * pulse);
        g.addColorStop(0, `rgba(${light},${a * 1.8})`); g.addColorStop(1, `rgba(${light},0)`);
        ctx.fillStyle = g;
        ctx.beginPath(); ctx.moveTo(x - 4, 0); ctx.lineTo(x + 4, 0); ctx.lineTo(x + sway + w * 0.07, floorY); ctx.lineTo(x + sway - w * 0.07, floorY); ctx.fill();
      }
      if (s.venue === "theater") {
        ctx.fillStyle = "rgba(120,20,32,0.55)";
        for (const side of [0, 1]) for (let i = 0; i < 3; i++) { const x = side ? w - (i + 1) * w * 0.022 : i * w * 0.022; ctx.globalAlpha = 0.9 - i * 0.25; ctx.fillRect(x, 0, w * 0.022, floorY); }
        ctx.globalAlpha = 1;
      }
      // Crowd along the floor line: hands go up when the rock meter does.
      const people = Math.round(w / (h * 0.05));
      ctx.fillStyle = "rgba(6,4,8,0.75)";
      for (let i = 0; i < people; i++) {
        const seed = (i * 7919) % 97 / 97, x = (i + 0.5) / people * w;
        const hop = calm ? 0 : pulse * mood * h * 0.018 * (0.5 + seed);
        const y = floorY + h * (0.012 + seed * 0.02) - hop, r = h * 0.017;
        ctx.beginPath(); ctx.arc(x, y - r * 1.6, r, 0, TAU); ctx.fill();
        ctx.fillRect(x - r * 1.5, y - r * 0.7, r * 3, h * 0.06);
        if (mood > 0.6 && seed > 1.25 - mood) limb(ctx, [[x + r, y], [x + r * 1.7, y - r * 4.4]], r * 0.7, "rgba(6,4,8,0.75)");
      }
    }
  }

  /* ---------------- the guitarist (original character) ---------------- */

  /** s: { beat, strum 0-1 (1 = just struck), up (stroke direction), reach 0-1 along the neck, rock, combo, miss, star } */
  function drawGuitarist(ctx, cx, footY, size, s) {
    const u = size / 100; // 100 units tall
    const lively = clamp(s.rock / 100, 0, 1), bob = calm ? 0 : Math.sin(s.beat * TAU) * (0.6 + 2 * lively);
    const lean = calm ? 0 : (s.combo >= 20 ? -0.12 : s.miss > 0 ? 0.08 : -0.03) + Math.sin(s.beat * TAU) * 0.015 * lively;
    ctx.save();
    ctx.translate(cx, footY);
    if (s.star || s.combo >= 30) {
      const g = ctx.createRadialGradient(0, -55 * u, 0, 0, -55 * u, 62 * u);
      g.addColorStop(0, s.star ? "rgba(180,140,255,0.45)" : "rgba(255,210,63,0.25)"); g.addColorStop(1, "rgba(0,0,0,0)");
      ctx.fillStyle = g; ctx.fillRect(-70 * u, -120 * u, 140 * u, 125 * u);
    }
    // legs planted wide
    limb(ctx, [[-3 * u, -40 * u], [-13 * u, -20 * u], [-15 * u, 0]], 8.5 * u, "#27303d");
    limb(ctx, [[4 * u, -40 * u], [13 * u, -21 * u], [17 * u, 0]], 8.5 * u, "#303b4a");
    limb(ctx, [[-19 * u, 0], [-13 * u, 0]], 5 * u, "#e8e2d4"); limb(ctx, [[15 * u, 0], [22 * u, 0]], 5 * u, "#e8e2d4");
    ctx.rotate(lean);
    ctx.translate(0, bob * u);
    // body
    ctx.fillStyle = "#c8452f";
    rounded(ctx, -12 * u, -73 * u, 25 * u, 37 * u, 9 * u); ctx.fill();
    ctx.fillStyle = "rgba(0,0,0,0.18)"; ctx.fillRect(-1 * u, -72 * u, 2 * u, 34 * u);
    // head: beanie, no face detail beyond a jaw line, tips with the beat
    ctx.save(); ctx.translate(1 * u, -80 * u); ctx.rotate(calm ? 0 : Math.sin(s.beat * TAU) * 0.16 * lively + (s.combo >= 20 ? 0.12 : 0));
    ctx.fillStyle = `rgb(${SKIN})`; ctx.beginPath(); ctx.arc(0, -3 * u, 8 * u, 0, TAU); ctx.fill();
    ctx.fillStyle = "#2f9c8d"; ctx.beginPath(); ctx.arc(0, -5 * u, 8.6 * u, Math.PI, 0); ctx.fill(); ctx.fillRect(-8.8 * u, -6.5 * u, 17.6 * u, 3.4 * u);
    ctx.restore();
    // guitar, neck up to the viewer's right
    ctx.save(); ctx.translate(-4 * u, -45 * u); ctx.rotate(-0.36);
    ctx.fillStyle = "#f1c40f"; ctx.beginPath(); ctx.ellipse(-8 * u, 0, 13 * u, 9 * u, 0, 0, TAU); ctx.fill();
    ctx.beginPath(); ctx.ellipse(4 * u, 0, 9 * u, 7 * u, 0, 0, TAU); ctx.fill();
    ctx.fillStyle = "#2b1a10"; ctx.fillRect(-9 * u, -3.4 * u, 3 * u, 7 * u); ctx.fillRect(0, -3.4 * u, 3 * u, 7 * u);
    ctx.fillStyle = "#6b4428"; ctx.fillRect(9 * u, -1.9 * u, 42 * u, 3.8 * u);
    ctx.fillStyle = "#2b1a10"; rounded(ctx, 50 * u, -3 * u, 9 * u, 6 * u, 2 * u); ctx.fill();
    // hands ride the guitar: picking hand strums, fretting hand follows the chart
    const sweep = (s.up ? -1 : 1) * (1 - 2 * s.strum) * 4.5 * u;
    const pick = [-1 * u, calm ? 0 : sweep], fret = [(47 - 34 * clamp(s.reach, 0, 1)) * u, 1 * u];
    ctx.fillStyle = `rgb(${SKIN})`;
    ctx.beginPath(); ctx.arc(pick[0], pick[1], 3.6 * u, 0, TAU); ctx.fill();
    ctx.beginPath(); ctx.arc(fret[0], fret[1], 3.6 * u, 0, TAU); ctx.fill();
    const toBody = (p) => { const c = Math.cos(-0.36), k = Math.sin(-0.36); return [p[0] * c - p[1] * k - 4 * u, p[0] * k + p[1] * c - 45 * u]; };
    ctx.restore();
    limb(ctx, [[-10 * u, -67 * u], [-19 * u, -53 * u], toBody(pick)], 6 * u, "#a83625");
    limb(ctx, [[11 * u, -67 * u], [(16 + 6 * (1 - s.reach)) * u, -50 * u], toBody(fret)], 6 * u, "#d95a43");
    ctx.restore();
  }

  /* ---------------- fretting hand on the neck ---------------- */

  /** geo from neckGeometry() in riffhouse.js; hand from RHCoach.handAt(). Drawn under the notes. */
  function drawFrettingHand(ctx, geo, hand, dpr) {
    if (!hand) return;
    const at = (f) => { // fractional fret -> x, following the real fret spacing
      const lo = Math.max(1, Math.floor(f)), k = f - lo;
      const a = geo.fretX(Math.min(lo, geo.maxFret)), b = geo.fretX(Math.min(lo + 1, geo.maxFret));
      return f < 1 ? geo.fretX(1) : a + (b - a) * clamp(k, 0, 1);
    };
    const over = geo.top - 40 * dpr;            // knuckles sit past the thinnest string
    const restY = geo.top - 17 * dpr;           // idle fingertips hover just off the neck
    const cell = Math.abs(at(Math.min(hand.hand + 1, geo.maxFret)) - at(Math.min(hand.hand, geo.maxFret - 1)));
    const fw = clamp(cell * 0.5, 13 * dpr, 30 * dpr);
    const x1 = at(hand.hand) - fw, x4 = at(Math.min(geo.maxFret, hand.hand + 3)) + fw;
    ctx.fillStyle = `rgba(${SKIN},0.3)`;
    rounded(ctx, x1, over - 15 * dpr, x4 - x1, 30 * dpr, 14 * dpr); ctx.fill();
    for (const f of hand.fingers) {
      const x = at(f.fret), pressY = f.string == null ? restY : geo.rowY(f.string);
      const y = restY + (pressY - restY) * clamp(f.press, 0, 1), down = f.press > 0.8 && f.string != null;
      // finger
      ctx.fillStyle = `rgba(${SKIN},${down ? 0.55 : 0.28})`;
      rounded(ctx, x - fw / 2, over, fw, Math.max(fw * 0.8, y - over + fw / 2), fw / 2); ctx.fill();
      if (down) { ctx.strokeStyle = "rgba(255,255,255,0.35)"; ctx.lineWidth = 1 * dpr; ctx.stroke(); }
      // barre: one finger across several strings
      if (f.span && down) { ctx.fillStyle = FINGER_COLORS[f.finger]; ctx.globalAlpha = 0.5; const a = geo.rowY(f.span[0]), b = geo.rowY(f.span[1]); rounded(ctx, x - fw * 0.3, Math.min(a, b) - fw * 0.3, fw * 0.6, Math.abs(a - b) + fw * 0.6, fw * 0.3); ctx.fill(); ctx.globalAlpha = 1; }
      // numbered tip
      const r = down ? fw * 0.52 : fw * 0.36;
      ctx.globalAlpha = down ? 1 : 0.75;
      ctx.fillStyle = FINGER_COLORS[f.finger];
      ctx.beginPath(); ctx.arc(x, y, r, 0, TAU); ctx.fill();
      if (down) { ctx.strokeStyle = "#fff"; ctx.lineWidth = 2 * dpr; ctx.stroke(); }
      ctx.fillStyle = "#1c1016"; ctx.font = `800 ${Math.max(10 * dpr, r * 1.25)}px sans-serif`; ctx.textAlign = "center"; ctx.textBaseline = "middle";
      ctx.fillText(String(f.finger), x, y + 0.5 * dpr); ctx.textBaseline = "alphabetic"; ctx.globalAlpha = 1;
    }
  }

  /* ---------------- picking hand close-up ---------------- */

  /** m: current moment, since: seconds since it was struck, nextM/until: what's coming. */
  function drawPickingHand(ctx, x, y, w, h, s) {
    const { moment: m, since, next, until, strings, colors, dpr } = s;
    ctx.save();
    rounded(ctx, x, y, w, h, 10 * dpr); ctx.fillStyle = "rgba(12,9,14,0.82)"; ctx.fill(); ctx.strokeStyle = "rgba(255,255,255,0.18)"; ctx.lineWidth = dpr; ctx.stroke(); ctx.clip();
    const top = y + h * 0.16, bottom = y + h * 0.72, bx = x + w * 0.86, px = x + w * 0.42;
    const row = (st) => top + ((strings - 1 - st) / Math.max(1, strings - 1)) * (bottom - top);
    ctx.fillStyle = "#050305"; rounded(ctx, x + w * 0.12, top - 8 * dpr, w * 0.1, bottom - top + 16 * dpr, 4 * dpr); ctx.fill();
    ctx.fillStyle = "#cfc8bf"; ctx.fillRect(bx, top - 8 * dpr, w * 0.05, bottom - top + 16 * dpr);
    const sounding = m && since < Math.max(0.15, m.dur) ? m.items : [];
    for (let st = 0; st < strings; st++) {
      const on = sounding.some((i) => i.string === st), a = on && !calm ? Math.max(0, 1 - since / (m.palm ? 0.15 : 0.6)) * 2.6 * dpr : 0;
      ctx.strokeStyle = colors[st]; ctx.globalAlpha = on ? 1 : 0.45; ctx.lineWidth = (2.6 - st * 0.3) * dpr;
      ctx.beginPath();
      for (let k = 0; k <= 16; k++) { const q = k / 16; ctx.lineTo(x + q * (bx - x), row(st) + Math.sin(q * Math.PI) * a * Math.sin(since * 110)); }
      ctx.stroke();
    }
    ctx.globalAlpha = 1;
    const palm = !!(until < 0.12 && next ? next.palm : m && m.palm);
    ctx.fillStyle = `rgba(${SKIN},${palm ? 0.95 : 0.35})`;
    rounded(ctx, bx - w * 0.12, palm ? row(Math.min(strings - 1, 2)) : bottom + 4 * dpr, w * 0.24, h, 14 * dpr); ctx.fill();

    // The pick waits on the near side of the next string, crosses on the beat, follows through.
    const strike = (mm) => {
      const ss = mm.items.map((i) => i.string), lo = Math.min(...ss), hi = Math.max(...ss), pad = 7 * dpr;
      const thick = row(lo) + pad, thin = row(hi) - pad; // a downstroke goes toward the thin strings
      return mm.stroke === "U" ? [thin, thick] : [thick, thin];
    };
    let py = (top + bottom) / 2, label = "", bright = 0.45;
    const picked = (mm) => mm && mm.stroke;
    if (picked(m) && since < 0.16) { const [a, b] = strike(m); py = a + (b - a) * clamp(since / 0.05, 0, 1); bright = 1; }
    else if (picked(next) && until < 0.35) { const from = picked(m) ? strike(m)[1] : py; const k = 1 - clamp(until / 0.35, 0, 1); py = from + (strike(next)[0] - from) * k; bright = 0.7; }
    else if (picked(m)) py = strike(m)[1];
    const show = m && since < 0.35 ? m : next && until < 0.6 ? next : null;
    if (show) {
      const fl = show.items[0].flags;
      label = show.stroke === "D" ? "Down" : show.stroke === "U" ? "Up" : fl & 1 ? "Hammer-on" : fl & 2 ? "Pull-off" : fl & 1024 ? "Tap" : "";
      if (show.palm) label += label ? ", palm mute" : "Palm mute";
    }
    ctx.globalAlpha = bright;
    ctx.fillStyle = `rgb(${SKIN})`;
    ctx.beginPath(); ctx.moveTo(px + 4 * dpr, py + 1 * dpr); ctx.quadraticCurveTo(px + w * 0.2, py + 4 * dpr, x + w * 0.76, y + h); ctx.lineTo(x + w * 0.56, y + h); ctx.quadraticCurveTo(px + w * 0.06, py + h * 0.24, px - 2 * dpr, py + 9 * dpr); ctx.fill();
    ctx.fillStyle = "#ffd23f"; ctx.beginPath(); ctx.moveTo(px - 10 * dpr, py); ctx.quadraticCurveTo(px + 3 * dpr, py - 9 * dpr, px + 11 * dpr, py - 5 * dpr); ctx.quadraticCurveTo(px + 14 * dpr, py + 3 * dpr, px + 8 * dpr, py + 8 * dpr); ctx.quadraticCurveTo(px, py + 9 * dpr, px - 10 * dpr, py); ctx.fill();
    ctx.globalAlpha = 1;
    ctx.fillStyle = "rgba(12,9,14,0.8)"; ctx.fillRect(x, y + h - 21 * dpr, w, 21 * dpr);
    ctx.fillStyle = "#fff"; ctx.font = `700 ${12 * dpr}px sans-serif`; ctx.textAlign = "left"; ctx.fillText(label || "Picking hand", x + 9 * dpr, y + h - 7 * dpr);
    ctx.restore();
  }

  /* ---------------- scrolling tab (under the 3D guitar) ---------------- */

  const MARKS = [[1, "H"], [2, "P"], [4, "/"], [8, "b"], [16, "PM"], [32, "\u25C7"], [64, "\u00D7"], [128, "tr"], [256, "~"], [1024, "T"], [2048, "PH"]];

  /** Notes slide right to left past a playhead. Finger numbers sit under each fret number. */
  function drawTab(ctx, x, y, w, h, s) {
    const { plan, index, pos, strings, colors, names, dpr, marks } = s;
    const ahead = 4, behind = 1.2, head = x + w * 0.2 + 26 * dpr, right = x + w - 12 * dpr, left = x + 30 * dpr;
    const top = y + 26 * dpr, bottom = y + h - 16 * dpr, gap = (bottom - top) / Math.max(1, strings - 1);
    const row = (st) => bottom - st * gap, at = (t) => head + (t - pos) * (right - head) / ahead;
    ctx.fillStyle = "rgba(14,8,12,0.9)"; ctx.fillRect(x, y, w, h);
    ctx.textAlign = "center"; ctx.textBaseline = "middle";
    for (let st = 0; st < strings; st++) {
      ctx.strokeStyle = "rgba(255,255,255,0.22)"; ctx.lineWidth = dpr; ctx.beginPath(); ctx.moveTo(left, row(st)); ctx.lineTo(right, row(st)); ctx.stroke();
      ctx.fillStyle = colors[st]; ctx.font = `700 ${12 * dpr}px sans-serif`; ctx.fillText(names[st], x + 16 * dpr, row(st));
    }
    ctx.strokeStyle = "#ffd23f"; ctx.lineWidth = 2 * dpr; ctx.beginPath(); ctx.moveTo(head, top - 12 * dpr); ctx.lineTo(head, bottom + 9 * dpr); ctx.stroke();
    ctx.save(); ctx.beginPath(); ctx.rect(left, y, right - left, h); ctx.clip();
    const size = clamp(gap * 0.95, 11 * dpr, 17 * dpr);
    let i = Math.max(0, index); while (i > 0 && plan[i - 1].t > pos - behind) i--;
    for (; i < plan.length && plan[i].t < pos + ahead + 0.2; i++) {
      const m = plan[i], mx = at(m.t), now = i === index && pos - m.t < Math.max(0.12, m.dur);
      if (mx < left - 20 * dpr) continue;
      const mark = marks && marks.has(m.items[0].note) ? marks.get(m.items[0].note) : null;
      ctx.globalAlpha = mx < head - 4 * dpr && !now ? 0.45 : 1;
      const tech = MARKS.filter(([b]) => m.items[0].flags & b).map((q) => q[1]).join(" ");
      ctx.fillStyle = "rgba(255,255,255,0.85)"; ctx.font = `700 ${11 * dpr}px sans-serif`;
      ctx.fillText(tech || (m.stroke === "D" ? "\u2293" : m.stroke === "U" ? "V" : ""), mx, y + 11 * dpr);
      for (const it of m.items) {
        const ry = row(it.string), text = it.flags & 64 ? "\u00D7" : String(it.fret), tw = (text.length > 1 ? 1.5 : 1.05) * size;
        const end = Math.min(right, at(m.t + it.dur));
        if (it.dur > 0.3) { ctx.strokeStyle = colors[it.string]; ctx.lineWidth = 2 * dpr; ctx.beginPath(); ctx.moveTo(mx + tw / 2, ry); ctx.lineTo(Math.max(mx + tw / 2, end - 4 * dpr), ry); ctx.stroke(); }
        ctx.fillStyle = now ? "#fff" : mark === 0 ? "#5a1f24" : mark > 0 ? "#1c4a41" : "#0e080c";
        rounded(ctx, mx - tw / 2, ry - size * 0.6, tw, size * 1.2, 4 * dpr); ctx.fill();
        ctx.fillStyle = now ? "#1a1014" : colors[it.string]; ctx.font = `800 ${size}px sans-serif`; ctx.fillText(text, mx, ry + 0.5 * dpr);
      }
      const f = m.items.length === 1 ? m.items[0].finger : 0;
      if (f) { ctx.fillStyle = FINGER_COLORS[f]; ctx.font = `800 ${11 * dpr}px sans-serif`; ctx.fillText(String(f), mx, y + h - 6 * dpr); }
    }
    ctx.restore(); ctx.globalAlpha = 1; ctx.textBaseline = "alphabetic";
  }

  window.RHStage = { drawTab, drawVenue, drawGuitarist, drawFrettingHand, drawPickingHand, FINGER_COLORS };
})();
