"use strict";

/* ============================================================
   Launchpad - Chords pane: rule-based chord pads (Source/ChordEngine.*).
   7 in-key chords, 6 borrowed colour chords, up to 16 Library pads
   from the user's own MIDI chord packs. Plays through one Rack slot.
   Defined first so the Flip block below can mount it into its pane.
   ============================================================ */

(function () {
  const KEYS = ["C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"];
  const VOICINGS = ["Close", "Open", "Close + bass"];

  // What each chord type sounds like - shown under the settings, for learning.
  const TYPE_HELP = [
    "Triad: root, 3rd, 5th. The plain, strong version of every chord.",
    "7th: adds the 7th. Instantly smoother - R&B, jazz, lo-fi.",
    "9th: 7th plus the 9th (the 2nd, an octave up). Lush, neo-soul.",
    "11th: stacks to the 11th. Where a natural 11 would clash with a major 3rd, the 3rd is dropped - an open, suspended sound.",
    "13th: the full stack, 5th left out to keep it clear. Gospel and jazz colour.",
    "sus2: the 3rd swapped for the 2nd. Neither major nor minor - airy, unresolved.",
    "sus4: the 3rd swapped for the 4th. Tension that wants to fall back to the triad.",
    "add9: triad plus the 9th, no 7th. Bright and modern - pop, worship, emo.",
    "6/9: triad plus 6th and 9th. Warm and finished - a classic final chord.",
  ];

  // Progression ideas, as built-in pad indices (0-6 in key, 7-12 colour).
  // Colour pads are, major keys: iv bVI bVII II bIII III; minor keys: IV V bII I II vii°.
  const PROGRESSIONS = {
    major: [
      { name: "Pop lift", pads: [0, 4, 5, 3] },
      { name: "Heartbreak", pads: [5, 3, 0, 4] },
      { name: "Soul turn", pads: [1, 4, 0, 5] },
      { name: "Doo-wop", pads: [0, 5, 3, 4] },
      { name: "Gospel walk", pads: [3, 2, 1, 0] },
      { name: "Minor four", pads: [0, 3, 7, 0] },
      { name: "Movie lift", pads: [0, 8, 9, 0] },
      { name: "Rock borrow", pads: [0, 9, 3, 0] },
      { name: "Secondary pull", pads: [0, 12, 5, 3] },
    ],
    minor: [
      { name: "Dark drive", pads: [0, 5, 2, 6] },
      { name: "Andalusian", pads: [0, 6, 5, 8] },
      { name: "Trap minor", pads: [0, 3, 5, 8] },
      { name: "Epic", pads: [0, 5, 6, 0] },
      { name: "Moody", pads: [0, 3, 4, 0] },
      { name: "Dorian lift", pads: [0, 7, 0, 7] },
      { name: "Neapolitan", pads: [0, 9, 8, 0] },
      { name: "Drill bounce", pads: [0, 6, 5, 6] },
      { name: "Lament", pads: [0, 12, 5, 8] },
    ],
  };

  // Computer keys: 1-7 in key, Q-Y colour, A-K then Z-, library.
  const KEYMAP = ["1", "2", "3", "4", "5", "6", "7", "q", "w", "e", "r", "t", "y",
    "a", "s", "d", "f", "g", "h", "j", "k", "z", "x", "c", "v", "b", "n", "m", ","];

  const CH = {
    state: null,
    strip: [],          // the progression being built / auditioned
    stripName: "Custom",
    capture: false,
    bars: 1,
    looping: false,
    held: new Set(),
    root: null,
  };
  window.CH = CH;

  const $ = (id) => document.getElementById(id);

  function option(value, text) {
    const o = document.createElement("option");
    o.value = String(value);
    o.textContent = text;
    return o;
  }

  function build(root) {
    root.innerHTML = `
      <div class="fl-row ch-settings">
        <label>Key <select id="chKey" class="select"></select></label>
        <label>Scale <select id="chScale" class="select"></select></label>
        <label>Chord <select id="chType" class="select"></select></label>
        <label>Voicing <select id="chVoicing" class="select"></select></label>
        <label>Octave <select id="chOctave" class="select"></select></label>
        <label title="Each chord picks the inversion closest to the last one, so changes move smoothly instead of jumping">
          <input type="checkbox" id="chSmooth" /> Smooth</label>
        <label>Velocity <input type="range" id="chVelocity" min="20" max="127" step="1" /></label>
      </div>
      <p class="muted small ch-help" id="chTypeHelp"></p>

      <div class="fl-row">
        <label>Play into <select id="chTarget" class="select"></select></label>
        <label title="Single notes from your MIDI keyboard play full chords on that slot: a scale note plays its chord, rooted where you pressed it. You still perform every change.">
          <input type="checkbox" id="chOneFinger" /> One-finger chords from my MIDI keyboard</label>
        <span class="fl-spacer"></span>
        <span class="ch-now"><span id="chNowName">--</span> <span id="chNowNotes" class="muted small"></span></span>
      </div>
      <p class="muted small ch-warn" id="chNoTarget">Pick a Rack slot with an instrument in "Play into" to hear the pads.</p>

      <div class="ch-section">
        <div class="ch-section-head"><span>In key</span><span class="muted small">keys 1-7</span></div>
        <div class="ch-pads ch-pads-7" id="chPadsKey"></div>
      </div>
      <div class="ch-section">
        <div class="ch-section-head"><span>Colour</span><span class="muted small">borrowed chords, keys Q-Y</span></div>
        <div class="ch-pads ch-pads-6" id="chPadsColour"></div>
      </div>
      <div class="ch-section">
        <div class="ch-section-head">
          <span>Library</span>
          <span class="muted small" id="chLibCount"></span>
          <span class="fl-spacer"></span>
          <button id="chImport" class="btn btn-ghost small" title="Pick MIDI files from a chord pack - notes that start together become one pad, voiced exactly as in the file">Import MIDI chords...</button>
          <button id="chClearLib" class="btn btn-ghost small">Clear</button>
        </div>
        <div class="ch-pads ch-pads-lib" id="chPadsLib"></div>
      </div>

      <div class="ch-section">
        <div class="ch-section-head"><span>Progression</span><span class="muted small">pick an idea, or turn on Capture and press pads</span></div>
        <div class="ch-chips" id="chProgIdeas"></div>
        <div class="fl-row">
          <div class="ch-strip" id="chStrip"></div>
          <span class="fl-spacer"></span>
          <label title="Pressing a pad adds it to the progression"><input type="checkbox" id="chCapture" /> Capture</label>
          <button id="chStripClear" class="btn btn-ghost small">Clear</button>
          <label>Bars each <select id="chBars" class="select"></select></label>
          <button id="chLoop" class="btn btn-ghost small">Play loop</button>
          <button id="chExport" class="btn btn-ghost small">Export MIDI...</button>
        </div>
        <p class="muted small" id="chTempo"></p>
      </div>
    `;

    KEYS.forEach((k, i) => $("chKey").appendChild(option(i, k)));
    VOICINGS.forEach((v, i) => $("chVoicing").appendChild(option(i, v)));
    for (let o = 1; o <= 6; o++) $("chOctave").appendChild(option(o, String(o)));
    [1, 2, 4].forEach((b) => $("chBars").appendChild(option(b, String(b))));
  }

  /* ---------------- settings ---------------- */

  async function sendSettings(partial) {
    const st = await callNative("chSetSettings", partial);
    if (st) { CH.state = st; render(); }
  }

  function wire() {
    $("chKey").addEventListener("change", (e) => sendSettings({ root: parseInt(e.target.value, 10) }));
    $("chScale").addEventListener("change", (e) => {
      const wasMinor = CH.state && CH.state.family === "minor";
      sendSettings({ scale: parseInt(e.target.value, 10) }).then(() => {
        // Built-in progression ideas are per family; switching family clears a picked idea.
        if (CH.state && (CH.state.family === "minor") !== wasMinor && CH.stripName !== "Custom") setStrip([], "Custom");
      });
    });
    $("chType").addEventListener("change", (e) => sendSettings({ chordType: parseInt(e.target.value, 10) }));
    $("chVoicing").addEventListener("change", (e) => sendSettings({ voicing: parseInt(e.target.value, 10) }));
    $("chOctave").addEventListener("change", (e) => sendSettings({ octave: parseInt(e.target.value, 10) }));
    $("chSmooth").addEventListener("change", (e) => sendSettings({ smooth: e.target.checked }));
    $("chVelocity").addEventListener("change", (e) => sendSettings({ velocity: parseInt(e.target.value, 10) }));

    $("chTarget").addEventListener("change", async (e) => {
      await callNative("chSetTargetSlot", parseInt(e.target.value, 10));
      await refresh();
    });
    $("chOneFinger").addEventListener("change", (e) => callNative("chSetOneFinger", e.target.checked));

    $("chImport").addEventListener("click", async () => {
      const st = await callNative("chImportLibrary");
      if (st) { CH.state = st; render(); }
    });
    $("chClearLib").addEventListener("click", async () => {
      releaseAll();
      const libStart = CH.state ? CH.state.numBuiltInPads : 13;
      setStrip(CH.strip.filter((p) => p < libStart), CH.stripName);
      const st = await callNative("chClearLibrary");
      if (st) { CH.state = st; render(); }
    });

    $("chCapture").addEventListener("change", (e) => { CH.capture = e.target.checked; });
    $("chStripClear").addEventListener("click", () => { stopLoop(); setStrip([], "Custom"); });
    $("chBars").addEventListener("change", (e) => {
      CH.bars = parseInt(e.target.value, 10) || 1;
      if (CH.looping) startLoop();
    });
    $("chLoop").addEventListener("click", () => (CH.looping ? stopLoop() : startLoop()));
    $("chExport").addEventListener("click", async () => {
      if (CH.strip.length === 0) return;
      await callNative("chExportMidi", CH.strip, CH.bars, CH.stripName);
    });

    document.addEventListener("keydown", onKey);
    document.addEventListener("keyup", onKey);
    window.addEventListener("blur", releaseAll);
  }

  /* ---------------- pads ---------------- */

  function press(pad) {
    if (CH.held.has(pad)) return;
    CH.held.add(pad);
    callNative("chPadDown", pad);
    if (CH.capture && CH.strip.length < 8) setStrip(CH.strip.concat([pad]), "Custom");
  }

  function release(pad) {
    if (!CH.held.has(pad)) return;
    CH.held.delete(pad);
    callNative("chPadUp", pad);
  }

  function releaseAll() {
    CH.held.forEach((p) => callNative("chPadUp", p));
    CH.held.clear();
  }

  function padButton(pad) {
    const el = document.createElement("button");
    el.className = "ch-pad ch-" + pad.kind;
    el.dataset.pad = String(pad.index);
    el.title = (pad.notes || []).join("  ");
    const num = document.createElement("span");
    num.className = "ch-pad-num";
    num.textContent = pad.numeral;
    const name = document.createElement("span");
    name.className = "ch-pad-name";
    name.textContent = pad.name;
    const key = document.createElement("span");
    key.className = "ch-pad-key";
    key.textContent = (KEYMAP[pad.index] || "").toUpperCase();
    el.append(num, name, key);

    el.addEventListener("pointerdown", (e) => {
      if (e.button !== 0) return;
      e.preventDefault();
      el.setPointerCapture(e.pointerId);
      press(pad.index);
    });
    const up = () => release(pad.index);
    el.addEventListener("pointerup", up);
    el.addEventListener("pointercancel", up);
    el.addEventListener("lostpointercapture", up);

    if (pad.kind === "library") {
      const x = document.createElement("span");
      x.className = "ch-pad-remove";
      x.textContent = "✕";
      x.title = "Remove from Library";
      x.addEventListener("pointerdown", (e) => e.stopPropagation());
      x.addEventListener("click", async (e) => {
        e.stopPropagation();
        releaseAll();
        const libIndex = pad.index - CH.state.numBuiltInPads;
        // Library pads after this one shift down by one.
        setStrip(CH.strip.filter((p) => p !== pad.index).map((p) => (p > pad.index ? p - 1 : p)), CH.stripName);
        const st = await callNative("chRemoveLibraryPad", libIndex);
        if (st) { CH.state = st; render(); }
      });
      el.appendChild(x);
    }
    return el;
  }

  function onKey(e) {
    if (!CH.root || !CH.root.classList.contains("on") || CH.root.offsetParent === null) return;
    if (e.metaKey || e.ctrlKey || e.altKey) return;
    const tag = (e.target && e.target.tagName) || "";
    if (tag === "INPUT" || tag === "SELECT" || tag === "TEXTAREA") return;
    const pad = KEYMAP.indexOf(e.key.toLowerCase());
    if (pad < 0 || !CH.state || !CH.state.pads.some((p) => p.index === pad)) return;
    e.preventDefault();
    if (e.type === "keydown") { if (!e.repeat) press(pad); } else release(pad);
  }

  /* ---------------- progression ---------------- */

  function padByIndex(i) {
    return CH.state ? CH.state.pads.find((p) => p.index === i) : null;
  }

  function setStrip(pads, name) {
    CH.strip = pads.slice(0, 8);
    CH.stripName = name;
    renderStrip();
    if (CH.state) renderIdeas();
    if (CH.looping) (CH.strip.length ? startLoop() : stopLoop());
  }

  function renderStrip() {
    const wrap = $("chStrip");
    wrap.innerHTML = "";
    if (CH.strip.length === 0) {
      const empty = document.createElement("span");
      empty.className = "muted small";
      empty.textContent = "No chords yet.";
      wrap.appendChild(empty);
    }
    CH.strip.forEach((i, step) => {
      const p = padByIndex(i);
      const chip = document.createElement("span");
      chip.className = "ch-step" + (p ? " ch-" + p.kind : "");
      chip.dataset.step = String(step);
      chip.textContent = p ? p.name : "?";
      chip.title = p ? p.numeral + "  " + (p.notes || []).join(" ") : "";
      wrap.appendChild(chip);
    });
    $("chLoop").textContent = CH.looping ? "Stop loop" : "Play loop";
    $("chLoop").disabled = CH.strip.length === 0;
    $("chExport").disabled = CH.strip.length === 0;
  }

  function startLoop() {
    if (CH.strip.length === 0) return;
    CH.looping = true;
    callNative("chPlayProgression", CH.strip, CH.bars);
    renderStrip();
  }

  function stopLoop() {
    CH.looping = false;
    callNative("chStopProgression");
    renderStrip();
  }

  function renderIdeas() {
    const wrap = $("chProgIdeas");
    wrap.innerHTML = "";
    const ideas = PROGRESSIONS[CH.state.family] || [];
    ideas.forEach((idea) => {
      const b = document.createElement("button");
      b.className = "btn btn-ghost small ch-chip" + (CH.stripName === idea.name ? " on" : "");
      b.textContent = idea.name;
      b.title = idea.pads.map((i) => { const p = padByIndex(i); return p ? p.numeral : "?"; }).join(" - ");
      b.addEventListener("click", () => { setStrip(idea.pads, idea.name); renderIdeas(); });
      wrap.appendChild(b);
    });
  }

  /* ---------------- render ---------------- */

  function render() {
    const st = CH.state;
    if (!st) return;

    const scaleSel = $("chScale");
    if (scaleSel.options.length !== st.scales.length) {
      scaleSel.innerHTML = "";
      st.scales.forEach((s, i) => scaleSel.appendChild(option(i, s)));
    }
    const typeSel = $("chType");
    if (typeSel.options.length !== st.chordTypes.length) {
      typeSel.innerHTML = "";
      st.chordTypes.forEach((t, i) => typeSel.appendChild(option(i, t)));
    }
    $("chKey").value = String(st.root);
    scaleSel.value = String(st.scale);
    typeSel.value = String(st.chordType);
    $("chVoicing").value = String(st.voicing);
    $("chOctave").value = String(st.octave);
    $("chSmooth").checked = !!st.smooth;
    $("chVelocity").value = String(st.velocity);
    $("chOneFinger").checked = !!st.oneFinger;
    $("chBars").value = String(CH.bars);
    $("chTypeHelp").textContent = TYPE_HELP[st.chordType] || "";

    const target = $("chTarget");
    target.innerHTML = "";
    target.appendChild(option(-1, "None"));
    (st.slots || []).forEach((s) => target.appendChild(option(s.index, "Slot " + (s.index + 1) + (s.name ? ": " + s.name : " (empty)"))));
    target.value = String(st.targetSlot);
    const targetSlot = (st.slots || []).find((s) => s.index === st.targetSlot);
    $("chNoTarget").style.display = targetSlot && targetSlot.name ? "none" : "";

    const fill = (id, kind) => {
      const wrap = $(id);
      wrap.innerHTML = "";
      st.pads.filter((p) => p.kind === kind).forEach((p) => wrap.appendChild(padButton(p)));
    };
    fill("chPadsKey", "diatonic");
    fill("chPadsColour", "colour");
    fill("chPadsLib", "library");
    const libCount = st.pads.filter((p) => p.kind === "library").length;
    $("chLibCount").textContent = libCount + " / " + st.maxLibraryPads + (libCount ? " - keys A-K, Z-," : "");
    $("chClearLib").disabled = libCount === 0;
    if (libCount === 0) {
      const hint = document.createElement("span");
      hint.className = "muted small";
      hint.textContent = "Import MIDI files from your chord packs - each chord becomes a pad, voiced as in the file.";
      $("chPadsLib").appendChild(hint);
    }

    $("chTempo").textContent = "Loop and export use the host tempo (" + Math.round(st.hostBpm || 120)
      + " BPM). The loop runs free - it isn't locked to your DAW's bar lines, so record your own performance for the real take.";

    renderIdeas();
    renderStrip();
  }

  function onLive(live) {
    if (!live || !CH.root) return;
    const mask = live.padMask || 0;
    CH.root.querySelectorAll(".ch-pad").forEach((el) => {
      el.classList.toggle("sounding", (mask & (1 << parseInt(el.dataset.pad, 10))) !== 0);
    });
    CH.root.querySelectorAll(".ch-step").forEach((el) => {
      el.classList.toggle("playing", parseInt(el.dataset.step, 10) === live.loopStep);
    });
    if (live.lastName) {
      $("chNowName").textContent = live.lastName;
      $("chNowNotes").textContent = (live.lastNotes || []).join(" ");
    }
  }

  async function refresh() {
    const st = await callNative("chGetState");
    if (st) { CH.state = st; render(); }
  }
  CH.refresh = refresh;

  // Flip > Find chords hands its result over here (state already has the new key/pads).
  CH.useDetected = function (state, pads, name) {
    if (state) { CH.state = state; render(); }
    setStrip(pads.filter((p) => p >= 0), name || "From audio");
  };

  CH.init = function (root) {
    CH.root = root;
    build(root);
    wire();
    onNative("chordsLive", onLive);
    refresh();
  };
})();

/* ============================================================
   Launchpad - Rig pane: MIDI Link (Source/MidiLink.*). Pedals and
   controllers in (incl. Bluetooth MIDI via a CME WIDI), Program
   Changes out to a BOSS Katana's channels. Tone editing stays in
   the amp's own editor app - this only switches channels.
   ============================================================ */

(function () {
  const ACTIONS = [
    { id: "chordPad", label: "Chord pad (held)", arg: "pad" },
    { id: "chordLoop", label: "Chord loop on/off" },
    { id: "chordAllOff", label: "Chords: all notes off" },
    { id: "flip", label: "Flip again" },
    { id: "flipReverse", label: "Flip: reverse" },
    { id: "flipBack", label: "Flip: back" },
    { id: "flipHeart", label: "Flip: heart" },
    { id: "flipPlay", label: "Flip: play/stop" },
    { id: "rackBypass", label: "Bypass Rack slot", arg: "slot" },
    { id: "presetNext", label: "Next Rack preset" },
    { id: "presetPrev", label: "Previous Rack preset" },
    { id: "katanaChannel", label: "Katana channel", arg: "katana" },
  ];

  const RG = { state: null, root: null };
  window.RG = RG;
  const $ = (id) => document.getElementById(id);

  function option(value, text) {
    const o = document.createElement("option");
    o.value = String(value);
    o.textContent = text;
    return o;
  }

  function build(root) {
    root.innerHTML = `
      <div class="ch-section">
        <div class="ch-section-head"><span>Phone remote</span><span class="muted small">chord pads, Flip and Rack from your phone's browser - the sound stays on this Mac</span></div>
        <div class="fl-row">
          <label><input type="checkbox" id="rmEnabled" /> On</label>
          <span class="rg-dot" id="rmDot"></span>
          <span id="rmInfo" class="muted small">Off.</span>
          <span class="fl-spacer"></span>
          <button id="rmNewCode" class="btn btn-ghost small">New code</button>
          <button id="rmForget" class="btn btn-ghost small">Forget phones</button>
        </div>
        <div id="rmDetails" class="rm-details hidden">
          <div class="rm-code-wrap"><span class="muted small">Pairing code</span><span id="rmCode" class="rm-code">------</span></div>
          <div class="rm-urls"><span class="muted small">On your phone (same Wi-Fi), open:</span><div id="rmUrls"></div></div>
        </div>
        <p class="muted small rg-help">Home Wi-Fi only - it's plain HTTP, so don't turn it on on a public network. If macOS asks whether to allow incoming connections, allow it.</p>
      </div>

      <div class="fl-row">
        <label>Pedals / controller in <select id="rgIn" class="select"></select></label>
        <span class="rg-dot" id="rgInDot"></span>
        <label>Amp out <select id="rgOut" class="select"></select></label>
        <span class="rg-dot" id="rgOutDot"></span>
        <button id="rgRefresh" class="btn btn-ghost small">Refresh ports</button>
      </div>
      <div class="fl-row">
        <label title="A MIDI guitar or keyboard opened by GHS itself. Its notes reach Riff House, one-finger chords and Rack instruments even when your DAW doesn't send MIDI to this plugin (Logic doesn't, by default, for an audio effect).">
          Instrument MIDI in <select id="rgPlay" class="select"></select></label>
        <span class="rg-dot" id="rgPlayDot"></span>
        <span class="muted small">for Riff House and instruments - skip it if your notes already arrive through the DAW (you'd hear them twice)</span>
      </div>
      <p class="muted small rg-help">Bluetooth MIDI (a CME WIDI Jack or WIDI Uhost) shows up here once it's paired on this Mac:
        Audio MIDI Setup &rarr; Window &rarr; Show MIDI Studio &rarr; Bluetooth. Ports that drop out reconnect on their own.</p>

      <div class="ch-section">
        <div class="ch-section-head"><span>Katana channel</span><span class="muted small">edit tones in your amp app (e.g. Tone Ninja) - GHS just switches channels</span></div>
        <div class="rg-katana" id="rgKatana"></div>
        <details class="rg-details">
          <summary class="muted small">Program numbers (a starting guess - press each button and check your amp, then fix any that land on the wrong channel)</summary>
          <div class="fl-row rg-programs">
            <label>MIDI channel <input type="number" id="rgKatanaCh" min="1" max="16" step="1" /></label>
            <div id="rgPrograms" class="rg-programs-list"></div>
          </div>
        </details>
      </div>

      <div class="ch-section">
        <div class="ch-section-head"><span>Rack presets &rarr; Katana</span><span class="muted small">loading a preset switches the amp too</span></div>
        <div id="rgLinks" class="rg-links"></div>
      </div>

      <div class="ch-section">
        <div class="ch-section-head"><span>Pedal actions</span><span class="muted small">pick an action, press Learn, then press the pedal</span></div>
        <div class="fl-row">
          <select id="rgAction" class="select"></select>
          <select id="rgArg" class="select"></select>
          <button id="rgLearn" class="btn btn-primary small">Learn</button>
          <span class="fl-spacer"></span>
          <span class="muted small" id="rgHeard"></span>
        </div>
        <div id="rgMappings" class="rg-mappings"></div>
      </div>
    `;
    ACTIONS.forEach((a) => $("rgAction").appendChild(option(a.id, a.label)));
  }

  function argOptions(kind) {
    const st = RG.state || {};
    if (kind === "pad") return (st.chordPads || []).map((label, i) => [i, label]);
    if (kind === "slot") return (st.slots || []).map((name, i) => [i, "Slot " + (i + 1) + (name ? ": " + name : " (empty)")]);
    if (kind === "katana") return (st.katanaNames || []).map((n, i) => [i, n]);
    return [];
  }

  function fillArgSelect() {
    const action = ACTIONS.find((a) => a.id === $("rgAction").value) || ACTIONS[0];
    const sel = $("rgArg");
    const prev = sel.value;
    sel.innerHTML = "";
    const opts = argOptions(action.arg);
    opts.forEach(([v, t]) => sel.appendChild(option(v, t)));
    sel.style.display = opts.length ? "" : "none";
    if (opts.some(([v]) => String(v) === prev)) sel.value = prev;
  }

  function describeAction(id, arg) {
    const a = ACTIONS.find((x) => x.id === id);
    if (!a) return id;
    if (!a.arg) return a.label;
    const match = argOptions(a.arg).find(([v]) => v === arg);
    return a.label.replace(" (held)", "") + ": " + (match ? match[1] : arg);
  }

  async function apply(promise) {
    const st = await promise;
    if (st && typeof st === "object") { RG.state = st; render(); }
  }

  function wire() {
    const sendDevices = () => apply(callNative("mlSetDevices", $("rgIn").value, $("rgOut").value));
    $("rgIn").addEventListener("change", sendDevices);
    $("rgPlay").addEventListener("change", () => apply(callNative("mlSetPlayInput", $("rgPlay").value)));
    $("rgOut").addEventListener("change", sendDevices);
    $("rgRefresh").addEventListener("click", refresh);
    $("rgAction").addEventListener("change", fillArgSelect);
    $("rgLearn").addEventListener("click", () => {
      if (RG.state && RG.state.learning) { apply(callNative("mlCancelLearn")); return; }
      const action = $("rgAction").value;
      const needsArg = (ACTIONS.find((a) => a.id === action) || {}).arg;
      apply(callNative("mlLearn", action, needsArg ? parseInt($("rgArg").value, 10) || 0 : 0));
    });
    $("rgKatanaCh").addEventListener("change", sendKatanaConfig);
  }

  function sendKatanaConfig() {
    const ch = parseInt($("rgKatanaCh").value, 10) || 1;
    const programs = Array.from(document.querySelectorAll("#rgPrograms input")).map((i) => parseInt(i.value, 10) || 0);
    apply(callNative("mlSetKatana", ch, programs));
  }

  function render() {
    const st = RG.state;
    if (!st) return;

    const fillPorts = (id, list, current) => {
      const sel = $(id);
      sel.innerHTML = "";
      sel.appendChild(option("", "None"));
      list.forEach((n) => sel.appendChild(option(n, n)));
      if (current && !list.includes(current)) sel.appendChild(option(current, current + " (not connected)"));
      sel.value = current || "";
    };
    fillPorts("rgIn", st.inputs || [], st.input);
    fillPorts("rgOut", st.outputs || [], st.output);
    fillPorts("rgPlay", st.inputs || [], st.playInput);
    setDots(st);

    const kat = $("rgKatana");
    kat.innerHTML = "";
    (st.katanaNames || []).forEach((name, i) => {
      const b = document.createElement("button");
      b.className = "btn btn-ghost rg-katana-btn" + (st.katanaCurrent === i ? " on" : "");
      b.textContent = name;
      b.dataset.index = String(i);
      b.title = "Send Program Change " + st.katanaPrograms[i] + " on MIDI channel " + st.katanaMidiChannel;
      b.addEventListener("click", async () => {
        if (await callNative("mlSendKatana", i)) {
          kat.querySelectorAll(".rg-katana-btn").forEach((o) => o.classList.toggle("on", o === b));
        }
      });
      kat.appendChild(b);
    });

    $("rgKatanaCh").value = String(st.katanaMidiChannel || 1);
    const progs = $("rgPrograms");
    progs.innerHTML = "";
    (st.katanaNames || []).forEach((name, i) => {
      const l = document.createElement("label");
      l.textContent = name + " ";
      const input = document.createElement("input");
      input.type = "number"; input.min = "0"; input.max = "127"; input.step = "1";
      input.value = String(st.katanaPrograms[i]);
      input.addEventListener("change", sendKatanaConfig);
      l.appendChild(input);
      progs.appendChild(l);
    });

    const links = $("rgLinks");
    links.innerHTML = "";
    if (!(st.presets || []).length) {
      const e = document.createElement("span");
      e.className = "muted small";
      e.textContent = "No Rack presets saved yet (Rack tab → Save...).";
      links.appendChild(e);
    }
    (st.presets || []).forEach((preset) => {
      const row = document.createElement("label");
      row.className = "rg-link";
      const name = document.createElement("span");
      name.textContent = preset;
      const sel = document.createElement("select");
      sel.className = "select";
      sel.appendChild(option(-1, "—"));
      (st.katanaNames || []).forEach((n, i) => sel.appendChild(option(i, n)));
      const linked = st.presetLinks ? st.presetLinks[preset] : undefined;
      sel.value = String(linked === undefined ? -1 : linked);
      sel.addEventListener("change", () => apply(callNative("mlLinkPreset", preset, parseInt(sel.value, 10))));
      row.append(name, sel);
      links.appendChild(row);
    });

    fillArgSelect();
    renderLearn(st);

    const maps = $("rgMappings");
    maps.innerHTML = "";
    if (!(st.mappings || []).length) {
      const e = document.createElement("span");
      e.className = "muted small";
      e.textContent = "No pedals learned yet.";
      maps.appendChild(e);
    }
    (st.mappings || []).forEach((m, i) => {
      const row = document.createElement("div");
      row.className = "rg-mapping";
      const trig = document.createElement("span");
      trig.className = "rg-trigger";
      trig.textContent = m.trigger;
      const arrow = document.createElement("span");
      arrow.className = "muted";
      arrow.textContent = "→";
      const act = document.createElement("span");
      act.textContent = describeAction(m.action, m.arg);
      const x = document.createElement("button");
      x.className = "icon-btn danger";
      x.textContent = "✕";
      x.title = "Forget this pedal";
      x.addEventListener("click", () => apply(callNative("mlRemoveMapping", i)));
      row.append(trig, arrow, act, x);
      maps.appendChild(row);
    });
  }

  function setDots(live) {
    $("rgInDot").className = "rg-dot" + (live.inputOpen ? " ok" : "");
    $("rgInDot").title = live.inputOpen ? "Connected" : "Not connected";
    $("rgOutDot").className = "rg-dot" + (live.outputOpen ? " ok" : "");
    $("rgOutDot").title = live.outputOpen ? "Connected" : "Not connected";
    $("rgPlayDot").className = "rg-dot" + (live.playInputOpen ? " ok" : "");
    $("rgPlayDot").title = live.playInputOpen ? "Connected" : "Not connected";
  }

  function renderLearn(live) {
    $("rgLearn").textContent = live.learning ? "Cancel" : "Learn";
    $("rgLearn").classList.toggle("learning", !!live.learning);
    $("rgHeard").textContent = live.learning ? "Press the pedal now..." : (live.lastHeard ? "Last heard: " + live.lastHeard : "");
  }

  function onLive(live) {
    if (!live || !RG.state || !RG.root || !RG.root.classList.contains("on")) return;
    const learnJustFinished = RG.state.learning && !live.learning;
    const countChanged = live.mappingCount !== (RG.state.mappings || []).length;
    Object.assign(RG.state, { learning: live.learning, lastHeard: live.lastHeard, inputOpen: live.inputOpen, outputOpen: live.outputOpen, playInputOpen: live.playInputOpen });
    setDots(live);
    renderLearn(live);
    if (live.katanaCurrent !== RG.state.katanaCurrent) {
      RG.state.katanaCurrent = live.katanaCurrent;
      RG.root.querySelectorAll(".rg-katana-btn").forEach((b) => b.classList.toggle("on", parseInt(b.dataset.index, 10) === live.katanaCurrent));
    }
    if (learnJustFinished || countChanged) refresh();
  }

  /* ---------------- phone remote ---------------- */

  function renderRemote(st) {
    if (!st || typeof st !== "object") return;
    $("rmEnabled").checked = !!st.enabled;
    $("rmDot").className = "rg-dot" + (st.running ? " ok" : "");
    $("rmInfo").textContent = st.error ? st.error
      : st.running ? (st.phones ? st.phones + (st.phones === 1 ? " phone paired." : " phones paired.") : "Waiting for a phone to pair.")
      : st.enabled ? "Starting..." : "Off.";
    $("rmDetails").classList.toggle("hidden", !st.running);
    $("rmCode").textContent = st.code || "------";
    const urls = $("rmUrls");
    urls.innerHTML = "";
    (st.urls || []).forEach((u) => {
      const d = document.createElement("div");
      d.className = "rm-url";
      d.textContent = u;
      urls.appendChild(d);
    });
    $("rmNewCode").disabled = !st.running;
  }

  function wireRemote() {
    $("rmEnabled").addEventListener("change", async (e) => renderRemote(await callNative("rmSetEnabled", e.target.checked)));
    $("rmNewCode").addEventListener("click", async () => renderRemote(await callNative("rmNewCode")));
    $("rmForget").addEventListener("click", async () => renderRemote(await callNative("rmForget")));
    // Paired-phone count and code changes (5 wrong tries -> new code) show up without a click.
    setInterval(async () => {
      if (RG.root && RG.root.classList.contains("on") && RG.root.offsetParent !== null) renderRemote(await callNative("rmGetStatus"));
    }, 2000);
  }

  async function refresh() {
    await apply(callNative("mlGetState"));
    renderRemote(await callNative("rmGetStatus"));
  }
  RG.refresh = refresh;

  RG.init = function (root) {
    RG.root = root;
    build(root);
    wire();
    wireRemote();
    onNative("mlLive", onLive);
    refresh();
  };
})();

/* ============================================================
   Launchpad - Flip pane: rule-based sample flipping (chop/
   reverse/resequence/pitch) on a user's own loaded audio. No
   generative AI. Talks to the C++ engine (Source/FlipEngine.*)
   through the same callNative/onNative bridge app.js sets up.
   A "Chords" pane lands here later as a second sub-pane.
   ============================================================ */

(function () {
  const PROFILES = [
    { id: "bounce", name: "Bounce" },
    { id: "roll", name: "Roll" },
    { id: "drift", name: "Drift" },
    { id: "space", name: "Space" },
  ];
  const TURN_POINTS = [
    { id: "half", name: "Half" },
    { id: "end", name: "End" },
    { id: "lastBar", name: "Last Bar" },
  ];

  const FL = {
    live: null,
    chords: null,  // last Find chords result for the loaded file
    chordStart: 0, // first of the (up to 8) chords "Send to Chords" uses
  };
  window.FL = FL;

  function fmtTime(s) {
    if (!isFinite(s) || s < 0) s = 0;
    const m = Math.floor(s / 60), sec = Math.floor(s % 60);
    return m + ":" + String(sec).padStart(2, "0");
  }

  function buildRoot() {
    const root = document.getElementById("flRoot");
    root.innerHTML = `
      <nav class="fl-subnav">
        <button data-pane="flip" class="on">Flip</button>
        <button data-pane="chords">Chords</button>
        <button data-pane="rig">Rig</button>
      </nav>

      <section class="fl-pane on" id="flPaneFlip">
        <div class="fl-row">
          <button id="flLoadBtn" class="btn btn-ghost small">Load audio...</button>
          <span id="flFileName" class="muted small">No file loaded</span>
          <span class="fl-spacer"></span>
          <span id="flPosition" class="muted small">0:00 / 0:00</span>
          <button id="flPlayBtn" class="btn btn-ghost small" disabled>Play</button>
        </div>

        <div class="fl-row fl-beat">
          <label title="Every cut lands on the beat. Off = free-time chops, good for textures">
            <input type="checkbox" id="flBeatLock" checked disabled /> Lock to beat</label>
          <span id="flBeatControls" class="fl-beat-controls">
            <label>Tempo <input type="number" id="flBpm" min="30" max="300" step="0.1" disabled /> BPM</label>
            <button id="flBpmHalf" class="btn btn-ghost small" disabled title="Half the tempo">&#189;</button>
            <button id="flBpmDouble" class="btn btn-ghost small" disabled title="Double the tempo">2&#215;</button>
            <label>Cut size
              <select id="flGrid" disabled>
                <option value="1">1/4 - big</option>
                <option value="2" selected>1/8</option>
                <option value="4">1/16 - tight</option>
              </select></label>
            <label title="Stretches the flip to your song's tempo (same pitch) and plays it in time with the song">
              <input type="checkbox" id="flFollow" checked disabled /> Follow song tempo</label>
            <span id="flTempoNote" class="muted small"></span>
          </span>
        </div>
        <div class="fl-bars" id="flBars"></div>

        <div class="fl-profiles" id="flProfiles"></div>

        <button id="flPressBtn" class="btn btn-primary fl-flip-btn" disabled>FLIP</button>

        <div class="fl-row">
          <span class="muted small">Turn:</span>
          <div id="flTurnGroup" class="fl-btn-group"></div>
          <button id="flReverseBtn" class="btn btn-ghost small" disabled>Reverse</button>
          <button id="flBackBtn" class="btn btn-ghost small" disabled>Back</button>
        </div>

        <div class="fl-row">
          <label>Pitch <input type="range" id="flPitch" min="-7" max="7" step="1" value="0" disabled />
            <span id="flPitchLabel" class="muted small">0 st</span></label>
          <label>Filter
            <select id="flFilterType" disabled>
              <option value="none">None</option>
              <option value="lowpass">Low-pass</option>
              <option value="highpass">High-pass</option>
            </select>
          </label>
          <label><input type="range" id="flFilterCutoff" min="100" max="12000" step="50" value="2000" disabled />
            <span id="flFilterLabel" class="muted small">2000 Hz</span></label>
        </div>

        <div class="fl-row fl-play">
          <label title="Plays the slices from the MIDI on this track, through your Rack">
            <input type="checkbox" id="flSliceKeys" disabled /> Play slices with MIDI</label>
          <label>Notes
            <select id="flSliceMap" disabled>
              <option value="keys">Each key is a slice</option>
              <option value="order">Any hit plays the next slice</option>
            </select></label>
          <label title="Off suits drum pads: a slice plays out after a quick hit">
            <input type="checkbox" id="flSliceHold" disabled /> Stop when I let go</label>
          <span id="flSliceNote" class="muted small"></span>
        </div>
        <div class="fl-slices" id="flSlices" aria-label="Slices"></div>

        <div class="fl-row">
          <button id="flHeartBtn" class="btn btn-ghost small" disabled>&#9825; Heart</button>
          <button id="flExportBtn" class="btn btn-ghost small" disabled>Export...</button>
        </div>

        <div class="fl-tray" id="flTray"></div>

        <div class="fl-chords">
          <div class="fl-row">
            <button id="flFindChordsBtn" class="btn btn-ghost small" disabled
              title="Finds the key and chord changes in the loaded file, on this computer">Find chords</button>
            <span id="flKeyLabel" class="muted small">Load a file, then find its chords.</span>
            <span class="fl-spacer"></span>
            <button id="flSendChordsBtn" class="btn btn-ghost small" disabled
              title="Sets the Chords key and puts these chords on pads and in the progression">Send to Chords</button>
          </div>
          <div class="fl-chord-timeline" id="flChordTimeline"></div>
        </div>
      </section>

      <section class="fl-pane" id="flPaneChords"></section>
      <section class="fl-pane" id="flPaneRig"></section>
    `;
  }

  function initSubnav() {
    const buttons = Array.from(document.querySelectorAll(".fl-subnav button"));
    const panes = { flip: document.getElementById("flPaneFlip"), chords: document.getElementById("flPaneChords"), rig: document.getElementById("flPaneRig") };
    buttons.forEach((b) => {
      if (b.disabled) return;
      b.addEventListener("click", () => {
        buttons.forEach((o) => o.classList.toggle("on", o === b));
        Object.entries(panes).forEach(([k, el]) => el.classList.toggle("on", k === b.dataset.pane));
        if (b.dataset.pane === "chords" && window.CH) window.CH.refresh(); // Rack slots may have changed
        if (b.dataset.pane === "rig" && window.RG) window.RG.refresh(); // MIDI ports may have changed
      });
    });
  }

  function setControlsEnabled(enabled) {
    ["flPlayBtn", "flPressBtn", "flReverseBtn", "flBackBtn", "flPitch", "flFilterType", "flFilterCutoff", "flHeartBtn", "flExportBtn", "flFindChordsBtn",
     "flBeatLock", "flBpm", "flBpmHalf", "flBpmDouble", "flGrid", "flFollow", "flSliceKeys", "flSliceMap", "flSliceHold"]
      .forEach((id) => { document.getElementById(id).disabled = !enabled; });
    Array.from(document.querySelectorAll("#flProfiles button, #flTurnGroup button")).forEach((b) => (b.disabled = !enabled));
  }

  function buildProfileButtons() {
    const wrap = document.getElementById("flProfiles");
    wrap.innerHTML = "";
    PROFILES.forEach((p) => {
      const b = document.createElement("button");
      b.className = "btn btn-ghost small fl-profile-btn";
      b.textContent = p.name;
      b.dataset.profile = p.id;
      b.addEventListener("click", async () => {
        Array.from(wrap.children).forEach((o) => o.classList.remove("on"));
        b.classList.add("on");
        onLive(await callNative("flPress", p.id));
      });
      wrap.appendChild(b);
    });

    const turnWrap = document.getElementById("flTurnGroup");
    turnWrap.innerHTML = "";
    TURN_POINTS.forEach((t) => {
      const b = document.createElement("button");
      b.className = "btn btn-ghost small";
      b.textContent = t.name;
      b.addEventListener("click", async () => onLive(await callNative("flTurn", t.id)));
      turnWrap.appendChild(b);
    });
  }

  /* ---------------- Beat lock (Source/BeatGrid.*) ---------------- */

  const MAX_BAR_CHIPS = 32; // longer files still flip on the beat, just without per-bar locks

  function renderBeat() {
    const live = FL.live || {};
    const on = live.beatLock !== false;
    document.getElementById("flBeatLock").checked = on;
    document.getElementById("flBeatControls").classList.toggle("off", !on);
    const bpm = live.bpm || 0;
    const box = document.getElementById("flBpm");
    if (document.activeElement !== box) box.value = bpm ? String(Math.round(bpm * 100) / 100) : "";
    document.getElementById("flGrid").value = String(live.stepsPerBeat || 2);
    document.getElementById("flFollow").checked = live.followSong !== false;

    let note = "";
    if (live.loadedFileName && on) {
      if (!bpm) note = "No clear beat found. Type the tempo to lock to it.";
      else if (Math.abs(bpm - (live.detectedBpm || 0)) > 0.01) note = "Set by you.";
      else if (live.tempoFromName) note = "From the file name.";
      else note = "Found by listening. Change it if it's off.";
      if (bpm && live.followSong !== false && live.songBpm > 0)
      {
        // The engine picks half or double time when that needs less stretching.
        const ratio = live.songBpm / bpm;
        const feel = ratio > Math.SQRT2 ? ", in half time" : ratio < Math.SQRT1_2 ? ", in double time" : "";
        note = "Playing at your song's " + Math.round(live.songBpm * 100) / 100 + " BPM" + feel + ".";
      }
    }
    document.getElementById("flTempoNote").textContent = note;

    // Rebuilt only when something changed: this runs ~30x a second.
    const bars = on ? live.bars || 0 : 0;
    const locked = live.lockedBars || [];
    const key = bars + "|" + locked.slice().sort().join(",");
    if (key === FL.barsKey) return;
    FL.barsKey = key;
    const wrap = document.getElementById("flBars");
    wrap.innerHTML = "";
    if (bars < 2 || bars > MAX_BAR_CHIPS) return;
    const label = document.createElement("span");
    label.className = "muted small";
    label.textContent = "Keep bars:";
    wrap.appendChild(label);
    for (let i = 0; i < bars; i++) {
      const isLocked = locked.includes(i);
      const b = document.createElement("button");
      b.className = "fl-bar-chip" + (isLocked ? " on" : "");
      b.textContent = String(i + 1);
      b.setAttribute("aria-pressed", String(isLocked));
      b.title = isLocked ? "Bar " + (i + 1) + " stays as it is. Click to let it flip" : "Click to keep bar " + (i + 1) + " as it is";
      b.addEventListener("click", async () => onLive(await callNative("flLockBar", i, !isLocked)));
      wrap.appendChild(b);
    }
  }

  /* ---------------- Playable slices (Source/SlicePlayer.*) ---------------- */

  const MAX_SLICE_PADS = 64;
  const NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];
  const noteName = (n) => NOTE_NAMES[n % 12] + (Math.floor(n / 12) - 2); // Logic's numbering: 36 = C1

  function renderSlices() {
    const live = FL.live || {};
    const count = live.loadedFileName ? live.slices || 0 : 0;
    const order = live.sliceMap === "order";
    document.getElementById("flSliceKeys").checked = !!live.sliceKeys;
    document.getElementById("flSliceMap").value = order ? "order" : "keys";
    document.getElementById("flSliceHold").checked = !!live.sliceHold;
    const lastKey = Math.min(127, 36 + count - 1);
    document.getElementById("flSliceNote").textContent = !count ? ""
      : !live.sliceKeys ? count + " slices. Click one to hear it."
      : order ? "Tap any pad, key or string."
      : noteName(36) + " to " + noteName(lastKey) + ".";

    const wrap = document.getElementById("flSlices");
    const shown = Math.min(count, MAX_SLICE_PADS);
    if (wrap.childElementCount !== shown) {
      wrap.innerHTML = "";
      for (let i = 0; i < shown; i++) {
        const b = document.createElement("button");
        b.className = "fl-slice";
        b.textContent = String(i + 1);
        b.title = "Slice " + (i + 1) + (36 + i <= 127 ? " (" + noteName(36 + i) + ")" : "");
        b.addEventListener("pointerdown", () => callNative("flSlice", i));
        b.addEventListener("keydown", (e) => { if ((e.key === "Enter" || e.key === " ") && !e.repeat) { e.preventDefault(); callNative("flSlice", i); } });
        wrap.appendChild(b);
      }
      FL.shownSlice = -1;
    }
    const last = live.lastSlice === undefined ? -1 : live.lastSlice;
    if (last !== FL.shownSlice) {
      Array.from(wrap.children).forEach((b, i) => b.classList.toggle("last", i === last));
      FL.shownSlice = last;
    }
  }

  function renderTray() {
    const live = FL.live;
    const wrap = document.getElementById("flTray");
    wrap.innerHTML = "";
    const count = (live && live.trayCount) || 0;
    for (let i = 0; i < count; i++) {
      const slot = document.createElement("div");
      slot.className = "fl-tray-slot";
      const loadBtn = document.createElement("button");
      loadBtn.className = "btn btn-ghost small";
      loadBtn.textContent = "Flip " + (i + 1);
      loadBtn.addEventListener("click", async () => onLive(await callNative("flLoadFromTray", i)));
      const removeBtn = document.createElement("button");
      removeBtn.className = "icon-btn danger";
      removeBtn.textContent = "✕";
      removeBtn.title = "Remove from tray";
      removeBtn.addEventListener("click", () => { callNative("flUnheart", i); refresh(); });
      slot.appendChild(loadBtn);
      slot.appendChild(removeBtn);
      wrap.appendChild(slot);
    }
    if (count === 0) {
      const empty = document.createElement("span");
      empty.className = "muted small";
      empty.textContent = "No hearted flips yet.";
      wrap.appendChild(empty);
    }
  }

  /* ---------------- Find chords (Source/ChordDetect.*) ---------------- */

  const SEND_COUNT = 8; // the Chords progression strip holds 8

  function sureWord(c) {
    return c >= 0.6 ? "sure" : c >= 0.3 ? "fairly sure" : "a guess";
  }

  // Changes from the same chord to the same chord (split by a gap) count once.
  function chordChanges(segs) {
    const out = [];
    segs.forEach((sg, i) => {
      const prev = out.length ? out[out.length - 1] : null;
      if (prev && prev.name === sg.name) return;
      out.push(Object.assign({ segIndex: i }, sg));
    });
    return out;
  }

  function renderChords() {
    const wrap = document.getElementById("flChordTimeline");
    const label = document.getElementById("flKeyLabel");
    const send = document.getElementById("flSendChordsBtn");
    wrap.innerHTML = "";
    const res = FL.chords;
    if (!res || !res.segments) {
      send.disabled = true;
      return;
    }
    const changes = chordChanges(res.segments);
    if (changes.length === 0) {
      label.textContent = "No clear chords found in this file.";
      send.disabled = true;
      return;
    }
    label.textContent = "Key: " + res.key.name + " (" + sureWord(res.key.confidence) + ") - " +
      changes.length + " chord changes. Tap where to start.";
    FL.chordStart = Math.min(FL.chordStart, changes.length - 1);
    changes.forEach((c, i) => {
      const chip = document.createElement("button");
      const picked = i >= FL.chordStart && i < FL.chordStart + SEND_COUNT;
      chip.className = "fl-chord-chip" + (picked ? " on" : "") + (c.confidence < 0.3 ? " unsure" : "");
      chip.innerHTML = "<b></b><span></span>";
      chip.firstChild.textContent = c.name;
      chip.lastChild.textContent = fmtTime(c.start);
      chip.title = c.name + " at " + fmtTime(c.start) + " - " + sureWord(c.confidence);
      chip.addEventListener("click", () => { FL.chordStart = i; renderChords(); });
      wrap.appendChild(chip);
    });
    send.disabled = false;
    send.textContent = "Send " + Math.min(SEND_COUNT, changes.length - FL.chordStart) + " to Chords";
  }

  async function findChords() {
    const btn = document.getElementById("flFindChordsBtn");
    btn.disabled = true;
    btn.textContent = "Listening...";
    try {
      const res = await callNative("flFindChords");
      FL.chords = res || null;
      FL.chordStart = 0;
      renderChords();
    } finally {
      btn.textContent = "Find chords";
      btn.disabled = !(FL.live && FL.live.loadedFileName);
    }
  }

  async function sendChords() {
    const res = FL.chords;
    if (!res) return;
    const picked = chordChanges(res.segments).slice(FL.chordStart, FL.chordStart + SEND_COUNT);
    const out = await callNative("chApplyDetected", {
      key: res.key,
      chords: picked.map((c) => ({ root: c.root, quality: c.quality })),
    });
    if (!out) return;
    const name = (res.fileName || "audio").replace(/\.[^.]+$/, "") + " @ " + fmtTime(picked[0].start);
    if (window.CH && window.CH.useDetected) window.CH.useDetected(out.state, out.pads || [], name);
    const chordsTab = document.querySelector('.fl-subnav button[data-pane="chords"]');
    if (chordsTab) chordsTab.click();
    if (out.skipped > 0 && window.showToast)
      window.showToast(out.skipped + " chord(s) didn't fit - the Library pads are full. Clear some and send again.", "error");
  }

  function wireControls() {
    document.getElementById("flFindChordsBtn").addEventListener("click", findChords);
    document.getElementById("flSendChordsBtn").addEventListener("click", sendChords);

    document.getElementById("flLoadBtn").addEventListener("click", async () => {
      const live = await callNative("flLoadFile");
      if (live) { onLive(live); setControlsEnabled(true); }
    });

    document.getElementById("flPlayBtn").addEventListener("click", async () => {
      const btn = document.getElementById("flPlayBtn");
      if (btn.textContent === "Play") { await callNative("flPlay"); btn.textContent = "Stop"; }
      else { await callNative("flStop"); btn.textContent = "Play"; }
    });

    document.getElementById("flPressBtn").addEventListener("click", async () =>
      onLive(await callNative("flPress", (FL.live && FL.live.profile) || "bounce")));

    document.getElementById("flBeatLock").addEventListener("change", async (e) => onLive(await callNative("flSetBeatLock", e.target.checked)));
    document.getElementById("flBpm").addEventListener("change", async (e) => onLive(await callNative("flSetTempo", parseFloat(e.target.value) || 0)));
    document.getElementById("flBpmHalf").addEventListener("click", async () => onLive(await callNative("flSetTempo", ((FL.live && FL.live.bpm) || 0) / 2)));
    document.getElementById("flBpmDouble").addEventListener("click", async () => onLive(await callNative("flSetTempo", ((FL.live && FL.live.bpm) || 0) * 2)));
    document.getElementById("flGrid").addEventListener("change", async (e) => onLive(await callNative("flSetGrid", parseInt(e.target.value, 10))));

    document.getElementById("flFollow").addEventListener("change", async (e) => onLive(await callNative("flSetFollow", e.target.checked)));
    document.getElementById("flSliceKeys").addEventListener("change", async (e) => onLive(await callNative("flSetSlices", { keys: e.target.checked })));
    document.getElementById("flSliceMap").addEventListener("change", async (e) => onLive(await callNative("flSetSlices", { map: e.target.value })));
    document.getElementById("flSliceHold").addEventListener("change", async (e) => onLive(await callNative("flSetSlices", { hold: e.target.checked })));

    document.getElementById("flReverseBtn").addEventListener("click", async () => onLive(await callNative("flReverse")));
    document.getElementById("flBackBtn").addEventListener("click", async () => onLive(await callNative("flBack")));
    document.getElementById("flHeartBtn").addEventListener("click", async () => { await callNative("flHeart"); refresh(); });
    document.getElementById("flExportBtn").addEventListener("click", async () => { await callNative("flExport"); });

    document.getElementById("flPitch").addEventListener("input", async (e) => {
      const semis = parseInt(e.target.value, 10);
      document.getElementById("flPitchLabel").textContent = semis + " st";
      onLive(await callNative("flSetPitch", semis));
    });

    const applyFilter = async () => {
      const type = document.getElementById("flFilterType").value;
      const cutoff = parseFloat(document.getElementById("flFilterCutoff").value);
      document.getElementById("flFilterLabel").textContent = Math.round(cutoff) + " Hz";
      onLive(await callNative("flSetFilter", type, cutoff));
    };
    document.getElementById("flFilterType").addEventListener("change", applyFilter);
    document.getElementById("flFilterCutoff").addEventListener("input", applyFilter);
  }

  function onLive(live) {
    if (!live) return;
    const hadFile = !!(FL.live && FL.live.loadedFileName);
    FL.live = live;
    if (!hadFile && live.loadedFileName) setControlsEnabled(true); // window reopened with a file already loaded
    renderBeat();
    renderSlices();
    // A saved song or a hearted flip brings its own pitch and filter back.
    const set = (id, v) => { const el = document.getElementById(id); if (v !== undefined && document.activeElement !== el) el.value = String(v); };
    set("flPitch", live.pitchSemitones);
    set("flFilterType", live.filterType);
    set("flFilterCutoff", live.filterCutoffHz);
    if (document.activeElement !== document.getElementById("flPitch"))
      document.getElementById("flPitchLabel").textContent = Math.round(live.pitchSemitones || 0) + " st";
    if (live.filterCutoffHz && document.activeElement !== document.getElementById("flFilterCutoff"))
      document.getElementById("flFilterLabel").textContent = Math.round(live.filterCutoffHz) + " Hz";
    document.getElementById("flFileName").textContent = live.fetchingFile ? "Getting \"" + live.fetchingFile + "\" from iCloud..." : live.loadedFileName
      || (live.missingFile ? "Can't find \"" + live.missingFile + "\". Put it back where it was, or load it again." : "No file loaded");
    document.getElementById("flPosition").textContent =
      fmtTime(live.positionSeconds || 0) + " / " + fmtTime(live.lengthSeconds || 0);
    document.getElementById("flPlayBtn").textContent = live.playing ? "Stop" : "Play";
    Array.from(document.querySelectorAll("#flProfiles button")).forEach((b) =>
      b.classList.toggle("on", b.dataset.profile === live.profile)
    );
    document.getElementById("flBackBtn").disabled = !((live.historyCount || 0) > 0) || !live.loadedFileName;
    const engineChords = live.chords && live.chords.segments ? live.chords : null;
    if ((engineChords ? engineChords.fileName : null) !== (FL.chords ? FL.chords.fileName : null)) {
      FL.chords = engineChords; // new file loaded (clears), or the window was reopened (restores)
      FL.chordStart = 0;
      renderChords();
    }
    if (!FL.chords) {
      document.getElementById("flKeyLabel").textContent = live.loadedFileName
        ? "Find the key and chords in this file." : "Load a file, then find its chords.";
    }
    renderTray();
  }

  async function refresh() {
    onLive(await callNative("flGetState"));
  }

  FL.onShow = function () {
    refresh();
    if (window.CH) window.CH.refresh();
  };

  function init() {
    buildRoot();
    initSubnav();
    buildProfileButtons();
    wireControls();
    setControlsEnabled(false);
    onNative("flipLive", onLive);
    refresh();
    if (window.CH) window.CH.init(document.getElementById("flPaneChords"));
    if (window.RG) window.RG.init(document.getElementById("flPaneRig"));
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
