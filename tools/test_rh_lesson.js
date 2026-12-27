// node tools/test_rh_lesson.js
const assert = require("assert"), L = require("../Resources/webui/rh-lesson.js"), C = require("../Resources/webui/rh-coach.js");
const E = [40, 45, 50, 55, 59, 64]; let n = 0;
const ok = (name, f) => { f(); n++; console.log("ok   " + name); };
const plain = [[1, .4, 47], [1.5, .4, 48], [2, .4, 50]], real = [[1, .5, 52, 1, 7, 4, -1], [1.5, .2, 53, 1, 8, 1, -1], [2, .5, 45, 0, 5, 0, 0], [2, .5, 52, 1, 7, 0, 0]];
const posOf = (q) => ({ string: q[3], fret: q[4] });
ok("no edits: same notes, originals untouched", () => { const a = L.applyEdits(plain, {}, E); assert.deepEqual(a.map((q) => q.slice()), plain); a[0][2] = 1; assert.equal(plain[0][2], 47); });
ok("moving a note keeps its place in the file", () => { const a = L.applyEdits(plain, { 1: { t: 1.5, string: 2, fret: 3, midi: 53 } }, E); assert.deepEqual(a[1].slice(0, 5), [1.5, .4, 53, 2, 3]); assert(a[1].placed && a[1].index === 1 && !a[0].placed); });
ok("deleting a note keeps the other indexes right", () => { const a = L.applyEdits(plain, { 0: { t: 1, gone: true } }, E); assert.deepEqual(a.map((q) => q.index), [1, 2]); });
ok("an edit for a different note is ignored", () => assert.equal(L.applyEdits(plain, { 1: { t: 9, gone: true } }, E).length, 3));
ok("a changed tuning keeps the pitch, drops the fret", () => { const a = L.applyEdits(plain, { 1: { t: 1.5, string: 0, fret: 8, midi: 48 } }, [38, ...E.slice(1)]); assert.equal(a[1][2], 48); assert(!a[1].placed); });
ok("bad saved text is a clean start", () => { for (const t of ["", null, "{", "7", '{"edits":{"x":{},"1":{"string":99,"fret":1,"midi":2}}}']) assert.deepEqual(L.read(t).edits, {}); });
ok("lesson survives save and load", () => { const a = L.blank(); a.edits[2] = { t: 2, string: 1, fret: 5, midi: 50 }; a.videoOffset = -1.5; assert.deepEqual(L.read(JSON.stringify(a)), a); });
ok("guide slides into the next note, chords stay whole", () => { const g = L.guideRows(C.buildPlan(real, posOf)); assert.equal(g.length, 4); assert.deepEqual(g[0], [1, .5, 52, 1, 4, 53]); assert.equal(g[2][5], 0); });
ok("tap on a chord picks the string you tapped", () => { const m = C.buildPlan(real, posOf)[2]; assert.equal(L.noteToMove(m, 0)[2], 45); assert.equal(L.noteToMove(m, 4)[2], 52); });
ok("stepping walks every moment both ways", () => { const p = C.buildPlan(real, posOf); let t = 0, seen = []; while ((t = L.stepTime(p, t, 1)) != null) seen.push(t); assert.deepEqual(seen, [1, 1.5, 2]); assert.equal(L.stepTime(p, 2, -1), 1.5); assert.equal(L.stepTime(p, 1, -1), 1); });
ok("levels: separate part, one recording, none", () => {
  const mix = { song: .8, guide: .6 }, stems = { backing: true, part: true }, one = { backing: true, part: false }, none = { backing: false, part: false };
  assert.deepEqual(L.levels("original", mix, stems), { song: .8, part: .8, guide: 0 }); assert.deepEqual(L.levels("guide", mix, stems), { song: .8, part: 0, guide: .6 }); assert.deepEqual(L.levels("me", mix, stems), { song: .8, part: 0, guide: 0 });
  assert.deepEqual(L.levels("guide", mix, one), { song: 0, part: 0, guide: .6 }); assert.deepEqual(L.levels("both", mix, one), { song: .8, part: 0, guide: .6 });
  assert(!L.choices(one).me && L.choices(stems).me && !L.choices(none).original && L.choices(none).me); });
ok("video: small drift is steered, big drift jumps, ends rest", () => { const s = L.videoSync(10, 2, .5, 12.1, 60, true); assert(!s.seek && s.rate < .5 && s.rate > .45); assert(L.videoSync(10, 2, 1, 20, 60, true).seek); assert(!L.videoSync(1, -5, 1, 0, 60, true).run); assert(!L.videoSync(10, 0, 1, 10, 60, false).seek); });
console.log("\n" + n + " checks passed");
