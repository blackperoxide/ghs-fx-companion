"use strict";

/* ============================================================
   Riff House 3D view - an original guitar with both hands playing the
   chart, seen from any angle (drag to turn, scroll or pinch to zoom).
   Loaded only when the view is chosen; if WebGL isn't there, load()
   rejects and the Play tab stays on the flat neck.
   Uses three.js r170 (MIT, see three.LICENSE.txt). Units are centimetres.

   World: the neck runs along x with the headstock to the right, low E on
   top (+y), and the strings facing the viewer (+z) - how a right-handed
   player looks from the front. All hand positions come from RHCoach.handAt.
   ============================================================ */

(function () {
  const SCALE = 64.8, NUT_X = 34;                       // string length, and where the nut sits
  const fretDist = (f) => SCALE * (1 - Math.pow(2, -f / 12));
  const wireX = (f) => NUT_X - fretDist(f);             // fractional frets work too
  const fingerX = (f) => f <= 0 ? wireX(0) : wireX(f) + (wireX(Math.max(0, f - 1)) - wireX(f)) * 0.3; // just behind the wire
  const BRIDGE_X = NUT_X - SCALE, BOARD_END = wireX(22) - 0.8;
  const STRING_Z = 0.42;
  const FINGER_COLORS = [0, 0x6fd3ff, 0xffd23f, 0xff8a70, 0xc9a6ff];
  const VIEWS = {
    full: { pos: [2, 3, 78], at: [2, 0, 0], up: [0, 1, 0] },
    neck: { pos: [12, -8, 30], at: [14, -1, 0], up: [0, 1, 0], follow: 1 },
    pick: { pos: [3, -13, 17], at: [-18, 0.5, 1], up: [0, 1, 0] },
    player: { pos: [4, 25, 21], at: [7, -2, 0], up: [0, 0, 1] },
  };

  let THREE = null, S = null;

  async function load() {
    if (!THREE) THREE = await import("./three.module.min.js");
    return true;
  }

  function mount(holder) {
    if (S) { if (S.canvas.parentElement !== holder) holder.prepend(S.canvas); return; }
    const renderer = new THREE.WebGLRenderer({ antialias: true, alpha: false, powerPreference: "low-power" });
    renderer.setPixelRatio(Math.min(2, window.devicePixelRatio || 1));
    renderer.shadowMap.enabled = true; renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    renderer.toneMapping = THREE.ACESFilmicToneMapping; renderer.toneMappingExposure = 1.15;
    const canvas = renderer.domElement; canvas.className = "rh-gl"; holder.prepend(canvas);
    const scene = new THREE.Scene(); scene.background = new THREE.Color(0x1d1016);
    const camera = new THREE.PerspectiveCamera(34, 2, 1, 400);
    scene.add(new THREE.HemisphereLight(0xffe9d6, 0x3a2030, 1.5));
    const key = new THREE.DirectionalLight(0xfff1dc, 2.6); key.position.set(-14, 34, 46); key.castShadow = true;
    key.shadow.mapSize.set(1024, 1024); Object.assign(key.shadow.camera, { left: -48, right: 48, top: 26, bottom: -26, near: 5, far: 130 }); key.shadow.bias = -0.0008; key.shadow.normalBias = 0.05;
    const rim = new THREE.DirectionalLight(0x7fb8ff, 1.3); rim.position.set(30, -12, -30);
    scene.add(key, rim);
    S = { renderer, canvas, scene, camera, strings: 0, view: "full", offset: new THREE.Vector3(), at: new THREE.Vector3(), up: new THREE.Vector3(0, 1, 0), goal: null, followX: 14, user: false };
    buildGuitar(6);
    S.fret = buildFrettingHand(); S.pick = buildPickingHand();
    setView("full", true);
    controls(canvas);
  }

  /* ---------------- small mesh helpers ---------------- */

  const mat = (color, rough, metal) => new THREE.MeshStandardMaterial({ color, roughness: rough == null ? 0.6 : rough, metalness: metal || 0 });
  function mesh(geo, m, x, y, z, parent) {
    const o = new THREE.Mesh(geo, m); o.position.set(x || 0, y || 0, z || 0); o.castShadow = o.receiveShadow = true;
    (parent || S.guitar).add(o); return o;
  }
  /** A tapered bone between two joints, re-aimed every frame. */
  function bone(m, r0, r1, parent) {
    const o = new THREE.Mesh(new THREE.CylinderGeometry(r1, r0, 1, 14, 1), m), a = new THREE.Mesh(new THREE.SphereGeometry(r0, 14, 10), m), b = new THREE.Mesh(new THREE.SphereGeometry(r1, 14, 10), m);
    [o, a, b].forEach((q) => { q.castShadow = q.receiveShadow = true; parent.add(q); });
    const up = new THREE.Vector3(0, 1, 0), d = new THREE.Vector3();
    return (p, q) => {
      d.subVectors(q, p); const len = Math.max(0.001, d.length());
      o.position.addVectors(p, q).multiplyScalar(0.5); o.scale.set(1, len, 1); o.quaternion.setFromUnitVectors(up, d.divideScalar(len));
      a.position.copy(p); b.position.copy(q);
    };
  }

  /* ---------------- the guitar (own design) ---------------- */

  function stringY(s, x) { // spacing widens from nut to bridge
    const n = S.strings, k = (NUT_X - x) / SCALE, half = (n === 4 ? 1.6 : 1.78) + (n === 4 ? 1.0 : 0.85) * k;
    return half - (s / (n - 1)) * 2 * half; // low string on top
  }

  function buildGuitar(n) {
    if (S.guitar) { S.scene.remove(S.guitar); S.guitar.traverse((o) => { if (o.geometry) o.geometry.dispose(); }); }
    S.strings = n; S.guitar = new THREE.Group(); S.scene.add(S.guitar);
    const body = mat(0x1d6f78, 0.3, 0.3), dark = mat(0x18130f, 0.5), metal = mat(0xd6d2ca, 0.25, 0.9), maple = mat(0xc98d4f, 0.45), wood = mat(0x4a2a1c, 0.55), pearl = mat(0xf2e6cf, 0.35);

    const sh = new THREE.Shape(); // two soft horns, a deep lower bout
    sh.moveTo(-1, 3.4); sh.bezierCurveTo(1, 5.5, 6.5, 8.6, 5.2, 11); sh.bezierCurveTo(3.4, 13.4, -4, 10.6, -9.5, 11.2);
    sh.bezierCurveTo(-17, 12.2, -19, 16.6, -28, 16); sh.bezierCurveTo(-41, 14.8, -43.5, 6, -43, -1.5); sh.bezierCurveTo(-42.4, -11, -36, -17, -27, -16.4);
    sh.bezierCurveTo(-18.5, -15.8, -16.5, -11.4, -10, -10.8); sh.bezierCurveTo(-5, -10.4, -1.2, -12.4, 1.4, -10.4); sh.bezierCurveTo(3.4, -8.4, 0.2, -5.4, -1, -3.4); sh.closePath();
    const bg = new THREE.ExtrudeGeometry(sh, { depth: 3.2, bevelEnabled: true, bevelSize: 0.7, bevelThickness: 0.6, bevelSegments: 5, curveSegments: 28 });
    mesh(bg, body, 0, 0, -4.7);
    const guard = new THREE.Shape(); guard.moveTo(-5, -3.6); guard.bezierCurveTo(-8, -9.6, -16, -9, -20, -12.2); guard.bezierCurveTo(-27, -14.6, -34, -12, -33.5, -7); guard.bezierCurveTo(-32, -3.4, -26, -4.2, -20, -3.8); guard.closePath();
    mesh(new THREE.ExtrudeGeometry(guard, { depth: 0.12, bevelEnabled: false, curveSegments: 20 }), pearl, 0, 0, -0.9);

    // neck: rounded back, dark board with real fret spacing
    const len = NUT_X - BOARD_END;
    const prof = new THREE.Shape(); prof.moveTo(0, -2.25); prof.bezierCurveTo(2.7, -2.3, 2.7, 2.3, 0, 2.25); prof.closePath();
    const back = mesh(new THREE.ExtrudeGeometry(prof, { depth: len, bevelEnabled: false, curveSegments: 24 }), maple, BOARD_END, 0, -0.5);
    back.rotation.y = Math.PI / 2; // profile's x becomes depth behind the board
    const board = new THREE.Shape(); board.moveTo(NUT_X, 2.2); board.lineTo(NUT_X, -2.2); board.lineTo(BOARD_END, -2.8); board.lineTo(BOARD_END, 2.8); board.closePath();
    mesh(new THREE.ExtrudeGeometry(board, { depth: 0.5, bevelEnabled: false }), wood, 0, 0, -0.5);
    for (let f = 1; f <= 22; f++) { const w = mesh(new THREE.CylinderGeometry(0.1, 0.1, 4.5 + 1.1 * fretDist(f) / fretDist(22), 8), metal, wireX(f), 0, 0.03); w.scale.x = 1; }
    mesh(new THREE.BoxGeometry(0.45, 4.5, 0.85), pearl, NUT_X + 0.2, 0, -0.05);
    [3, 5, 7, 9, 12, 15, 17, 19, 21].forEach((f) => (f === 12 ? [-1.1, 1.1] : [0]).forEach((y) => { const d = mesh(new THREE.CylinderGeometry(0.34, 0.34, 0.04, 18), pearl, (wireX(f) + wireX(f - 1)) / 2, y, 0.015); d.rotation.x = Math.PI / 2; }));
    [3, 5, 7, 9, 12, 15, 17, 19].forEach((f) => { const t = label(String(f)); t.position.set((wireX(f) + wireX(f - 1)) / 2, 4, 0.6); S.guitar.add(t); });

    const head = new THREE.Shape(); head.moveTo(0, 2.1); head.bezierCurveTo(3, 2.6, 4, 5, 8, 4.7); head.lineTo(17, 2.6); head.bezierCurveTo(19.4, 1.6, 18.6, -1.6, 16, -2); head.lineTo(4, -3.2); head.bezierCurveTo(2, -3.4, 1, -2.3, 0, -2.1); head.closePath();
    const hd = mesh(new THREE.ExtrudeGeometry(head, { depth: 1.2, bevelEnabled: true, bevelSize: 0.15, bevelThickness: 0.15, bevelSegments: 2 }), body, NUT_X + 0.4, 0, -1.7); hd.rotation.y = 0.1;

    // hardware
    [-15.2, -24.5].forEach((x) => { mesh(new THREE.BoxGeometry(3.6, 8.4, 1), dark, x, 0, -0.45); for (let s = 0; s < n; s++) { const p = mesh(new THREE.CylinderGeometry(0.24, 0.24, 0.1, 12), metal, x, stringY(s, x), 0.09); p.rotation.x = Math.PI / 2; } });
    mesh(new THREE.BoxGeometry(2.6, 8, 0.8), metal, BRIDGE_X - 0.6, 0, -0.35);
    [[-25, -10.2], [-29.6, -9.2]].forEach(([x, y]) => { const k = mesh(new THREE.CylinderGeometry(1.05, 1.2, 1.2, 22), dark, x, y, -0.2); k.rotation.x = Math.PI / 2; });

    // Glowing dots: where the notes are when the hands are hidden, and where you just tapped.
    S.dots = Array.from({ length: n + 1 }, () => { const d = new THREE.Mesh(new THREE.SphereGeometry(0.62, 20, 14), new THREE.MeshBasicMaterial({ color: 0x7ff0dc, transparent: true, depthTest: false })); d.scale.z = 0.5; d.renderOrder = 5; d.visible = false; S.guitar.add(d); return d; });
    S.str = [];
    for (let s = 0; s < n; s++) {
      const y0 = stringY(s, NUT_X), y1 = stringY(s, BRIDGE_X), r = (n === 4 ? 0.1 : 0.062) - s * (n === 4 ? 0.014 : 0.008);
      const set = bone(metal, r, r, S.guitar), tone = new THREE.MeshBasicMaterial({ color: 0xffffff }), hot = bone(tone, r * 1.9, r * 1.9, S.guitar);
      set(new THREE.Vector3(NUT_X, y0, STRING_Z), new THREE.Vector3(BRIDGE_X, y1, STRING_Z));
      const post = [NUT_X + 4 + s * (12 / n), 2.6 - s * 0.35];
      bone(metal, r, r, S.guitar)(new THREE.Vector3(NUT_X, y0, STRING_Z), new THREE.Vector3(post[0], post[1] * (n === 4 ? 0.9 : 1), -0.2));
      const peg = mesh(new THREE.CylinderGeometry(0.32, 0.32, 1.1, 12), metal, post[0], post[1], -0.3); peg.rotation.x = Math.PI / 2;
      mesh(new THREE.SphereGeometry(0.75, 14, 10), metal, post[0] + 0.3, 6.2 - s * 0.36, -1.1).scale.set(1, 0.8, 0.45);
      S.str.push({ hot, tone });
    }
  }

  function label(text) {
    const c = document.createElement("canvas"); c.width = c.height = 64; const x = c.getContext("2d");
    x.font = "700 42px sans-serif"; x.textAlign = "center"; x.textBaseline = "middle"; x.fillStyle = "#f2e6cf"; x.fillText(text, 32, 34);
    const sp = new THREE.Sprite(new THREE.SpriteMaterial({ map: new THREE.CanvasTexture(c), transparent: true, depthWrite: false })); sp.scale.set(2.1, 2.1, 1); return sp;
  }

  /* ---------------- hands ---------------- */

  const skin = () => new THREE.MeshStandardMaterial({ color: 0xc98a6b, roughness: 0.62 });
  const V = (x, y, z) => new THREE.Vector3(x, y, z);

  /** Middle joint of a two-bone chain a->?->c that bows toward pole; stretches if out of reach. */
  function elbow(a, c, l1, l2, pole) {
    const d = new THREE.Vector3().subVectors(c, a), dist = Math.max(0.01, d.length()), reach = Math.min(dist, (l1 + l2) * 0.999);
    d.divideScalar(dist);
    const k = (l1 * l1 - l2 * l2 + reach * reach) / (2 * reach), h = Math.sqrt(Math.max(0, l1 * l1 - k * k));
    const n = pole.clone().addScaledVector(d, -pole.dot(d)).normalize();
    return a.clone().addScaledVector(d, k * dist / reach).addScaledVector(n, h);
  }

  function buildFrettingHand() {
    const g = new THREE.Group(); S.scene.add(g);
    const m = skin(), size = [[4.7, 2.9, 2.1, 0.86], [5.1, 3.2, 2.2, 0.88], [4.8, 3.0, 2.15, 0.83], [4.1, 2.5, 1.9, 0.72]];
    const fingers = size.map(([a, b, c, r], i) => {
      const tipMat = mat(FINGER_COLORS[i + 1], 0.45);
      const tip = new THREE.Mesh(new THREE.SphereGeometry(r * 0.8, 18, 12), tipMat); tip.castShadow = true; g.add(tip);
      return { a, b, c, r, tip, tipMat, meta: bone(m, 1.25, r * 1.14, g), p1: bone(m, r * 1.08, r * 0.95, g), p2: bone(m, r * 0.95, r * 0.84, g), p3: bone(m, r * 0.84, r * 0.72, g) };
    });
    return { g, fingers, thumb: [bone(m, 1.35, 1.1, g), bone(m, 1.1, 0.95, g), bone(m, 0.95, 0.85, g)], arm: bone(m, 3.5, 2.05, g), palm: bone(m, 1.9, 1.5, g), palm2: bone(m, 1.8, 1.4, g) };
  }

  function poseFrettingHand(hand, bend) {
    const h = S.fret;
    const base = fingerX(hand.hand), far = fingerX(hand.hand + 3), slope = (far - base) / 3;
    // Knuckles spread a little less than the frets do low on the neck, and never bunch up high on it.
    const step = -Math.max(1.75, Math.min(2.5, -slope * 0.85)), mid = (base + far) / 2;
    const wrist = V(mid + 1.2, -13.6, -3.6), active = hand.fingers.find((f) => f.string != null && f.press > 0.5);
    const homeString = active ? active.string : (S.strings - 1) / 2;
    h.fingers.forEach((f, i) => {
      const src = hand.fingers[i], down = Math.max(0, Math.min(1, src.press)), x = fingerX(src.fret);
      const st = src.string == null ? homeString : src.string;
      const barre = src.span && down > 0.5, yString = stringY(barre ? src.span[0] : st, x);
      const press = src.string == null ? 0 : down;
      const tip = V(x, yString + (barre ? 0.5 : 0) + (bend && src.string != null ? bend : 0) - (1 - press) * 0.9, STRING_Z + 0.42 + (1 - press) * 1.7);
      const dir = barre ? V(0, -0.98, 0.16) : V(0.05, -0.42, 0.9); dir.normalize();
      const mcp = V(mid + step * (i - 1.5), -6.9 - (i === 3 ? 0.5 : i === 0 ? 0.15 : 0), 0.7 - Math.abs(i - 1.2) * 0.25);
      const dip = tip.clone().addScaledVector(dir, f.c), pip = elbow(mcp, dip, f.a, f.b, V(0, -0.35, 1));
      f.meta(V(wrist.x + step * (i - 1.5) * 0.55, wrist.y + 1.2, wrist.z), mcp); f.p1(mcp, pip); f.p2(pip, dip); f.p3(dip, tip);
      f.tip.position.copy(tip).addScaledVector(dir, 0.12); f.tipMat.emissive.setHex(press > 0.8 ? FINGER_COLORS[i + 1] : 0); f.tipMat.emissiveIntensity = 0.45;
    });
    const l = h.fingers.length, k0 = V(mid + step * -1.5, -8.6, -0.6), k1 = V(mid + step * (l - 2.5), -9, -0.8);
    h.palm(V(wrist.x + 0.9, wrist.y + 0.6, wrist.z + 0.4), k0); h.palm2(V(wrist.x - 0.9, wrist.y + 0.6, wrist.z + 0.4), k1);
    // Thumb rests behind the neck, roughly opposite finger 2.
    const tx = mid + step * -0.7, t0 = V(wrist.x + 1.6, wrist.y + 1.8, wrist.z - 0.2), t1 = V(tx + 2.2, -7.2, -4.4), t2 = V(tx + 1, -3.6, -4.7), t3 = V(tx, -0.6, -3.7);
    h.thumb[0](t0, t1); h.thumb[1](t1, t2); h.thumb[2](t2, t3);
    h.arm(V(wrist.x + 5, -40, -7), wrist);
  }

  function buildPickingHand() {
    const g = new THREE.Group(); S.scene.add(g);
    const m = skin(), rel = new THREE.Group(); g.add(rel);
    const chain = (pts, r) => pts.slice(1).forEach((p, i) => bone(m, r[i], r[i + 1], rel)(V(...pts[i]), V(...p)));
    // Joints relative to the pick's tip.
    chain([[-7.2, 6.6, 3.4], [-4.6, 3.6, 2.7], [-2.4, 2.0, 2.1], [0.1, 1.05, 1.55]], [1.45, 1.15, 0.98, 0.72]);                                 // thumb
    chain([[-8.2, 9.2, 3.9], [-2.9, 7.6, 4.9], [1.4, 5.2, 4.9], [1.5, 2.7, 3.2], [0.35, 1.35, 2.35]], [1.35, 1.05, 0.9, 0.8, 0.66]);         // index
    chain([[-8.8, 9.0, 3.8], [-4.2, 7.4, 5.2], [0.0, 4.4, 5.3], [-0.6, 2.0, 3.6], [-1.7, 1.2, 2.2]], [1.35, 1.05, 0.9, 0.8, 0.66]);
    chain([[-9.2, 8.4, 3.6], [-5.4, 6.7, 4.9], [-1.9, 3.4, 5.0], [-2.6, 1.2, 3.4], [-3.7, 0.9, 2.1]], [1.3, 1.0, 0.86, 0.76, 0.62]);
    chain([[-9.4, 7.6, 3.2], [-6.5, 5.6, 4.3], [-3.8, 2.6, 4.3], [-4.5, 0.8, 3.0], [-5.4, 0.7, 1.9]], [1.2, 0.9, 0.76, 0.66, 0.54]);
    chain([[-9.6, 8.6, 3.1], [-6.2, 5.0, 2.6]], [1.9, 1.7]);
    const ps = new THREE.Shape(); ps.moveTo(0, -0.1); ps.bezierCurveTo(0.6, 0.7, 1.2, 1.6, 1.05, 2.3); ps.bezierCurveTo(0.8, 2.8, -0.8, 2.8, -1.05, 2.3); ps.bezierCurveTo(-1.2, 1.6, -0.6, 0.7, 0, -0.1);
    const pk = new THREE.Mesh(new THREE.ExtrudeGeometry(ps, { depth: 0.12, bevelEnabled: false }), mat(0xffd23f, 0.4)); pk.rotation.set(1.05, 0.25, 0); pk.castShadow = true; rel.add(pk);
    return { g, rel, arm: bone(m, 3.7, 2.1, g), y: 0, z: 0 };
  }

  /* ---------------- camera ---------------- */

  function setView(name, now) {
    const v = VIEWS[name] || VIEWS.full; S.view = name; S.user = false;
    S.goal = { offset: V(...v.pos).sub(V(...v.at)), at: V(...v.at), up: V(...v.up) };
    if (now) { S.offset.copy(S.goal.offset); S.at.copy(S.goal.at); S.up.copy(S.goal.up); }
  }

  function controls(el) {
    const pts = new Map(); let spread = 0;
    const zoom = (k) => { S.goal = S.goal && !S.user ? { offset: S.offset.clone(), at: S.at.clone(), up: S.up.clone() } : S.goal; S.user = true; const o = S.goal ? S.goal.offset : S.offset; o.multiplyScalar(k); o.setLength(Math.max(9, Math.min(140, o.length()))); };
    el.addEventListener("pointerdown", (e) => { pts.set(e.pointerId, [e.clientX, e.clientY]); try { el.setPointerCapture(e.pointerId); } catch (err) { /* synthetic events */ } });
    let down = null; // a press that doesn't travel is a tap on the neck
    el.addEventListener("pointerdown", (e) => { down = pts.size === 1 && e.button === 0 ? [e.clientX, e.clientY] : null; });
    const up = (e) => {
      if (e.type === "pointerup" && down && Math.hypot(e.clientX - down[0], e.clientY - down[1]) < 5) { const p = spotAt(e.clientX, e.clientY); if (p && S.tap) { S.tapped = { ...p, at: performance.now() }; S.tap(p.string, p.fret); } }
      down = null; pts.delete(e.pointerId); spread = 0;
    };
    el.addEventListener("pointerup", up); el.addEventListener("pointercancel", up);
    el.addEventListener("pointermove", (e) => {
      const p = pts.get(e.pointerId); if (!p) return;
      if (down && pts.size === 1) { if (Math.hypot(e.clientX - down[0], e.clientY - down[1]) < 5) return; down = null; }
      const dx = e.clientX - p[0], dy = e.clientY - p[1]; pts.set(e.pointerId, [e.clientX, e.clientY]);
      if (pts.size === 2) { const [a, b] = Array.from(pts.values()), d = Math.hypot(a[0] - b[0], a[1] - b[1]); if (spread) zoom(spread / d); spread = d; return; }
      S.user = true; if (S.goal) { S.goal = null; }
      const right = new THREE.Vector3().crossVectors(S.up, S.offset).normalize();
      const q = new THREE.Quaternion().setFromAxisAngle(S.up, -dx * 0.008).multiply(new THREE.Quaternion().setFromAxisAngle(right, -dy * 0.008));
      S.offset.applyQuaternion(q); S.up.applyQuaternion(q).normalize();
    });
    el.addEventListener("wheel", (e) => { e.preventDefault(); zoom(Math.exp(e.deltaY * 0.0012)); }, { passive: false });
  }

  /** The string and fret under a point on the screen, or null off the board. */
  function spotAt(cx, cy) {
    const b = S.canvas.getBoundingClientRect(), ray = new THREE.Raycaster(), hit = new THREE.Vector3();
    ray.setFromCamera(new THREE.Vector2((cx - b.left) / b.width * 2 - 1, 1 - (cy - b.top) / b.height * 2), S.camera);
    if (!ray.ray.intersectPlane(new THREE.Plane(new THREE.Vector3(0, 0, 1), -STRING_Z), hit)) return null;
    if (hit.x > NUT_X + 3 || hit.x < BOARD_END) return null;
    let fret = 0; while (fret < 22 && hit.x < wireX(fret)) fret++;
    let string = 0; for (let s = 1; s < S.strings; s++) if (Math.abs(stringY(s, hit.x) - hit.y) < Math.abs(stringY(string, hit.x) - hit.y)) string = s;
    return Math.abs(stringY(string, hit.x) - hit.y) < 0.6 ? { string, fret } : null;
  }
  const spotX = (f) => f <= 0 ? NUT_X + 1.2 : (wireX(f) + wireX(f - 1)) / 2;

  /* ---------------- one frame ---------------- */

  /** st: { hand, moment, since, next, until, strings, colors, bottom (0-1 of the height kept clear for the tab) } */
  function render(st) {
    const w = S.canvas.parentElement.clientWidth, h = S.canvas.parentElement.clientHeight;
    if (!w || !h) return;
    if (S.w !== w || S.h !== h || S.bottom !== st.bottom) {
      S.w = w; S.h = h; S.bottom = st.bottom; S.renderer.setSize(w, h, false);
      S.camera.aspect = w / h; S.camera.setViewOffset(w, h, 0, Math.round(h * st.bottom / 2), w, h); S.camera.updateProjectionMatrix();
    }
    if (st.strings !== S.strings && (st.strings === 4 || st.strings === 6)) buildGuitar(st.strings);

    const m = st.moment, ringing = m && st.since < Math.max(0.15, m.dur);
    let bend = 0;
    if (ringing && m.items[0].flags & 8) bend = (m.items[0].string >= S.strings / 2 ? 0.55 : -0.55) * Math.min(1, st.since / Math.max(0.12, m.dur * 0.5));
    S.fret.g.visible = !!st.hand && st.hands !== false; S.pick.g.visible = st.hands !== false;
    if (st.hand) poseFrettingHand(st.hand, bend);

    S.str.forEach((s, i) => {
      const it = ringing ? m.items.find((q) => q.string === i) : null;
      s.tone.visible = !!it;
      if (!it) return;
      const x0 = it.fret > 0 ? wireX(it.fret) : NUT_X, amp = (m.palm ? 0.05 : 0.14) * Math.exp(-st.since * 3) * Math.sin(st.since * 140);
      s.tone.color.set(st.colors[i]);
      s.hot(V(x0, stringY(i, x0) + bend * (x0 < NUT_X ? 1 : 0), STRING_Z), V(BRIDGE_X, stringY(i, BRIDGE_X) + amp, STRING_Z + amp));
    });

    S.dots.forEach((d, i) => {
      const tap = i === S.strings, it = tap ? (S.tapped && performance.now() - S.tapped.at < 900 ? S.tapped : null) : st.spots && m ? m.items.find((q) => q.string === i) : null;
      d.visible = !!it && (tap || ringing || st.spots);
      if (!d.visible) return;
      const x = spotX(it.fret); d.position.set(x, stringY(it.string, x), STRING_Z + 0.35);
      d.material.color.set(tap ? 0xffffff : st.colors[i]); d.material.opacity = tap ? 1 - (performance.now() - S.tapped.at) / 1000 : ringing ? 1 : 0.55;
    });

    // Picking hand: waits beside the next string, crosses on the beat, follows through.
    const px = BRIDGE_X + (m && m.palm || (st.next && st.next.palm && st.until < 0.15) ? 7.5 : 12.5);
    const sides = (mm) => { const ys = mm.items.map((q) => stringY(q.string, px)), hi = Math.max(...ys) + 0.55, lo = Math.min(...ys) - 0.55; return mm.stroke === "U" ? [lo, hi] : [hi, lo]; };
    let ty = S.pick.y;
    if (m && m.stroke && st.since < 0.3) { const [a, b] = sides(m); ty = a + (b - a) * Math.min(1, st.since / 0.05); }
    if (st.next && st.next.stroke && st.until < 0.22 && !(m && m.stroke && st.since < 0.06)) { const k = 1 - st.until / 0.22; ty = ty + (sides(st.next)[0] - ty) * k; }
    S.pick.y += (ty - S.pick.y) * 0.6;
    S.pick.x = S.pick.x == null ? px : S.pick.x + (px - S.pick.x) * 0.2;
    S.pick.rel.position.set(S.pick.x, S.pick.y, STRING_Z - 0.05);
    S.pick.arm(V(S.pick.x - 34, 30, 3), V(S.pick.x - 9.4, S.pick.y + 8.6, STRING_Z + 3.5));

    // Camera eases to the chosen view; Neck follows the hand up and down.
    if (S.goal) {
      const v = VIEWS[S.view], at = S.goal.at.clone();
      if (v && v.follow && st.hand && !S.user) { S.followX += (fingerX(st.hand.hand + 1.5) - S.followX) * 0.05; at.x = S.followX; }
      S.at.lerp(at, 0.12); S.offset.lerp(S.goal.offset, 0.12); S.up.lerp(S.goal.up, 0.12).normalize();
    }
    // Fit narrow windows: back away so the framing keeps its width.
    const fit = Math.max(1, 1.9 / S.camera.aspect);
    S.camera.up.copy(S.up); S.camera.position.copy(S.offset).multiplyScalar(fit).add(S.at); S.camera.lookAt(S.at);
    S.renderer.render(S.scene, S.camera);
  }

  window.RH3D = { load, mount, render, setView, spotAt: (x, y) => spotAt(x, y), onTap(f) { if (S) S.tap = f; }, screenOf(string, fret) { const x = spotX(fret), v = V(x, stringY(string, x), STRING_Z).project(S.camera), b = S.canvas.getBoundingClientRect(); return [b.left + (v.x + 1) / 2 * b.width, b.top + (1 - v.y) / 2 * b.height]; }, show(on) { if (S) S.canvas.style.display = on ? "block" : "none"; }, get ready() { return !!S; }, get state() { return S; }, get T() { return THREE; }, fingerX, stringY: (s, x) => stringY(s, x) };
})();
