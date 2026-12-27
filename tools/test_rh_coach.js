// Run: node tools/test_rh_coach.js
const C = require("../Resources/webui/rh-coach.js");
const assert = require("assert");
let n = 0; const t = (name, fn) => { fn(); n++; console.log("ok  " + name); };
const posOf = (x) => ({ string: x[3], fret: x[4] });
// [t, dur, midi, string, fret, flags, chord]
const line = (frets, string, gap, flags) => frets.map((f, i) => [i * gap, gap * 0.9, 45 + f, string, f, (flags || [])[i] || 0, -1]);
const fingers = (plan) => plan.map((m) => m.items.map((x) => x.finger).join("")).join(" ");
const noCrossing = (plan) => plan.every((m, i) => {
  if (!i) return true;
  const a = plan[i - 1].items[0], b = m.items[0];
  if (Math.abs(m.hand - plan[i - 1].hand) > 1 || !a.fret || !b.fret) return true;
  return b.fret > a.fret ? b.finger >= a.finger : b.fret < a.fret ? b.finger <= a.finger : true;
});

t("one finger per fret in position", () => assert.strictEqual(fingers(C.buildPlan(line([5, 6, 7, 8], 1, 0.2), posOf)), "1 2 3 4"));
t("7-8-10-11 with a slide keeps finger 1 down (as filmed)", () =>
  assert.strictEqual(fingers(C.buildPlan(line([7, 8, 10, 11], 1, 0.2, [4, 0, 1, 1]), posOf)), "1 1 3 4"));
t("the filmed lick keeps 1-1-3-4 inside a longer riff", () => {
  const cells = [[1, 7, 4], [1, 8, 0], [1, 10, 1], [1, 11, 1], [2, 9, 0], [2, 10, 1], [2, 12, 1], [3, 9, 0]];
  const plan = C.buildPlan(cells.map(([s, f, fl], i) => [i * 0.25, 0.2, 60, s, f, fl, -1]), posOf);
  assert.strictEqual(fingers(plan).slice(0, 7), "1 1 3 4", fingers(plan));
});
t("minor pentatonic box: hand stays at fret 5", () => {
  const notes = [[0, 5], [0, 8], [1, 5], [1, 7], [2, 5], [2, 7], [3, 5], [3, 7], [4, 5], [4, 8], [5, 5], [5, 8]].map(([s, f], i) => [i * 0.2, 0.18, 60, s, f, 0, -1]);
  const plan = C.buildPlan(notes, posOf);
  assert.ok(plan.every((m) => m.hand === 5), plan.map((m) => m.hand).join());
  assert.strictEqual(fingers(plan), "1 4 1 3 1 3 1 3 1 4 1 4");
});
t("random lines: legal fingers, no crossing, hand never below fret 1", () => {
  let seed = 7; const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  for (let k = 0; k < 200; k++) {
    const notes = Array.from({ length: 40 }, (_, i) => [i * 0.18, 0.15, 60, Math.floor(rnd() * 6), Math.floor(rnd() * 16), 0, -1]);
    const plan = C.buildPlan(notes, posOf);
    plan.forEach((m) => { const x = m.items[0]; assert.ok(x.fret === 0 ? x.finger === 0 : x.finger >= 1 && x.finger <= 4); assert.ok(m.hand >= 1); });
    assert.ok(noCrossing(plan));
  }
});
t("chords: G shape uses separate fingers, F is a barre, power chord is 1 and 3", () => {
  const chord = (frets) => frets.map((f, s) => f == null ? null : [0, 1, 60, s, f, 0, 0]).filter(Boolean);
  const g = C.buildPlan(chord([3, 2, 0, 0, 0, 3]), posOf)[0];
  const used = g.items.filter((x) => x.fret).map((x) => x.finger);
  assert.strictEqual(new Set(used).size, 3);
  const f = C.buildPlan(chord([1, 3, 3, 2, 1, 1]), posOf)[0].items.map((x) => x.finger).join("");
  assert.strictEqual(f, "134211");
  assert.strictEqual(C.buildPlan(chord([5, 7]), posOf)[0].items.map((x) => x.finger).join(""), "13");
});
t("hand motion: arrives on the note, moves continuously", () => {
  const plan = C.buildPlan(line([3, 5, 12, 10, 3], 2, 0.3), posOf);
  plan.forEach((m) => {
    const h = C.handAt(plan, m.t + 0.001), x = m.items[0], f = h.fingers[x.finger - 1];
    assert.ok(Math.abs(f.fret - x.fret) < 0.05 && f.string === x.string && f.press > 0.95, JSON.stringify(f));
  });
  let last = null;
  for (let s = -0.5; s < 2; s += 1 / 120) { const h = C.handAt(plan, s).hand; if (last != null) assert.ok(Math.abs(h - last) < 2.2, "jump " + (h - last)); last = h; }
});
t("strokes: hammer-ons aren't picked, fast notes alternate", () => {
  assert.strictEqual(C.buildPlan(line([5, 7, 5, 7], 0, 0.15), posOf).map((m) => m.stroke).join(""), "DUDU");
  assert.strictEqual(C.buildPlan(line([5, 7, 8], 0, 0.15, [0, 1, 1]), posOf).map((m) => m.stroke || "-").join(""), "D--");
});

const chart = { title: "Song", bpm: 120, notes: line(Array.from({ length: 40 }, (_, i) => 5 + (i % 4)), 1, 0.5), sections: [[0, "verse"], [10, "chorus"]] };
const run = (hit, extra) => { const marks = new Map(); chart.notes.forEach((x, i) => { const v = hit(i); if (v != null) marks.set(x, v); }); return C.summarize(Object.assign({ chart, marks, rate: 1, fromTop: true }, extra)); };
t("results: accuracy, stars, weakest section", () => {
  const s = run((i) => (i < 20 ? 2 : i % 2));
  assert.strictEqual(s.accuracy, 0.75); assert.strictEqual(s.stars, 3); assert.ok(s.complete);
  assert.strictEqual(s.weakest.name, "chorus"); assert.strictEqual(s.weakest.accuracy, 0.5);
});
t("a perfect run has no weakest section", () => assert.strictEqual(run(() => 2).weakest, null));
t("slower runs top out lower", () => { assert.strictEqual(C.starsFor(1, 1), 5); assert.strictEqual(C.starsFor(1, 0.8), 4); assert.strictEqual(C.starsFor(1, 0.5), 3); });
t("a chord counts as one strum", () => {
  const c = { bpm: 120, notes: [[0, 1, 60, 0, 1, 0, 0], [0, 1, 64, 1, 2, 0, 0], [1, 1, 60, 0, 1, 0, -1]] };
  assert.strictEqual(C.strums(c.notes).length, 2);
});
t("bests only go up; partial and assisted runs never set a song best", () => {
  const st = C.blankStats();
  assert.ok(C.record(st, "a", "A", run(() => 2)).newBest);
  assert.ok(!C.record(st, "a", "A", run((i) => i % 2)).newBest);
  assert.strictEqual(st.songs.a.stars, 5); assert.strictEqual(st.songs.a.plays, 2);
  const part = run((i) => (i >= 20 ? 1 : null), { fromTop: false });
  assert.ok(!part.complete);
  const r = C.record(st, "b", "B", part);
  assert.ok(!r.newBest); assert.deepStrictEqual(r.sections, ["chorus"]);
  C.record(st, "c", "C", run(() => 2), { assisted: true });
  assert.strictEqual(st.songs.c.best, null); assert.strictEqual(C.totalStars(st), 5);
});
t("broken save files start fresh instead of crashing", () => { ["", "nope", "null", "[]", '{"songs":3}'].forEach((x) => assert.deepStrictEqual(C.readStats(x).songs, {})); });
t("venues", () => { assert.strictEqual(C.venueFor(0).venue.id, "studio"); assert.strictEqual(C.venueFor(10).venue.id, "club"); assert.strictEqual(C.venueFor(99).next, null); });
t("songs without sections get 8-bar parts", () => assert.deepStrictEqual(C.sectionsOf({ bpm: 120, notes: chart.notes }).map((s) => s.name), ["Part 1", "Part 2"]));
t("low charts get a drop tuning that reaches them; strays don't", () => {
  const std = [40, 45, 50, 55, 59, 64], mk = (list) => list.map((m, i) => [i, 0.2, m]);
  assert.strictEqual(C.reachTuning(mk([40, 45, 52]), std), null);
  const c = C.reachTuning(mk([37, 37, 44, 49]), std);
  assert.strictEqual(c.name, "drop C#"); assert.deepStrictEqual(c.notes, [37, 44, 49, 54, 58, 63]);
  assert.strictEqual(C.reachTuning(mk([].concat(Array(5).fill(35), Array(3).fill(36), Array(77).fill(37), Array(43).fill(44))), std).name, "drop C#"); // a real chart
  assert.strictEqual(C.reachTuning(mk(Array(99).fill(45).concat([20])), std), null);
  assert.strictEqual(C.reachTuning(mk([34, 41]), std).name, "drop A#");
});
t("difficulty: fast is harder than slow", () => {
  const d = (gap) => C.difficulty(C.buildPlan(line(Array.from({ length: 80 }, (_, i) => 5 + (i % 4)), 1, gap), posOf)).level;
  assert.ok(d(0.08) > d(0.25) && d(0.25) >= d(1), [d(0.08), d(0.25), d(1)].join());
});
console.log("\n" + n + " checks passed");
