"use strict";

/* ============================================================
   Riff House - practice/play-along game view.
   Talks to the C++ engine (Source/RiffHouseEngine.*) through the
   same callNative/onNative bridge app.js sets up. No separate
   pitch/MIDI detection here - all of that runs on the audio
   thread in C++; this file only renders the "rhLive" stream and
   turns native function calls into UI actions.
   ============================================================ */

(function () {
  const NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"];

  function midiToName(m) {
    if (m == null || !isFinite(m)) return "--";
    const n = Math.round(m);
    return NOTE_NAMES[((n % 12) + 12) % 12] + (Math.floor(n / 12) - 1);
  }
  function hzToMidi(hz) { return 69 + 12 * Math.log2(hz / 440); }
  function clamp(v, lo, hi) { return Math.max(lo, Math.min(hi, v)); }
  function fmtTime(s) {
    if (!isFinite(s) || s < 0) s = 0;
    const m = Math.floor(s / 60), sec = Math.floor(s % 60);
    return m + ":" + String(sec).padStart(2, "0");
  }

  /* ---------------- guitar fretboard ----------------
     Shows WHERE a note lives on the neck, not just its name: the string,
     the fret and the note name on the dot. Tab orientation (high e on top,
     low E at the bottom), the way guitar lessons draw it. Used by Note
     Ninja and under the Play highway. */

  const TUNINGS = {
    standard: { name: "Standard (E A D G B E)", notes: [40, 45, 50, 55, 59, 64] },
    dropD: { name: "Drop D (D A D G B E)", notes: [38, 45, 50, 55, 59, 64] },
    halfDown: { name: "Half step down (Eb)", notes: [39, 44, 49, 54, 58, 63] },
  };
  // One colour per string, used everywhere a string is drawn (GHS's own palette).
  // Index 0 = low E ... 5 = high e.
  const STRING_COLORS = ["#e06c75", "#e0a458", "#5ec8b8", "#6fa8ff", "#b48ce0", "#e8e2d4"];
  const STRING_INK = ["#2a0d10", "#2a1a04", "#06201c", "#0a1a33", "#1d1030", "#1a1814"];
  const ORDINALS = ["open", "1st", "2nd", "3rd", "4th", "5th", "6th", "7th", "8th", "9th", "10th", "11th", "12th",
    "13th", "14th", "15th", "16th", "17th"];
  const pitchClassName = (m) => NOTE_NAMES[((m % 12) + 12) % 12];

  /** Every place a MIDI note can be played: [{ string, fret }], string 0 = low E. */
  function fretPositions(midi, tuning, maxFret) {
    const out = [];
    tuning.forEach((open, string) => {
      const fret = midi - open;
      if (fret >= 0 && fret <= maxFret) out.push({ string, fret });
    });
    return out;
  }

  /** Strings are numbered the way teachers say them: 1 = high e ... 6 = low E. */
  function stringLabel(string, tuning) {
    const number = tuning.length - string;
    const name = pitchClassName(tuning[string]);
    return "string " + number + " (" + (number === tuning.length ? "low " : number === 1 ? "high " : "") + name + ")";
  }

  function describePosition(pos, tuning) {
    return pos.fret === 0
      ? "Open " + stringLabel(pos.string, tuning)
      : ORDINALS[pos.fret] + " fret, " + stringLabel(pos.string, tuning);
  }

  /** The easiest place to play it: closest to the previous spot, else the lowest fret. */
  function bestPosition(positions, previous) {
    if (!positions.length) return null;
    const cost = (p) => previous
      ? Math.abs(p.fret - previous.fret) + Math.abs(p.string - previous.string) * 0.7 + p.fret * 0.05
      : p.fret + (p.fret === 0 ? 0.5 : 0) + p.string * 0.01;
    return positions.slice().sort((a, b) => cost(a) - cost(b))[0];
  }

  /**
   * SVG fretboard. render({ target, others, live, hit }):
   *  target - { string, fret } shown big with its note name (where to play)
   *  others - other places the same note lives (faint), when wanted
   *  live   - places matching what's being played right now (small)
   */
  function createFretboard(el) {
    const W = 1000, H = 230, padL = 58, padR = 16, padT = 26, padB = 34;
    const fb = { tuning: TUNINGS.standard.notes, maxFret: 12 };

    function fretX(maxFret) {
      // Frets narrow toward the body like a real neck, but gently so high frets stay readable.
      const widths = [];
      for (let f = 1; f <= maxFret; f++) widths.push(Math.pow(0.955, f));
      const total = widths.reduce((a, b) => a + b, 0);
      const openW = 46;
      const xs = [padL + openW]; // x of the nut
      let x = padL + openW;
      widths.forEach((w) => { x += (w / total) * (W - padL - padR - openW); xs.push(x); });
      return { nut: padL + openW, wires: xs, openX: padL + openW / 2 };
    }

    fb.render = function (state) {
      const { tuning, maxFret } = fb;
      const geo = fretX(maxFret);
      const strings = tuning.length;
      const stringY = (s) => padT + ((strings - 1 - s) / (strings - 1)) * (H - padT - padB); // high e on top
      const noteX = (fret) => fret === 0 ? geo.openX : (geo.wires[fret - 1] + geo.wires[fret]) / 2;
      const parts = [];

      parts.push(`<rect x="${geo.nut}" y="${padT - 10}" width="${W - padR - geo.nut}" height="${H - padT - padB + 20}" rx="6" class="fb-wood"/>`);
      [3, 5, 7, 9, 15, 17].filter((f) => f <= maxFret).forEach((f) =>
        parts.push(`<circle cx="${noteX(f)}" cy="${H / 2 - (padB - padT) / 2}" r="7" class="fb-inlay"/>`));
      if (maxFret >= 12) {
        const midY = H / 2 - (padB - padT) / 2, gap = (H - padT - padB) / 5;
        parts.push(`<circle cx="${noteX(12)}" cy="${midY - gap}" r="7" class="fb-inlay"/><circle cx="${noteX(12)}" cy="${midY + gap}" r="7" class="fb-inlay"/>`);
      }
      geo.wires.forEach((x, i) => parts.push(`<line x1="${x}" x2="${x}" y1="${padT - 10}" y2="${H - padB + 10}" class="${i === 0 ? "fb-nut" : "fb-fret"}"/>`));
      for (let f = 0; f <= maxFret; f++)
        parts.push(`<text x="${noteX(f)}" y="${H - 8}" class="fb-fretnum">${f === 0 ? "open" : f}</text>`);
      for (let s = 0; s < strings; s++) {
        const y = stringY(s);
        parts.push(`<line x1="${geo.openX - 18}" x2="${W - padR}" y1="${y}" y2="${y}" class="fb-string" style="stroke:${STRING_COLORS[s]};stroke-width:${3.6 - s * 0.4}"/>`);
        parts.push(`<text x="${padL - 22}" y="${y + 5}" class="fb-stringname" style="fill:${STRING_COLORS[s]}">${pitchClassName(tuning[s])}</text>`);
        parts.push(`<text x="${padL - 44}" y="${y + 5}" class="fb-stringnum">${strings - s}</text>`);
      }

      const dot = (p, cls, r, label, colored) => {
        const x = noteX(p.fret), y = stringY(p.string);
        const fill = colored ? ` style="fill:${STRING_COLORS[p.string]}"` : "";
        const ink = colored ? `fill:${STRING_INK[p.string]};` : "";
        parts.push(`<g class="${cls}"><circle cx="${x}" cy="${y}" r="${r}"${fill}/>` +
          (label ? `<text x="${x}" y="${y + r * 0.36}" style="${ink}font-size:${r * 0.95}px">${label}</text>` : "") + `</g>`);
      };
      (state.others || []).forEach((p) => dot(p, "fb-other", 15, pitchClassName(tuning[p.string] + p.fret)));
      (state.live || []).forEach((p) => dot(p, "fb-live", 9, ""));
      if (state.target) dot(state.target, "fb-target" + (state.hit ? " fb-hit" : ""), 20, pitchClassName(tuning[state.target.string] + state.target.fret), !state.hit);

      el.innerHTML = `<svg viewBox="0 0 ${W} ${H}" class="fb-svg" role="img" aria-label="Guitar fretboard">${parts.join("")}</svg>`;
    };
    return fb;
  }

  /** Places on the neck matching what's being played now (detected pitch or held MIDI notes). */
  function livePositions(tuning, maxFret) {
    const live = RH.live;
    if (!live) return [];
    const notes = new Set(live.held || []);
    if (live.hz && live.clarity > 0.55) notes.add(Math.round(hzToMidi(live.hz)));
    const out = [];
    notes.forEach((m) => out.push(...fretPositions(m, tuning, maxFret)));
    return out;
  }

  function loadFretPrefs() {
    try { return JSON.parse(localStorage.getItem("rhFretPrefs") || "{}") || {}; } catch (e) { return {}; }
  }
  function saveFretPrefs(prefs) {
    try { localStorage.setItem("rhFretPrefs", JSON.stringify(prefs)); } catch (e) { /* private mode: fine */ }
  }

  /* ---------------- shared state ---------------- */

  const RH = {
    live: null,
    ccSeen: new Map(),
    chart: null,
    charts: [],
    pane: "routine",
    waveform: null,
    settings: {
      latencyMs: 0,
      rate: 1,
      waitMode: false,
      memoryMode: false,
      dynamicDifficulty: false,
      hearPart: true,
      view: "neck", // "neck" (guitar highway: strings + frets) or "lanes" (pitch lanes, for keys/voice)
      hands: true,  // fretting + picking hand (neck view)
      stage: true,  // venue + guitarist behind the notes
    },
    mix: { hear: "original", song: 0.8, guide: 0.7, drive: 0.35, tone: 0.5, space: 0.2 },
    audio: { backing: false, part: false },
    lesson: RHLesson.blank(),
    undo: [],
    editing: false,
    video: null,      // { url, ready } when this chart has one
    plan: null,       // RHCoach plan for the loaded chart (fingers, hand, strokes)
    marks: new Map(), // chart note -> 0 miss / 1 hit / 2 perfect, for this run
    runFrom: 0,       // where this run started; earlier notes aren't judged
    lastPos: 0,
    assisted: false,  // wait mode or thinned notes were used: practice, not a best
    wantPlay: false,
    stats: RHCoach.blankStats(),
    loop: { a: null, b: null, active: false },
    session: null,
    waitingForNote: null,
    ninja: null,
    fx: { particles: [], missFlash: 0, comboMilestone: 0 },
    timing: window.RHTiming ? window.RHTiming.createTracker() : null,
  };

  /* The Latency slider is remembered between sessions. Storage can be missing
     or blocked inside a plugin webview, so every access is guarded. */
  const LATENCY_KEY = "rh.latencyMs";
  function loadSavedLatency() {
    try {
      const v = parseFloat(window.localStorage.getItem(LATENCY_KEY));
      return isFinite(v) ? clamp(v, -120, 120) : 0;
    } catch (e) { return 0; }
  }
  function saveLatency(ms) {
    try { window.localStorage.setItem(LATENCY_KEY, String(ms)); } catch (e) { /* not available */ }
  }

  const COMBO_MILESTONES = [10, 20, 30, 50, 75, 100, 150, 200];

  function newSession() {
    return {
      score: 0, combo: 0, maxCombo: 0, multiplier: 1,
      rock: 50, starPower: 0, starActive: false, starUntil: 0,
      hits: 0, misses: 0, perfects: 0, judged: new Set(),
      passCount: 0, density: 1,
    };
  }

  /* ---------------- view switch (top nav) ---------------- */

  function initViewSwitch() {
    const tabs = [
      { nav: "navStudio", view: "view-studio" },
      { nav: "navRack", view: "view-rack" },
      { nav: "navRiffHouse", view: "view-riffhouse" },
      { nav: "navVisuals", view: "view-visuals" },
      { nav: "navConsole1", view: "view-console1" },
      { nav: "navVoice", view: "view-voice" },
      { nav: "navLaunchpad", view: "view-launchpad" },
    ];
    function show(viewId) {
      tabs.forEach((t) => {
        const on = t.view === viewId;
        document.getElementById(t.nav).classList.toggle("on", on);
        document.getElementById(t.view).classList.toggle("on", on);
      });
      if (viewId === "view-riffhouse") requestAnimationFrame(resizeCanvases);
      if (viewId === "view-visuals" && window.VZ) requestAnimationFrame(window.VZ.resize);
      if (viewId === "view-console1" && window.C1) window.C1.onShow();
      if (viewId === "view-voice" && window.VC) window.VC.onShow();
      if (viewId === "view-launchpad" && window.FL) window.FL.onShow();
    }
    tabs.forEach((t) => document.getElementById(t.nav).addEventListener("click", () => show(t.view)));
  }

  /* ---------------- root DOM ---------------- */

  function buildRoot() {
    const root = document.getElementById("rhRoot");
    root.innerHTML = `
      <div class="rh-live-strip">
        <span id="rhLiveNote" class="rh-live-note quiet">--</span>
        <div class="rh-live-meter"><i id="rhLiveMeter"></i></div>
        <div id="rhLiveHeld" class="rh-live-held"></div>
        <span class="rh-spacer"></span>
        <button id="rhMidiSetup" class="btn btn-ghost small" title="No MIDI notes showing? Pick your MIDI guitar/keyboard under Launchpad > Rig > Instrument MIDI in">MIDI input...</button>
        <label class="rh-mini-toggle"><input type="checkbox" id="rhMonitorExt" /> Monitor externally</label>
        <button id="rhSaveBtn" class="btn btn-ghost small rh-save-btn">Save that (last <span id="rhSaveSecLabel">12</span>s)</button>
      </div>

      <nav class="rh-subnav">
        <button data-pane="routine" class="on">Today</button>
        <button data-pane="play">Play</button>
        <button data-pane="songs">Songs</button>
        <button data-pane="tuner">Tuner</button>
        <button data-pane="arcade">Note Ninja</button>
        <button data-pane="capture">Capture</button>
      </nav>

      <section class="rh-pane on" id="rhPaneRoutine"></section>

      <section class="rh-pane" id="rhPanePlay">
        <div class="rh-controls">
          <strong id="rhChartTitle">No chart loaded</strong>
          <span class="rh-spacer"></span>
          <button id="rhSetA" class="btn btn-ghost small">Set A</button>
          <button id="rhSetB" class="btn btn-ghost small">Set B</button>
          <button id="rhLoopToggle" class="btn btn-ghost small">Loop: off</button>
          <label>Rate <input type="range" id="rhRate" min="0.4" max="1.1" step="0.05" value="1" /><span id="rhRateLabel">1.00x</span></label>
          <button id="rhLatencySuggest" class="btn btn-ghost small" hidden></button>
          <label>View <select id="rhView" class="select">
            <option value="3d">3D guitar</option>
            <option value="neck">Guitar neck</option>
            <option value="lanes">Pitch lanes (keys / voice)</option>
          </select></label>
          <button id="rhMore" class="btn btn-ghost small" aria-expanded="false" aria-controls="rhOptions">Options</button>
        </div>
        <div id="rhOptions" class="rh-controls" hidden>
          <label>Latency <input type="range" id="rhLatency" min="-120" max="120" step="5" value="0" /><span id="rhLatencyLabel">0ms</span></label>
          <label><input type="checkbox" id="rhWaitMode" /> Wait mode</label>
          <label><input type="checkbox" id="rhMemoryMode" /> Memory mode</label>
          <label><input type="checkbox" id="rhDynDiff" /> Dynamic difficulty</label>
          <label><input type="checkbox" id="rhHands" /> Show hands</label>
          <label><input type="checkbox" id="rhStageOn" /> Show stage</label>
        </div>
        <div class="rh-hud">
          <div class="rh-hud-stat"><span class="label">Score</span><span id="rhScore" class="value">0</span></div>
          <div class="rh-hud-stat"><span class="label">Combo</span><span id="rhCombo" class="value mult-1">0x1</span></div>
          <div class="rh-meter-row"><span class="label">Rock Meter</span><div class="rh-meter-track"><i id="rhRockFill" class="rh-rock-fill" style="width:50%"></i></div></div>
          <div id="rhSpWrap" class="rh-meter-row"><span class="label">Star Power (sustain pedal)</span><div class="rh-meter-track"><i id="rhSpFill" class="rh-sp-fill" style="width:0%"></i></div></div>
        </div>
        <div class="rh-stage">
          <canvas id="rhCanvas"></canvas>
          <div id="rhCams" class="rh-cams" hidden>
            <button data-cam="full" class="on">Whole guitar</button><button data-cam="neck">Fretting hand</button><button data-cam="pick">Picking hand</button><button data-cam="player">Player's eyes</button>
          </div>
          <div id="rhVideo" class="rh-video" hidden>
            <video id="rhVideoEl" muted playsinline></video>
            <div class="rh-video-bar"><button data-nudge="-0.1" title="Show the video earlier">&minus;</button><span id="rhVideoOffset">in time</span><button data-nudge="0.1" title="Show the video later">+</button><button id="rhVideoSize">Larger</button><button id="rhVideoOff">Remove</button></div>
          </div>
          <div id="rhBurst" class="rh-burst"></div>
          <div id="rhResults" class="rh-results" hidden></div>
        </div>
        <div class="rh-lesson">
          <div class="rh-transport">
            <button id="rhStart" class="btn btn-ghost small" title="Back to the start">Start</button>
            <button id="rhPrev" class="btn btn-ghost small" title="Previous note">&lsaquo; Note</button>
            <button id="rhPlayBtn" class="btn btn-record rh-play">Play</button>
            <button id="rhNext" class="btn btn-ghost small" title="Next note">Note &rsaquo;</button>
            <span id="rhClock" class="rh-clock">0:00 / 0:00</span>
            <canvas id="rhOverview" class="rh-overview" role="img" aria-label="The whole song. Click to go there, drag to loop a part."></canvas>
          </div>
          <div class="rh-sound">
            <div id="rhHear" class="rh-hear" role="group" aria-label="What you hear">
              <button data-hear="original">Original</button><button data-hear="guide">Guide guitar</button><button data-hear="both">Both</button><button data-hear="me">Just me</button>
            </div>
            <label>Song <input type="range" id="rhMixSong" min="0" max="1" step="0.02" /></label>
            <label>Guide <input type="range" id="rhMixGuide" min="0" max="1" step="0.02" /></label>
            <span id="rhGuideTone" class="rh-guide-tone">
              <label>Drive <input type="range" id="rhToneDrive" min="0" max="1" step="0.02" /></label>
              <label>Tone <input type="range" id="rhToneTone" min="0" max="1" step="0.02" /></label>
              <label>Echo <input type="range" id="rhToneSpace" min="0" max="1" step="0.02" /></label>
            </span>
            <span class="rh-spacer"></span>
            <button id="rhEdit" class="btn btn-ghost small" aria-pressed="false">Fix notes</button>
            <span id="rhEditBar" class="rh-edit-bar" hidden><button id="rhEditDelete" class="btn btn-ghost small">Remove this note</button><button id="rhEditUndo" class="btn btn-ghost small">Undo</button><button id="rhEditReset" class="btn btn-ghost small">Reset all</button></span>
            <button id="rhVideoAdd" class="btn btn-ghost small">Add video...</button>
          </div>
        </div>
        <div class="rh-play-fret">
          <div id="rhPlayWhere" class="rh-play-where">Next note's place on the neck shows here.</div>
          <div id="rhPlayFretboard" class="rh-fretboard"></div>
        </div>
      </section>

      <section class="rh-pane" id="rhPaneSongs">
        <div class="rh-controls">
          <button id="rhImportFile" class="btn btn-ghost small">Import song, video or MIDI...</button>
          <button id="rhImportFolder" class="btn btn-ghost small">Import song folder...</button>
          <button id="rhImportArrangement" class="btn btn-ghost small" title="Rocksmith-style arrangement XML (from DLC Builder / EOF): real string, fret and techniques for every note. Pick one XML or the folder holding them; song audio next to it becomes the backing.">Import chart XML (exact fingering)...</button>
          <button id="rhRevealInbox" class="btn btn-ghost small">Reveal Inbox</button>
          <button id="rhRefreshCharts" class="btn btn-ghost small">Refresh</button>
        </div>
        <div id="rhCareer" class="rh-career"></div>
        <p class="rh-section-title">Charts</p>
        <div id="rhChartList" class="rh-chart-list"><div class="rh-empty">No charts yet. Import a song or capture an idea to get started.</div></div>
      </section>

      <section class="rh-pane" id="rhPaneTuner">
        <div class="rh-controls">
          <strong>Rocksmith 2014</strong>
          <select class="select" id="rhEdition" aria-label="Rocksmith edition">
            <option value="steam">Steam</option>
            <option value="mac">RS Re-ARMed · Mac</option>
            <option value="learn">RS Re-ARMed · Learn &amp; Play</option>
          </select>
          <button id="rhLaunchRS" class="btn btn-ghost small">Launch game</button>
          <button id="rhCheckRig" class="btn btn-ghost small">Check input</button>
          <span id="rhRigFormat"></span>
          <span id="rhRigLevel"></span>
        </div>
        <div id="rhRigAdvice"></div>
        <div id="rhRigResult" role="status"></div>
        <div class="rh-tuner">
          <div id="rhTunerNote" class="rh-tuner-note">--</div>
          <div id="rhTunerHz" class="rh-tuner-hz">-- Hz</div>
          <div class="rh-tuner-needle-track"><div id="rhTunerNeedle" class="rh-tuner-needle"></div></div>
        </div>
      </section>

      <section class="rh-pane" id="rhPaneArcade">
        <div class="rh-controls">
          <label>Tuning <select id="rhNinjaTuning" class="select"></select></label>
          <label>Frets <select id="rhNinjaFrets" class="select">
            <option value="3">Open to 3rd (first lessons)</option>
            <option value="5">Open to 5th</option>
            <option value="7">Open to 7th</option>
            <option value="12">Whole neck to 12th</option>
          </select></label>
          <label>Strings <select id="rhNinjaStrings" class="select">
            <option value="all">All six</option>
            <option value="low">Low three (E A D)</option>
            <option value="high">High three (G B e)</option>
          </select></label>
          <label><input type="checkbox" id="rhNinjaNatural" /> Natural notes only (no sharps)</label>
          <label><input type="checkbox" id="rhNinjaOthers" /> Show every place it lives</label>
        </div>
        <div class="rh-arcade">
          <div class="rh-arcade-head">
            <div id="rhNinjaTarget" class="rh-arcade-target">--</div>
            <div id="rhNinjaWhere" class="rh-arcade-where">Press Start - a note appears with where to play it.</div>
          </div>
          <div id="rhNinjaFretboard" class="rh-fretboard"></div>
          <div class="rh-arcade-stats">
            <span>Streak <b id="rhNinjaStreak">0</b></span>
            <span>Best <b id="rhNinjaBest">0</b></span>
            <span>Hits <b id="rhNinjaHits">0</b></span>
            <span class="rh-arcade-heard">Hearing <b id="rhNinjaHeard">--</b></span>
          </div>
          <button id="rhNinjaStart" class="btn btn-record"><span id="rhNinjaStartLabel">Start</span></button>
        </div>
      </section>

      <section class="rh-pane" id="rhPaneCapture">
        <div class="rh-controls">
          <label>Seconds <input type="number" id="rhCapSeconds" min="2" max="60" value="12" style="width:60px" /></label>
          <label>BPM <input type="number" id="rhCapBpm" min="40" max="240" value="120" style="width:60px" /></label>
          <button id="rhCapSave" class="btn btn-ghost small">Save that</button>
          <button id="rhCapWave" class="btn btn-ghost small">Refresh waveform</button>
          <span class="rh-spacer"></span>
          <button id="rhExportLoopBtn" class="btn btn-ghost small">Export loop (bars)</button>
          <button id="rhExportSliceBtn" class="btn btn-ghost small">Export slices</button>
        </div>
        <div class="rh-wave-wrap"><canvas id="rhWave"></canvas></div>
      </section>
    `;
  }

  /* ---------------- sub nav ---------------- */

  function initSubnav() {
    const buttons = Array.from(document.querySelectorAll(".rh-subnav button"));
    const panes = {
      routine: document.getElementById("rhPaneRoutine"),
      play: document.getElementById("rhPanePlay"),
      songs: document.getElementById("rhPaneSongs"),
      tuner: document.getElementById("rhPaneTuner"),
      arcade: document.getElementById("rhPaneArcade"),
      capture: document.getElementById("rhPaneCapture"),
    };
    buttons.forEach((b) => {
      b.addEventListener("click", () => {
        RH.pane = b.dataset.pane;
        buttons.forEach((o) => o.classList.toggle("on", o === b));
        Object.entries(panes).forEach(([k, el]) => el.classList.toggle("on", k === RH.pane));
        if (RH.pane === "play" || RH.pane === "capture") requestAnimationFrame(resizeCanvases);
        if (RH.pane === "songs") refreshCharts();
        if (RH.pane === "routine") window.dispatchEvent(new CustomEvent("rh:routine-shown"));
      });
    });
  }

  /* ---------------- live state ---------------- */

  function onLive(live) {
    RH.live = live;
    renderLiveStrip(live);
    if (RH.pane === "tuner") renderTuner(live);
    if (RH.pane === "arcade") judgeNinja(live);
    handleStarPowerPedal(live);
  }

  function renderLiveStrip(live) {
    const noteEl = document.getElementById("rhLiveNote");
    const meter = document.getElementById("rhLiveMeter");
    const held = document.getElementById("rhLiveHeld");
    if (live.hz && live.clarity > 0.5) {
      noteEl.textContent = midiToName(hzToMidi(live.hz));
      noteEl.classList.remove("quiet");
    } else {
      noteEl.textContent = "--";
      noteEl.classList.add("quiet");
    }
    meter.style.width = clamp((live.rms || 0) * 400, 0, 100) + "%";
    held.innerHTML = (live.held || []).map((m) => `<span>${midiToName(m)}</span>`).join(" ");
  }

  function rigLevel(live) {
    if (!(live.rms > 0.0001)) return "Play a string · check your input if silent";
    const db = Math.round(20 * Math.log10(live.rms));
    return db + " dBFS RMS · " + (live.hz > 0 && live.clarity > 0.55 ? "pitch detected" : "play one clear note");
  }

  function initRocksmith() {
    const el = id => document.getElementById(id);
    const monitor = el("rhMonitorExt");
    const advice = () => {
      el("rhRigAdvice").textContent = monitor.checked
        ? "GHS guitar output muted. Monitor through the game or Console. Backing stays audible."
        : "GHS guitar output on. Turn down the in-game guitar to avoid doubling. Select the same dry cable or interface in both apps.";
    };
    let revision = 0;
    monitor.addEventListener("change", () => { revision++; advice(); });
    async function check() {
      const token = ++revision;
      try {
        const info = await callNative("rhRigInfo");
        if (token !== revision || !info) return;
        monitor.checked = info.external;
        advice();
        el("rhRigFormat").textContent = info.rate && info.frames
          ? info.rate + " Hz · " + info.frames + " frames · " + (1000 * info.frames / info.rate).toFixed(2) + " ms per block"
          : "Start audio in GHS or your DAW.";
      } catch { el("rhRigFormat").textContent = "Input status unavailable"; }
    }
    el("rhCheckRig").onclick = check;
    el("rhLaunchRS").onclick = async () => {
      try {
        el("rhRigResult").textContent = await callNative("rhLaunchRocksmith", el("rhEdition").value);
      } catch { el("rhRigResult").textContent = "Launch unavailable. Open the game manually."; }
    };
    advice();
    check();
  }

  function renderTuner(live) {
    document.getElementById("rhRigLevel").textContent = rigLevel(live);
    const noteEl = document.getElementById("rhTunerNote");
    const hzEl = document.getElementById("rhTunerHz");
    const needle = document.getElementById("rhTunerNeedle");
    if (!live.hz || live.clarity < 0.5) {
      noteEl.textContent = "--";
      hzEl.textContent = "-- Hz";
      needle.style.left = "50%";
      needle.classList.remove("in-tune");
      return;
    }
    const exact = hzToMidi(live.hz);
    const nearest = Math.round(exact);
    const cents = (exact - nearest) * 100;
    noteEl.textContent = midiToName(nearest);
    hzEl.textContent = live.hz.toFixed(1) + " Hz, " + (cents >= 0 ? "+" : "") + cents.toFixed(0) + " cents";
    const pct = clamp(50 + cents / 50 * 50, 2, 98);
    needle.style.left = pct + "%";
    needle.classList.toggle("in-tune", Math.abs(cents) < 6);
  }

  /* CC edge-triggering: rhLive.cc is [[num,val,serial],...]; a serial only
     changes when that controller actually moves, so compare serials rather
     than values to avoid re-triggering on every 30 Hz tick. */
  function handleStarPowerPedal(live) {
    for (const [num, val, serial] of live.cc || []) {
      if (num !== 64) continue;
      const prevSerial = RH.ccSeen.get(num);
      RH.ccSeen.set(num, serial);
      if (prevSerial === undefined || serial === prevSerial) continue;
      if (val > 0.5 && RH.session && RH.session.starPower >= 100 && !RH.session.starActive) {
        RH.session.starActive = true;
        RH.session.starUntil = performance.now() + 12000;
        document.getElementById("rhSpWrap").classList.add("rh-sp-ready");
        burst("STAR POWER!");
      }
    }
  }

  /* ---------------- canvases ---------------- */

  function resizeCanvases() {
    for (const id of ["rhCanvas", "rhWave", "rhOverview"]) {
      const cv = document.getElementById(id);
      if (!cv || !cv.isConnected) continue;
      const rect = (id === "rhOverview" ? cv : cv.parentElement).getBoundingClientRect();
      const dpr = window.devicePixelRatio || 1;
      cv.width = Math.max(1, Math.round(rect.width * dpr));
      cv.height = Math.max(1, Math.round(rect.height * dpr));
    }
  }
  window.addEventListener("resize", () => requestAnimationFrame(resizeCanvases));

  /* ---------------- note highway game ---------------- */

  const LOOKAHEAD_SEC = 3.0;
  const HIT_PERFECT = 0.06, HIT_GOOD = 0.15, MISS_WINDOW = 0.22;

  function chartNoteRange() {
    if (!RH.chart || !RH.chart.notes.length) return [48, 72];
    let lo = Infinity, hi = -Infinity;
    for (const [, , m] of RH.chart.notes) { lo = Math.min(lo, m); hi = Math.max(hi, m); }
    return [lo - 2, hi + 2];
  }

  function activeNotesForDensity() {
    const notes = RH.chart ? RH.chart.notes : [];
    if (!RH.settings.dynamicDifficulty || RH.session.density >= 1) return notes;
    const keep = Math.max(1, Math.round(1 / RH.session.density));
    return notes.filter((_, i) => i % keep === 0);
  }

  function gameTick() {
    requestAnimationFrame(gameTick);
    const cv = document.getElementById("rhCanvas");
    if (!cv || !RH.live || RH.pane !== "play") return;
    const ctx = cv.getContext("2d");
    const w = cv.width, h = cv.height;
    ctx.clearRect(0, 0, w, h);

    const pos = (RH.live.pos || 0) + RH.settings.latencyMs / 1000;
    const hitY = h * 0.84;
    let hi; // pitch-lanes view only

    trackRun(pos);
    drawOverview(pos);
    syncVideo(pos);
    if (RH.plan && RH.planTuning !== currentTuning().join(",")) rebuildPlan();
    const three = RH.settings.view === "3d" && window.RH3D && RH3D.ready;
    if (three) draw3D(ctx, w, h, pos);
    else if (RH.settings.stage) drawPerformer(ctx, w, h, pos);
    else drawStageBackground(ctx, w, h, hitY, pos);

    if (RH.settings.view === "lanes") {
      ctx.strokeStyle = "rgba(255,255,255,0.18)";
      ctx.lineWidth = 2;
      ctx.beginPath(); ctx.moveTo(0, hitY); ctx.lineTo(w, hitY); ctx.stroke();
    }

    if (!RH.chart) {
      ctx.fillStyle = "rgba(255,255,255,0.35)";
      ctx.font = "14px sans-serif";
      ctx.fillText("Load a chart from the Songs tab to play along.", 16, h / 2);
      drawLiveMarker(ctx, w, hitY);
      return;
    }

    const notes = activeNotesForDensity();
    const memoryCutoff = RH.settings.memoryMode ? 0.6 : LOOKAHEAD_SEC;
    const neck = !three && RH.settings.view !== "lanes";
    const tuning = currentTuning();
    let geo = null, lo = 0, span = 1;
    if (three) { /* drawn above */ } else if (neck) {
      geo = neckGeometry(w, h, notes, pos);
      drawNeckFloor(ctx, geo, notes, pos);
      if (RH.settings.hands && RH.plan) RHStage.drawFrettingHand(ctx, geo, RHCoach.handAt(RH.plan, pos), window.devicePixelRatio || 1);
    } else {
      [lo, hi] = chartNoteRange();
      span = Math.max(1, hi - lo);
      drawPitchAxis(ctx, w, hitY, lo, hi, span);
    }

    // A chord is one strum: hitting (or missing) one of its notes settles the whole chord.
    const settleChord = (i, mark) => {
      const c = notes[i].length >= 7 ? notes[i][6] : -1;
      if (c < 0) return;
      for (let j = Math.max(0, i - 8); j < Math.min(notes.length, i + 9); j++)
        if (j !== i && notes[j].length >= 7 && notes[j][6] === c) { RH.session.judged.add(j); RH.marks.set(notes[j], mark); }
    };
    const chordLabelled = new Set();

    let nextUp = null; // the soonest un-judged note - drives the big "Play this" readout
    for (let i = 0; i < notes.length; i++) {
      const [t, dur, midi] = notes[i];
      const dt = t - pos;
      if (t < RH.runFrom - 0.05 || RH.jump) continue; // before the part being practised, or mid-jump
      if (dt < -MISS_WINDOW || dt > LOOKAHEAD_SEC) {
        if (dt < -MISS_WINDOW && !RH.session.judged.has(i)) { judgeMiss(i); RH.marks.set(notes[i], 0); settleChord(i, 0); }
        continue;
      }
      if (dt > memoryCutoff) continue;
      const judged = RH.session.judged.has(i);
      if (!judged && (nextUp === null || dt < nextUp.dt)) nextUp = { dt, midi, note: notes[i] };

      let hitX = null;
      if (three) { /* the tab strip shows it */ } else if (neck) {
        hitX = drawNeckNote(ctx, geo, notePosition(notes[i], tuning), dt, dur, judged, notes[i], chordLabelled);
      } else {
        const y = hitY - dt / LOOKAHEAD_SEC * hitY;
        const x = ((midi - lo) / span) * (w * 0.9) + w * 0.05;
        const noteH = Math.max(18, (dur / LOOKAHEAD_SEC) * hitY);
        const blockW = Math.min(34, w * 0.9 / Math.max(1, span) + 12);
        ctx.fillStyle = judged ? "rgba(94,200,184,0.25)" : "rgba(94,200,184,0.85)";
        ctx.fillRect(x - blockW / 2, y - noteH, blockW, noteH);
        if (!judged) {
          ctx.fillStyle = "#07201c";
          ctx.font = "700 12px sans-serif";
          ctx.textAlign = "center";
          ctx.fillText(midiToName(midi), x, y - noteH / 2 + 4);
        }
        hitX = { x, y: hitY };
      }

      if (RH.settings.waitMode && !judged && Math.abs(dt) < 0.05) {
        maybeWaitForNote(midi);
      }
      if (!judged && Math.abs(dt) <= HIT_GOOD) {
        const c = notes[i].length >= 7 ? notes[i][6] : -1;
        const chordMatch = c >= 0 && notes.some((n, j) => Math.abs(j - i) <= 8 && n[6] === c && noteMatches(n[2]));
        if (noteMatches(midi) || chordMatch) {
          noteTiming(dt);
          const perfect = judgeHit(i, Math.abs(dt));
          RH.marks.set(notes[i], perfect ? 2 : 1);
          settleChord(i, perfect ? 2 : 1);
          if (hitX) spawnHitParticles(hitX.x, hitX.y, perfect);
        }
      }
    }

    if (neck) drawNeckLanding(ctx, geo, nextUp, tuning);
    drawSection(ctx, pos);
    if (three) drawMoveReadout(ctx, w, pos); else drawNextNoteReadout(ctx, w, nextUp);
    updatePlayFretboard(nextUp);
    if (RH.editing) drawEditHint(ctx, w, h, pos);
    if (neck) drawNeckLive(ctx, geo, tuning); else if (!three) drawLiveMarker(ctx, w, hitY);
    if (neck && RH.settings.hands && RH.plan && !RH.video) drawPickInset(ctx, w, h, pos, tuning);
    updateParticles(ctx);
    drawMissFlash(ctx, w, h);
    updateHud();

    if (RH.loop.active && RH.loop.b != null && RH.wantPlay && RH.live.playing && pos >= RH.loop.b) {
      if (!RH.loop.jumping) { RH.loop.jumping = true; saveRun(); callNative("rhTransport", true, RH.loop.a || 0, 1.0); }
    } else {
      RH.loop.jumping = false;
      checkSongEnd(pos);
    }
  }

  /* ---------------- runs, results and saved bests ----------------
     Logic lives in rh-coach.js. A run starts at the top of the song or at the
     start of a loop; going back re-opens the notes ahead so they can be hit
     again (loops used to go quiet after the first pass). */

  function startRun(from, keepScore) {
    RH.runFrom = from;
    RH.marks = new Map();
    RH.assisted = false;
    if (keepScore && RH.session) { RH.session.judged.clear(); return; } // looping: the streak carries on
    RH.session = Object.assign(newSession(), { density: RH.session ? RH.session.density : 1 });
    RH.fx.comboMilestone = 0;
  }

  function trackRun(pos) {
    // After asking the engine to jump, a few old positions still arrive: wait for the new one.
    if (RH.jump) {
      if (Math.abs(pos - RH.jump.to) < 0.8 || performance.now() > RH.jump.until) { RH.jump = null; RH.lastPos = pos; }
      return;
    }
    if (RH.chart && RH.waitingForNote == null && pos < RH.lastPos - 0.3) startRun(Math.max(0, pos), RH.loop.active);
    RH.lastPos = pos;
    if (RH.live.playing && (RH.settings.waitMode || (RH.settings.dynamicDifficulty && RH.session.density < 1))) RH.assisted = true;
  }

  function currentSummary() {
    return RHCoach.summarize({ chart: RH.chart, marks: RH.marks, rate: RH.settings.rate, fromTop: RH.runFrom < 0.5,
      score: RH.session.score, maxCombo: RH.session.maxCombo });
  }

  /** Folds what was just played into the bests (sections count even mid-song). */
  function saveRun() {
    if (!RH.chart || !RH.chart.id || !RH.marks.size) return null;
    const sum = currentSummary();
    const before = RHCoach.venueFor(RHCoach.totalStars(RH.stats));
    const change = RHCoach.record(RH.stats, RH.chart.id, RH.chart.title || "Untitled", sum, { assisted: RH.assisted });
    const after = RHCoach.venueFor(RHCoach.totalStars(RH.stats));
    const text = JSON.stringify(RH.stats);
    try { localStorage.setItem("rhStats", text); } catch (e) { /* private mode: the plugin file still has it */ }
    callNative("rhStatsSave", text);
    return { sum, change, venue: after, moved: after.index > before.index };
  }

  async function loadStats() {
    let raw = await callNative("rhStatsLoad");
    if (!raw) { try { raw = localStorage.getItem("rhStats"); } catch (e) { raw = null; } }
    RH.stats = RHCoach.readStats(raw || "");
    renderCareer();
  }

  function checkSongEnd(pos) {
    if (!RH.chart || !RH.wantPlay || RH.loop.active || RH.waitingForNote != null || !RH.chart.notes.length) return;
    if (RH.jump) return;
    const last = RH.chart.lastNoteEnd, now = performance.now();
    if (RH.live.playing) RH.stoppedAt = 0; else if (!RH.stoppedAt) RH.stoppedAt = now;
    const stopped = RH.stoppedAt && now - RH.stoppedAt > 700; // the engine stops itself when the audio runs out
    if (pos < last + 0.6 && !stopped) return;
    if (pos < last * 0.9) { setPlaying(false); return; } // stopped early for another reason: no results
    // Anything the audio cut off before it could be judged counts as missed.
    RH.chart.notes.forEach((n) => { if (n[0] >= RH.runFrom && !RH.marks.has(n)) RH.marks.set(n, 0); });
    setPlaying(false);
    const res = saveRun();
    RH.jump = { to: 0, until: performance.now() + 1500 };
    callNative("rhTransport", false, 0, 1.0);
    if (res) showResults(res);
    startRun(0);
  }

  const starText = (n) => "\u2605".repeat(n) + "\u2606".repeat(5 - n);
  const pct = (v) => Math.round(v * 100) + "%";

  function showResults(res) {
    const el = document.getElementById("rhResults"), { sum, change, venue, moved } = res;
    const best = (RH.stats.songs[RH.chart.id] || {}).best;
    const head = moved ? "New venue: " + venue.venue.name : change.newBest ? "New best" : RH.assisted ? "Good practice" : sum.accuracy >= 0.7 ? "Nice run" : "Run finished";
    const speed = sum.rate < 0.95 ? " at " + sum.rate.toFixed(2) + "x speed" : "";
    el.innerHTML = `
      <div class="rh-res-card" role="dialog" aria-label="Results">
        <h3>${escapeHtml(head)}</h3>
        <div class="rh-res-stars" aria-label="${sum.stars} of 5 stars">${starText(sum.stars)}</div>
        <div class="rh-res-nums"><span><b>${pct(sum.accuracy)}</b> hit${speed}</span><span><b>${sum.maxCombo}</b> best streak</span><span><b>${sum.score.toLocaleString()}</b> points</span></div>
        <div class="rh-res-sections">${sum.sections.map((s) => `<div class="${sum.weakest && s.start === sum.weakest.start ? "weak" : ""}"><span>${escapeHtml(s.name)}</span><i><b style="width:${s.done ? Math.round(s.accuracy * 100) : 0}%"></b></i><em>${s.done ? pct(s.accuracy) : "not played"}</em></div>`).join("")}</div>
        <p>${RH.assisted ? "Wait mode and dynamic difficulty runs are practice, so they don't change your best." : best && !change.newBest ? "Your best: " + starText(best.stars) + " " + pct(best.accuracy) + (best.rate < 0.95 ? " at " + best.rate.toFixed(2) + "x" : "") : venue.next ? venue.toNext + (venue.toNext === 1 ? " star" : " stars") + " to " + escapeHtml(venue.next.name) : "Top venue reached"}</p>
        <div class="rh-res-actions">
          ${sum.weakest ? `<button id="rhResPractise" class="btn btn-record">Practice ${escapeHtml(sum.weakest.name)} slowly</button>` : ""}
          <button id="rhResAgain" class="btn btn-ghost">Play again</button>
          <button id="rhResClose" class="btn btn-ghost">Close</button>
        </div>
      </div>`;
    el.hidden = false;
    const close = () => { el.hidden = true; };
    document.getElementById("rhResClose").addEventListener("click", close);
    document.getElementById("rhResAgain").addEventListener("click", () => { close(); setLoop(null, null); startRun(0); setPlaying(true, 0); });
    if (sum.weakest) document.getElementById("rhResPractise").addEventListener("click", () => { close(); practise(sum.weakest); });
    el.querySelector("button").focus({ preventScroll: true });
  }

  /** Loop one section at 0.75x, with a little run-up. */
  function practise(section) {
    const a = Math.max(0, section.start - 0.6), b = section.end + 0.25;
    const rate = document.getElementById("rhRate");
    rate.value = "0.75"; rate.dispatchEvent(new Event("input"));
    setLoop(a, b);
    startRun(a);
    setPlaying(true, a);
    showToast("Looping " + section.name + " at 0.75x. Raise the rate when it feels easy.", "success");
  }

  function setLoop(a, b) {
    RH.loop.a = a; RH.loop.b = b; RH.loop.active = a != null && b != null;
    document.getElementById("rhLoopToggle").textContent = "Loop: " + (RH.loop.active ? "on" : "off");
  }

  /** Where the song is, counting a jump the engine has not confirmed yet. */
  const hereNow = () => RH.jump ? RH.jump.to : RH.live ? RH.live.pos : 0;

  function setPlaying(on, from) {
    RH.wantPlay = on;
    document.getElementById("rhPlayBtn").textContent = on ? "Pause" : "Play";
    RH.stoppedAt = 0;
    if (on && from != null) RH.jump = { to: from, until: performance.now() + 1500 };
    if (on) { document.getElementById("rhResults").hidden = true; callNative("rhTransport", true, from != null ? from : hereNow(), 1.0); }
  }

  function renderCareer() {
    const el = document.getElementById("rhCareer");
    if (!el) return;
    const total = RHCoach.totalStars(RH.stats), v = RHCoach.venueFor(total);
    const from = v.venue.stars, to = v.next ? v.next.stars : total || 1;
    el.innerHTML = `<div><b>${escapeHtml(v.venue.name)}</b><span>${total} ${total === 1 ? "star" : "stars"}</span></div>
      <i><b style="width:${v.next ? Math.round((total - from) / (to - from) * 100) : 100}%"></b></i>
      <span>${v.next ? v.toNext + (v.toNext === 1 ? " more star" : " more stars") + " to play the " + escapeHtml(v.next.name.toLowerCase()) : "You're headlining the biggest stage"}</span>`;
  }

  /* ---------------- performer + hands (drawing is in rh-stage.js) ---------------- */

  function drawPerformer(ctx, w, h, pos) {
    const venue = RHCoach.venueFor(RHCoach.totalStars(RH.stats)).venue.id;
    const beatLen = 60 / (RH.chart && RH.chart.bpm > 30 ? RH.chart.bpm : 100);
    const clock = RH.chart ? pos : performance.now() / 1000;
    const moving = !RH.chart || RH.live.playing;
    const beat = moving ? ((clock / beatLen) % 1 + 1) % 1 : 0.5;
    const ses = RH.session, rock = ses ? ses.rock : 50, star = !!(ses && ses.starActive);
    RHStage.drawVenue(ctx, w, h, { venue, beat, time: clock, rock, star });
    // Keep the notes readable: darken the middle where they travel.
    const g = ctx.createLinearGradient(w * 0.2, 0, w * 0.8, 0);
    g.addColorStop(0, "rgba(10,8,12,0)"); g.addColorStop(0.35, "rgba(10,8,12,0.6)"); g.addColorStop(0.65, "rgba(10,8,12,0.6)"); g.addColorStop(1, "rgba(10,8,12,0)");
    ctx.fillStyle = g; ctx.fillRect(0, 0, w, h * 0.66);
    let strum = 0, up = false, reach = 0.3;
    if (RH.plan && RH.plan.length) {
      const hand = RHCoach.handAt(RH.plan, pos), m = hand.current;
      if (m && m.stroke) { strum = clamp((pos - m.t) / 0.12, 0, 1); up = m.stroke === "U"; }
      reach = clamp(hand.hand / 15, 0, 1);
    }
    const size = Math.min(h * 0.5, w * 0.3);
    RHStage.drawGuitarist(ctx, Math.max(size * 0.32, w * 0.105), h * 0.64, size,
      { beat, strum, up, reach, rock, combo: ses ? ses.combo : 0, miss: RH.fx.missFlash, star });
  }

  function drawPickInset(ctx, w, h, pos, tuning) {
    const dpr = window.devicePixelRatio || 1;
    const i = RHCoach.momentIndex(RH.plan, pos), m = RH.plan[i] || null, next = RH.plan[i + 1] || null;
    const iw = clamp(w * 0.21, 120 * dpr, 230 * dpr), ih = Math.min(iw * 0.62, h * 0.4);
    if (w < 480 * dpr) return; // no room beside the highway on a narrow window
    RHStage.drawPickingHand(ctx, w - iw - 10 * dpr, 10 * dpr, iw, ih,
      { moment: m, since: m ? pos - m.t : 9, next, until: next ? next.t - pos : 9, strings: tuning.length, colors: STRING_COLORS, dpr });
  }

  /** Share of the stage height the tab takes in 3D: 30%, more in a short window so the strings stay readable. */
  const tabPart = (h) => clamp(118 * (window.devicePixelRatio || 1) / Math.max(1, h), 0.3, 0.42);

  function draw3D(ctx, w, h, pos) {
    const dpr = window.devicePixelRatio || 1, tuning = currentTuning(), plan = RH.plan || [];
    const i = plan.length ? RHCoach.momentIndex(plan, pos) : -1, m = plan[i] || null, next = plan[i + 1] || null;
    RH3D.render({ hand: plan.length ? RHCoach.handAt(plan, pos) : null, hands: RH.settings.hands, moment: m, since: m ? pos - m.t : 9, next, until: next ? next.t - pos : 9,
      strings: tuning.length, colors: STRING_COLORS, bottom: plan.length ? tabPart(h) : 0, spots: !RH.settings.hands || RH.editing });
    if (plan.length) RHStage.drawTab(ctx, 0, h * (1 - tabPart(h)), w, h * tabPart(h), { plan, index: i, pos, strings: tuning.length, colors: STRING_COLORS, names: tuning.map(pitchClassName), dpr, marks: RH.marks });
  }

  /** What the hand does next, in words: "Shift the hand to fret 9, finger 1". */
  function drawMoveReadout(ctx, w, pos) {
    if (!RH.plan) return;
    const i = RHCoach.momentIndex(RH.plan, pos), next = RH.plan[i + 1];
    if (!next || next.t - pos > LOOKAHEAD_SEC) return;
    const dpr = window.devicePixelRatio || 1;
    ctx.textAlign = "center"; ctx.fillStyle = "#fff"; ctx.font = `700 ${17 * dpr}px sans-serif`;
    const text = RHCoach.describeMove(RH.plan[i], next), tw = ctx.measureText(text).width + 26 * dpr;
    ctx.fillStyle = "rgba(14,8,12,0.8)"; roundRect(ctx, w / 2 - tw / 2, 9 * dpr, tw, 31 * dpr, 9 * dpr); ctx.fill();
    ctx.fillStyle = "#fff"; ctx.fillText(text, w / 2, 30 * dpr);
  }

  /** Turns the 3D view on or off. The library loads the first time it's asked for. */
  async function applyView() {
    const on = RH.settings.view === "3d", cams = document.getElementById("rhCams");
    const holder = document.querySelector(".rh-stage");
    if (on) {
      try { await RH3D.load(); RH3D.mount(holder); RH3D.onTap(tapNeck); }
      catch (e) {
        console.error("3D view:", e);
        RH.settings.view = "neck"; document.getElementById("rhView").value = "neck";
        showToast("3D isn't available here, so this is the flat neck view", "error");
      }
    }
    const live = RH.settings.view === "3d";
    if (window.RH3D && RH3D.ready) RH3D.show(live);
    cams.hidden = !live;
    holder.classList.toggle("is-3d", live);
    document.querySelector(".rh-play-fret").hidden = live; // the tab strip already says where
    requestAnimationFrame(resizeCanvases);
  }

  function rebuildPlan() {
    RH.plan = null;
    if (!RH.chart || !RH.chart.notes || !RH.chart.notes.length) return;
    const tuning = currentTuning();
    RH.plan = RHCoach.buildPlan(RH.chart.notes, (n) => notePosition(n, tuning));
    RH.planTuning = tuning.join(",");
    callNative("rhGuideNotes", RHLesson.guideRows(RH.plan));
  }

  /* ---------------- guitar-neck highway ----------------
     The genre view for real guitar: the neck lies across the bottom of the
     stage (strings as rows, frets as columns) and notes travel toward it in
     perspective, each as a gem on its own string carrying its fret number.
     A band on the neck shows where the hand should sit for what's coming,
     and the next note's landing spot is marked with its name. Charts are
     pitches only, so each note's string/fret is chosen to keep the hand
     moving as little as possible (a suggestion, not the one true fingering). */

  const NOTE_POS = new WeakMap(); // chart note -> { string, fret }
  let notePosKey = "";

  /** Arrangement-XML charts bring their own tuning (and 4 strings for bass). */
  function currentTuning() {
    if (RH.chart && Array.isArray(RH.chart.tuning) && RH.chart.tuning.length) return RH.chart.tuning;
    const chosen = (TUNINGS[(NINJA.prefs && NINJA.prefs.tuning) || "standard"] || TUNINGS.standard).notes;
    if (!RH.chart || !RH.chart.notes) return chosen;
    if (RH.chart.reachFor !== chosen) { // once per chart and chosen tuning
      RH.chart.reachFor = chosen;
      RH.chart.reach = RHCoach.reachTuning(RH.chart.notes, chosen);
    }
    return RH.chart.reach ? RH.chart.reach.notes : chosen;
  }

  /** True when the chart's notes carry the real string/fret (imported arrangement XML). */
  function chartHasPositions() { return !!(RH.chart && RH.chart.positions); }

  /** Suggested place for a chart note, worked out once per chart + tuning, in time order. */
  function notePosition(note, tuning) {
    if ((chartHasPositions() || note.placed) && note.length >= 5) return { string: note[3], fret: note[4] };
    const key = tuning.join(",");
    if (key !== notePosKey || !NOTE_POS.has(note)) {
      notePosKey = key;
      let prev = null;
      for (const n of (RH.chart ? RH.chart.notes : [])) {
        const p = n.placed ? { string: n[3], fret: n[4] } : bestPosition(fretPositions(n[2], tuning, 15), prev);
        NOTE_POS.set(n, p);
        if (p) prev = p;
      }
    }
    return NOTE_POS.get(note) || null;
  }

  function neckGeometry(w, h, notes, pos) {
    // Fret window follows the music: frets used in the next few seconds, at least 0-12.
    let maxFret = 12;
    const tuning = currentTuning();
    for (const n of notes) {
      const dt = n[0] - pos;
      if (dt < -0.5) continue;
      if (dt > LOOKAHEAD_SEC) break;
      const p = notePosition(n, tuning);
      if (p) maxFret = Math.max(maxFret, Math.min(24, p.fret + 1));
    }
    const left = w * 0.07, right = w * 0.97, openW = (right - left) * 0.06;
    const nut = left + openW;
    const wires = [nut];
    const weights = [];
    for (let f = 1; f <= maxFret; f++) weights.push(Math.pow(0.965, f));
    const total = weights.reduce((a, b) => a + b, 0);
    let x = nut;
    weights.forEach((wt) => { x += (wt / total) * (right - nut); wires.push(x); });
    const top = h * 0.66, bottom = h * 0.92;
    return {
      w, h, maxFret, wires, nut, left, right, top, bottom,
      cx: w / 2, horizon: h * 0.06, depth: 3.4,
      strings: tuning.length,
      fretX: (f) => f === 0 ? left + openW / 2 : (wires[f - 1] + wires[Math.min(f, maxFret)]) / 2,
      rowY: (s) => top + ((tuning.length - 1 - s) / Math.max(1, tuning.length - 1)) * (bottom - top), // highest string on top
    };
  }

  /** Board point (x, y on the neck) at depth z (0 = on the neck, 1 = far) -> screen. */
  function project(geo, x, y, z) {
    const k = 1 / (1 + Math.max(0, z) * geo.depth);
    return { x: geo.cx + (x - geo.cx) * k, y: geo.horizon + (y - geo.horizon) * k, k };
  }

  function drawNeckFloor(ctx, geo, notes, pos) {
    const dpr = window.devicePixelRatio || 1;
    // Highway floor: the neck stretched into the distance.
    const a = project(geo, geo.left, geo.bottom + 10 * dpr, 0), b = project(geo, geo.right, geo.bottom + 10 * dpr, 0);
    const c = project(geo, geo.right, geo.bottom, 1), d = project(geo, geo.left, geo.bottom, 1);
    const floor = ctx.createLinearGradient(0, d.y, 0, a.y);
    floor.addColorStop(0, "rgba(42,33,25,0.15)");
    floor.addColorStop(1, "rgba(42,33,25,0.85)");
    ctx.fillStyle = floor;
    ctx.beginPath(); ctx.moveTo(a.x, a.y); ctx.lineTo(b.x, b.y); ctx.lineTo(c.x, c.y); ctx.lineTo(d.x, d.y); ctx.closePath(); ctx.fill();

    // Hand-position band: the chart's own anchor (where the charter put the hand),
    // else the frets the next couple of seconds need.
    const tuning = currentTuning();
    let lo = Infinity, hi = -Infinity;
    const anchors = RH.chart && RH.chart.anchors;
    if (anchors && anchors.length) {
      let current = null;
      for (const a of anchors) { if (a[0] <= pos + 0.25) current = a; else break; }
      if (current) { lo = Math.max(1, current[1]); hi = Math.min(geo.maxFret, current[1] + Math.max(1, Math.round(current[2])) - 1); }
    }
    if (!(lo <= hi)) for (const n of notes) {
      const dt = n[0] - pos;
      if (dt < -0.2) continue;
      if (dt > 2.0) break;
      const p = notePosition(n, tuning);
      if (p && p.fret > 0) { lo = Math.min(lo, p.fret); hi = Math.max(hi, p.fret); }
    }
    if (lo <= hi) {
      const x0 = geo.wires[lo - 1], x1 = geo.wires[Math.min(hi, geo.maxFret)];
      const p0 = project(geo, x0, geo.bottom, 0), p1 = project(geo, x1, geo.bottom, 0);
      const p2 = project(geo, x1, geo.bottom, 1), p3 = project(geo, x0, geo.bottom, 1);
      ctx.fillStyle = "rgba(94,200,184,0.08)";
      ctx.beginPath(); ctx.moveTo(p0.x, p0.y); ctx.lineTo(p1.x, p1.y); ctx.lineTo(p2.x, p2.y); ctx.lineTo(p3.x, p3.y); ctx.closePath(); ctx.fill();
      ctx.fillStyle = "rgba(94,200,184,0.18)";
      ctx.fillRect(x0, geo.top - 14 * dpr, x1 - x0, geo.bottom - geo.top + 28 * dpr);
    }

    // Fret wires running into the distance, numbers under the neck.
    geo.wires.forEach((x, i) => {
      const near = project(geo, x, geo.bottom, 0), far = project(geo, x, geo.bottom, 1);
      ctx.strokeStyle = i === 0 ? "rgba(232,226,212,0.55)" : "rgba(169,163,154,0.22)";
      ctx.lineWidth = (i === 0 ? 3 : 1) * dpr;
      ctx.beginPath(); ctx.moveTo(near.x, near.y); ctx.lineTo(far.x, far.y); ctx.stroke();
    });

    // The neck itself, where notes land.
    ctx.fillStyle = "rgba(42,33,25,0.95)";
    ctx.fillRect(geo.nut, geo.top - 14 * dpr, geo.right - geo.nut, geo.bottom - geo.top + 28 * dpr);
    if (lo <= hi) {
      ctx.fillStyle = "rgba(94,200,184,0.16)";
      ctx.fillRect(geo.wires[lo - 1], geo.top - 14 * dpr, geo.wires[Math.min(hi, geo.maxFret)] - geo.wires[lo - 1], geo.bottom - geo.top + 28 * dpr);
    }
    [3, 5, 7, 9, 12, 15].filter((f) => f <= geo.maxFret).forEach((f) => {
      ctx.fillStyle = "rgba(240,230,210,0.16)";
      const y = (geo.top + geo.bottom) / 2;
      ctx.beginPath(); ctx.arc(geo.fretX(f), y, 6 * dpr, 0, Math.PI * 2); ctx.fill();
    });
    geo.wires.forEach((x, i) => {
      ctx.strokeStyle = i === 0 ? "#e8e2d4" : "#a9a39a";
      ctx.lineWidth = (i === 0 ? 5 : 2) * dpr;
      ctx.beginPath(); ctx.moveTo(x, geo.top - 14 * dpr); ctx.lineTo(x, geo.bottom + 14 * dpr); ctx.stroke();
    });
    ctx.font = `600 ${11 * dpr}px sans-serif`;
    ctx.textAlign = "center";
    for (let f = 1; f <= geo.maxFret; f++) {
      const inBand = f >= lo && f <= hi;
      ctx.fillStyle = inBand ? "#5ec8b8" : "rgba(255,255,255,0.45)";
      ctx.fillText(String(f), geo.fretX(f), geo.bottom + 30 * dpr);
    }
    for (let st = 0; st < geo.strings; st++) {
      const y = geo.rowY(st);
      ctx.strokeStyle = STRING_COLORS[st];
      ctx.globalAlpha = 0.85;
      ctx.lineWidth = (3.4 - st * (2.4 / Math.max(1, geo.strings - 1))) * dpr;
      ctx.beginPath(); ctx.moveTo(geo.left, y); ctx.lineTo(geo.right, y); ctx.stroke();
      ctx.globalAlpha = 1;
      ctx.fillStyle = STRING_COLORS[st];
      ctx.font = `700 ${12 * dpr}px sans-serif`;
      ctx.fillText(pitchClassName(tuning[st]), geo.left - 14 * dpr, y + 4 * dpr);
    }
  }

  // Short marks for techniques an arrangement chart spells out (bit flags from ArrangementImport.h).
  const TECHNIQUES = [[1, "H"], [2, "P"], [4, "/"], [8, "b"], [16, "PM"], [32, "\u25C7"], [64, "\u00D7"],
    [128, "tr"], [256, "~"], [512, ">"], [1024, "T"], [2048, "PH"]];
  function techniqueLabel(flags) {
    if (!flags) return "";
    return TECHNIQUES.filter(([bit]) => flags & bit).map(([, mark]) => mark).join(" ");
  }

  /** One note gem; returns where it lands (for hit sparks). */
  function drawNeckNote(ctx, geo, p, dt, dur, judged, note, chordLabelled) {
    if (!p) return null;
    const dpr = window.devicePixelRatio || 1;
    const z = Math.max(0, dt) / LOOKAHEAD_SEC;
    const bx = geo.fretX(p.fret), by = geo.rowY(p.string);
    const head = project(geo, bx, by, z);
    const color = STRING_COLORS[p.string];

    // Sustain tail along the string.
    if (dur > 0.25) {
      const tail = project(geo, bx, by, Math.min(1, (Math.max(0, dt) + dur) / LOOKAHEAD_SEC));
      ctx.strokeStyle = color;
      ctx.globalAlpha = judged ? 0.15 : 0.45;
      ctx.lineWidth = 8 * dpr * head.k;
      ctx.beginPath(); ctx.moveTo(head.x, head.y); ctx.lineTo(tail.x, tail.y); ctx.stroke();
      ctx.globalAlpha = 1;
    }
    // Drop line to the neck, so the eye can follow where it lands.
    if (!judged && z > 0.02) {
      const landing = project(geo, bx, by, 0);
      ctx.strokeStyle = color;
      ctx.globalAlpha = 0.18;
      ctx.lineWidth = 1 * dpr;
      ctx.beginPath(); ctx.moveTo(head.x, head.y); ctx.lineTo(landing.x, landing.y); ctx.stroke();
      ctx.globalAlpha = 1;
    }

    // Open strings: a bar over the first frets (no finger needed), not a single fret gem.
    const open = p.fret === 0;
    const openSpan = geo.wires[Math.min(4, geo.maxFret)] - geo.nut;
    const gw = open ? openSpan * head.k : 40 * dpr * head.k;
    const gh = (open ? 20 : 26) * dpr * head.k;
    const gx = open ? project(geo, geo.nut + openSpan / 2, by, z).x : head.x;
    ctx.globalAlpha = judged ? 0.25 : 1;
    ctx.fillStyle = color;
    roundRect(ctx, gx - gw / 2, head.y - gh / 2, gw, gh, 7 * dpr * head.k);
    ctx.fill();
    ctx.strokeStyle = "rgba(255,255,255,0.75)";
    ctx.lineWidth = 1.5 * dpr;
    ctx.stroke();
    if (!judged) {
      ctx.fillStyle = STRING_INK[p.string];
      ctx.font = `800 ${Math.max(9, 17 * head.k) * dpr}px sans-serif`;
      ctx.textAlign = "center";
      ctx.fillText(open ? "0" : String(p.fret), gx, head.y + 6 * dpr * head.k);

      // Technique marks just above the gem (hammer-on, slide, bend, palm mute...).
      const tech = note ? techniqueLabel(note[5]) : "";
      if (tech && head.k > 0.35) {
        ctx.fillStyle = "rgba(255,255,255,0.9)";
        ctx.font = `700 ${Math.max(8, 12 * head.k) * dpr}px sans-serif`;
        ctx.fillText(tech, gx, head.y - gh / 2 - 4 * dpr * head.k);
      }
      // Chord name once per chord, above its notes.
      const chordIdx = note && note.length >= 7 ? note[6] : -1;
      const chords = RH.chart && RH.chart.chords;
      if (chordIdx >= 0 && chords && chords[chordIdx] && chords[chordIdx][1] && chordLabelled && !chordLabelled.has(chordIdx)) {
        chordLabelled.add(chordIdx);
        const top = project(geo, bx, geo.rowY(geo.strings - 1), z);
        ctx.fillStyle = "#fff";
        ctx.font = `800 ${Math.max(10, 18 * head.k) * dpr}px sans-serif`;
        ctx.fillText(chords[chordIdx][1], gx, top.y - 22 * dpr * head.k);
      }
    }
    ctx.globalAlpha = 1;
    return { x: open ? geo.nut + openSpan / 2 : bx, y: by };
  }

  /** The next note's landing spot on the neck, with its name - where the finger goes. */
  function drawNeckLanding(ctx, geo, nextUp, tuning) {
    if (!nextUp) return;
    const p = notePosition(nextUp.note, tuning);
    if (!p) return;
    const dpr = window.devicePixelRatio || 1;
    const x = geo.fretX(p.fret), y = geo.rowY(p.string);
    const urgency = 1 - Math.min(1, Math.max(0, nextUp.dt) / 1.5);
    ctx.strokeStyle = STRING_COLORS[p.string];
    ctx.lineWidth = (2 + urgency * 2) * dpr;
    ctx.globalAlpha = 0.5 + urgency * 0.5;
    ctx.beginPath(); ctx.arc(x, y, (16 + (1 - urgency) * 6) * dpr, 0, Math.PI * 2); ctx.stroke();
    ctx.globalAlpha = 1;
    const label = pitchClassName(nextUp.midi);
    ctx.font = `800 ${15 * dpr}px sans-serif`;
    ctx.textAlign = "center";
    const ly = geo.top - 22 * dpr;
    ctx.fillStyle = "rgba(10,12,16,0.85)";
    roundRect(ctx, x - 20 * dpr, ly - 15 * dpr, 40 * dpr, 21 * dpr, 6 * dpr);
    ctx.fill();
    ctx.fillStyle = STRING_COLORS[p.string];
    ctx.fillText(label, x, ly + 1 * dpr);
  }

  /** What's being played right now, on the neck (nearest place to the next note). */
  function drawNeckLive(ctx, geo, tuning) {
    const dpr = window.devicePixelRatio || 1;
    const places = livePositions(tuning, geo.maxFret);
    if (!places.length) return;
    const anchor = PLAYFB.pos;
    const show = anchor ? [bestPosition(places, anchor)] : places;
    // White ring: never confused with a string colour.
    ctx.strokeStyle = "#ffffff";
    ctx.fillStyle = "rgba(255,255,255,0.25)";
    ctx.lineWidth = 2.5 * dpr;
    show.forEach((p) => {
      if (!p) return;
      ctx.beginPath(); ctx.arc(geo.fretX(p.fret), geo.rowY(p.string), 8 * dpr, 0, Math.PI * 2); ctx.fill(); ctx.stroke();
    });
  }

  /** Current song section (from arrangement charts), top-left of the stage. */
  function drawSection(ctx, pos) {
    const sections = RH.chart && RH.chart.sections;
    if (!sections || !sections.length) return;
    let current = null;
    for (const s of sections) { if (s[0] <= pos + 0.05) current = s; else break; }
    if (!current) return;
    const dpr = window.devicePixelRatio || 1;
    ctx.textAlign = "left";
    ctx.fillStyle = "rgba(255,255,255,0.6)";
    ctx.font = `700 ${13 * dpr}px sans-serif`;
    ctx.fillText(current[1].toUpperCase(), 14 * dpr, 24 * dpr);
  }

  function roundRect(ctx, x, y, w, h, r) {
    r = Math.min(r, w / 2, h / 2);
    ctx.beginPath();
    ctx.moveTo(x + r, y);
    ctx.arcTo(x + w, y, x + w, y + h, r);
    ctx.arcTo(x + w, y + h, x, y + h, r);
    ctx.arcTo(x, y + h, x, y, r);
    ctx.arcTo(x, y, x + w, y, r);
    ctx.closePath();
  }

  /* ---------------- stage background (ambient, behind the notes) ----------------
     Guitar-Hero-style forward motion + "the room reacts to you" cues: scrolling
     lane lines synced to song position, a glow that tracks the rock meter /
     combo tier, a Star Power color wash, and a soft pulse driven by the live
     input level - so playing an actual guitar through the Tone cable visibly
     energizes the stage, not just the HUD numbers. */

  function drawStageBackground(ctx, w, h, hitY, pos) {
    const rockT = (RH.session ? RH.session.rock : 50) / 100;
    const mult = RH.session ? RH.session.multiplier : 1;
    const starActive = RH.session && RH.session.starActive;

    const tierColor = mult >= 4 ? "94,200,184" : mult >= 3 ? "240,130,90" : mult >= 2 ? "224,164,88" : "60,70,90";
    const baseGlow = starActive ? "155,123,240" : tierColor;

    // Vertical wash, brighter near the hit line, intensity tracks the rock meter.
    const grad = ctx.createLinearGradient(0, 0, 0, h);
    grad.addColorStop(0, "rgba(10,12,16,1)");
    grad.addColorStop(0.7, "rgba(10,12,16,1)");
    grad.addColorStop(1, `rgba(${baseGlow},${0.05 + rockT * 0.10 + (starActive ? 0.08 : 0)})`);
    ctx.fillStyle = grad;
    ctx.fillRect(0, 0, w, h);

    // Scrolling "speed" lines converging toward the hit line - synced to song
    // position so they visibly flow, not just animate on a free-running clock.
    const laneCount = 7;
    const cycle = 90; // px of vertical travel per repeat
    const phase = ((pos * 140) % cycle + cycle) % cycle;
    ctx.strokeStyle = `rgba(${baseGlow},0.10)`;
    ctx.lineWidth = 1;
    for (let row = 0; row < 6; row++) {
      const y = (row * cycle + phase) % h;
      const depth = y / h; // 0 near top (far away) -> 1 near bottom (close)
      ctx.globalAlpha = 0.15 + depth * 0.35;
      ctx.beginPath();
      for (let lane = 1; lane < laneCount; lane++) {
        const xTop = (lane / laneCount) * w;
        const xNear = w / 2 + (xTop - w / 2) * 1.4;
        const x = xTop + (xNear - xTop) * depth;
        ctx.moveTo(x, y);
        ctx.lineTo(x, y + 2);
      }
      ctx.stroke();
    }
    ctx.globalAlpha = 1;

    // Live-input pulse: the Tone cable's own energy breathes a soft ring behind
    // the hit line, so an unplugged/silent guitar visibly looks "quiet" and a
    // strummed chord visibly "lights up" the stage, independent of scoring.
    const rms = (RH.live && RH.live.rms) || 0;
    const pulse = Math.min(1, rms * 18);
    if (pulse > 0.02) {
      const r = Math.min(w, h) * (0.25 + pulse * 0.18);
      const ring = ctx.createRadialGradient(w / 2, hitY, 0, w / 2, hitY, r);
      ring.addColorStop(0, `rgba(${baseGlow},${0.16 * pulse})`);
      ring.addColorStop(1, "rgba(0,0,0,0)");
      ctx.fillStyle = ring;
      ctx.fillRect(0, 0, w, h);
    }
  }

  /* ---------------- hit particles (small, decaying - not a distraction) ---------------- */

  function spawnHitParticles(x, y, perfect) {
    const n = perfect ? 10 : 6;
    const color = perfect ? "94,200,184" : "200,200,210";
    for (let i = 0; i < n; i++) {
      const a = Math.random() * Math.PI * 2;
      const speed = 0.6 + Math.random() * 1.6;
      RH.fx.particles.push({
        x, y,
        vx: Math.cos(a) * speed,
        vy: Math.sin(a) * speed - 0.6,
        life: 1,
        color,
      });
    }
    if (RH.fx.particles.length > 220) RH.fx.particles.splice(0, RH.fx.particles.length - 220);
  }

  function updateParticles(ctx) {
    const particles = RH.fx.particles;
    for (let i = particles.length - 1; i >= 0; i--) {
      const p = particles[i];
      p.x += p.vx; p.y += p.vy; p.vy += 0.05; p.life -= 0.035;
      if (p.life <= 0) { particles.splice(i, 1); continue; }
      ctx.globalAlpha = Math.max(0, p.life);
      ctx.fillStyle = `rgb(${p.color})`;
      ctx.beginPath();
      ctx.arc(p.x, p.y, 2.2 * p.life + 0.6, 0, Math.PI * 2);
      ctx.fill();
    }
    ctx.globalAlpha = 1;
  }

  function drawMissFlash(ctx, w, h) {
    if (RH.fx.missFlash <= 0) return;
    ctx.fillStyle = `rgba(226,86,79,${RH.fx.missFlash * 0.12})`;
    ctx.fillRect(0, 0, w, h);
    RH.fx.missFlash = Math.max(0, RH.fx.missFlash - 0.08);
  }

  function drawPitchAxis(ctx, w, hitY, lo, hi, span) {
    ctx.fillStyle = "rgba(255,255,255,0.3)";
    ctx.font = "10px sans-serif";
    ctx.textAlign = "center";
    const steps = Math.min(span, 10);
    for (let s = 0; s <= steps; s++) {
      const midi = Math.round(lo + (span * s) / steps);
      const x = ((midi - lo) / span) * (w * 0.9) + w * 0.05;
      ctx.fillText(midiToName(midi), x, hitY + 16);
    }
  }

  function drawNextNoteReadout(ctx, w, nextUp) {
    ctx.textAlign = "center";
    if (!nextUp) {
      ctx.fillStyle = "rgba(255,255,255,0.4)";
      ctx.font = "600 16px sans-serif";
      ctx.fillText("...", w / 2, 36);
      return;
    }
    const urgent = nextUp.dt <= HIT_GOOD;
    ctx.fillStyle = urgent ? "#5ec8b8" : "rgba(255,255,255,0.75)";
    ctx.font = urgent ? "800 30px sans-serif" : "700 20px sans-serif";
    ctx.fillText((urgent ? "Play: " : "Next: ") + midiToName(nextUp.midi), w / 2, 40);
  }

  function drawLiveMarker(ctx, w, hitY) {
    if (!RH.live.hz || RH.live.clarity < 0.5) return;
    const [lo, hi] = chartNoteRange();
    const span = Math.max(1, hi - lo);
    const m = hzToMidi(RH.live.hz);
    const x = clamp(((m - lo) / span) * (ctx.canvas.width * 0.9) + ctx.canvas.width * 0.05, 0, ctx.canvas.width);
    ctx.fillStyle = "#e0a93a";
    ctx.beginPath(); ctx.arc(x, hitY, 6, 0, Math.PI * 2); ctx.fill();
  }

  function noteMatches(midi) {
    const live = RH.live;
    if (!live) return false;
    if (live.held && live.held.includes(midi)) return true;
    if (live.hz && live.clarity > 0.55) {
      const m = hzToMidi(live.hz);
      return Math.abs(m - midi) < 0.6;
    }
    return false;
  }

  /* Feeds the timing helper and shows a quiet "use this latency" button once
     the pattern is steady. Nothing changes until that button is clicked. */
  function noteTiming(dt) {
    if (!RH.timing || !window.RHTiming) return;
    if (RH.settings.waitMode || RH.settings.rate !== 1) return; // paused or slowed playback is not real timing
    if (window.RHTiming.addHit(RH.timing, dt, HIT_GOOD)) refreshLatencySuggestion();
  }

  function refreshLatencySuggestion() {
    const btn = document.getElementById("rhLatencySuggest");
    if (!btn || !RH.timing || !window.RHTiming) return;
    const s = window.RHTiming.suggest(RH.timing, RH.settings.latencyMs);
    if (!s) { btn.hidden = true; return; }
    btn.dataset.latency = String(s.newLatencyMs);
    btn.textContent = "About " + s.offsetMs + "ms " + s.direction + ". Use " + s.newLatencyMs + "ms";
    btn.hidden = false;
  }

  function setLatency(ms) {
    RH.settings.latencyMs = ms;
    const slider = document.getElementById("rhLatency");
    const label = document.getElementById("rhLatencyLabel");
    if (slider) slider.value = String(ms);
    if (label) label.textContent = ms + "ms";
    saveLatency(ms);
    if (RH.timing && window.RHTiming) window.RHTiming.reset(RH.timing); // old hits were measured at the old setting
    refreshLatencySuggestion();
  }

  function maybeWaitForNote(midi) {
    if (RH.waitingForNote != null) return;
    RH.waitingForNote = midi;
    callNative("rhTransport", false, RH.live.pos || 0, 1.0);
  }

  function resumeIfWaiting() {
    if (RH.waitingForNote == null) return;
    if (noteMatches(RH.waitingForNote)) {
      RH.waitingForNote = null;
      callNative("rhTransport", true, RH.live.pos || 0, 1.0);
    }
  }

  function judgeHit(i, err) {
    RH.session.judged.add(i);
    const perfect = err <= HIT_PERFECT;
    RH.session.hits++;
    if (perfect) RH.session.perfects++;
    RH.session.combo++;
    RH.session.maxCombo = Math.max(RH.session.maxCombo, RH.session.combo);
    RH.session.multiplier = RH.session.combo >= 30 ? 4 : RH.session.combo >= 20 ? 3 : RH.session.combo >= 10 ? 2 : 1;
    const starMul = RH.session.starActive ? 2 : 1;
    RH.session.score += (perfect ? 100 : 60) * RH.session.multiplier * starMul;
    RH.session.rock = clamp(RH.session.rock + (perfect ? 3 : 2), 0, 100);
    RH.session.starPower = clamp(RH.session.starPower + (perfect ? 2.2 : 1.4), 0, 100);

    // Combo milestones get a bigger, bolder callout than a routine hit - the
    // "streak" dopamine beat most rhythm/mobile games lean on, without turning
    // every single note into a fireworks show.
    const nextMilestone = COMBO_MILESTONES.find((m) => m > RH.fx.comboMilestone && RH.session.combo >= m);
    if (nextMilestone) {
      RH.fx.comboMilestone = nextMilestone;
      burst(nextMilestone + " COMBO!", true);
    } else {
      burst(perfect ? "PERFECT" : "HIT", false);
    }
    resumeIfWaiting();
    return perfect;
  }

  function judgeMiss(i) {
    RH.session.judged.add(i);
    RH.session.misses++;
    RH.session.combo = 0;
    RH.session.multiplier = 1;
    RH.session.rock = clamp(RH.session.rock - 6, 0, 100);
    RH.fx.comboMilestone = 0;
    RH.fx.missFlash = 1;
  }

  function burst(text, big) {
    const el = document.getElementById("rhBurst");
    el.textContent = text;
    el.classList.remove("show", "big");
    void el.offsetWidth;
    el.classList.add("show");
    if (big) el.classList.add("big");
  }

  function updateHud() {
    document.getElementById("rhScore").textContent = RH.session.score;
    const comboEl = document.getElementById("rhCombo");
    comboEl.textContent = RH.session.combo + "x" + RH.session.multiplier;
    comboEl.className = "value mult-" + RH.session.multiplier;
    document.getElementById("rhRockFill").style.width = RH.session.rock + "%";
    document.getElementById("rhSpFill").style.width = RH.session.starPower + "%";
    document.getElementById("rhSpWrap").classList.toggle("rh-sp-ready", RH.session.starPower >= 100 && !RH.session.starActive);
    if (RH.session.starActive && performance.now() > RH.session.starUntil) {
      RH.session.starActive = false;
      RH.session.starPower = 0;
      document.getElementById("rhSpWrap").classList.remove("rh-sp-ready");
    }
  }

  function finishedLoopPass() {
    if (!RH.settings.dynamicDifficulty || !RH.chart) return;
    const total = RH.chart.notes.length || 1;
    const accuracy = RH.session.hits / total;
    RH.session.passCount++;
    if (accuracy > 0.85) RH.session.density = clamp(RH.session.density + 0.15, 0.25, 1);
    else if (accuracy < 0.5) RH.session.density = clamp(RH.session.density - 0.15, 0.25, 1);
    RH.session.judged.clear();
    RH.session.hits = 0;
    RH.session.misses = 0;
  }

  /* ---------------- transport / play controls ---------------- */

  function initPlayControls() {
    const playBtn = document.getElementById("rhPlayBtn");
    playBtn.addEventListener("click", () => {
      if (RH.wantPlay) { setPlaying(false); callNative("rhTransport", false, RH.live ? RH.live.pos : 0, 1.0); }
      else setPlaying(true);
    });

    document.getElementById("rhSetA").addEventListener("click", () => {
      RH.loop.a = RH.live ? RH.live.pos : 0;
      showToast("Loop start set at " + fmtTime(RH.loop.a), "success");
    });
    document.getElementById("rhSetB").addEventListener("click", () => {
      RH.loop.b = RH.live ? RH.live.pos : 0;
      showToast("Loop end set at " + fmtTime(RH.loop.b), "success");
      finishedLoopPass();
    });
    const loopBtn = document.getElementById("rhLoopToggle");
    loopBtn.addEventListener("click", () => {
      RH.loop.active = !RH.loop.active;
      loopBtn.textContent = "Loop: " + (RH.loop.active ? "on" : "off");
    });

    const rate = document.getElementById("rhRate");
    const rateLabel = document.getElementById("rhRateLabel");
    rate.addEventListener("input", () => {
      RH.settings.rate = parseFloat(rate.value);
      rateLabel.textContent = RH.settings.rate.toFixed(2) + "x";
      callNative("rhSetRate", RH.settings.rate);
    });

    const latency = document.getElementById("rhLatency");
    latency.addEventListener("input", () => setLatency(parseFloat(latency.value)));
    setLatency(loadSavedLatency());
    document.getElementById("rhLatencySuggest").addEventListener("click", (e) => {
      const v = parseFloat(e.currentTarget.dataset.latency);
      if (isFinite(v)) setLatency(v);
    });

    document.getElementById("rhWaitMode").addEventListener("change", (e) => {
      RH.settings.waitMode = e.target.checked;
      RH.waitingForNote = null;
    });
    document.getElementById("rhMemoryMode").addEventListener("change", (e) => {
      RH.settings.memoryMode = e.target.checked;
    });
    const viewSel = document.getElementById("rhView");
    RH.settings.view = ["lanes", "neck"].includes(loadFretPrefs().view) ? loadFretPrefs().view : "3d"; // falls back to the neck without WebGL
    viewSel.value = RH.settings.view;
    document.querySelectorAll("#rhCams button").forEach((b) => b.addEventListener("click", () => {
      RH3D.setView(b.dataset.cam);
      document.querySelectorAll("#rhCams button").forEach((o) => o.classList.toggle("on", o === b));
    }));
    applyView();
    viewSel.addEventListener("change", () => {
      RH.settings.view = viewSel.value;
      const all = loadFretPrefs(); all.view = RH.settings.view; saveFretPrefs(all);
      PLAYFB.midi = undefined; // redraw the readout for the new view
      applyView();
    });
    document.getElementById("rhMore").addEventListener("click", (e) => {
      const box = document.getElementById("rhOptions"); box.hidden = !box.hidden;
      e.currentTarget.setAttribute("aria-expanded", String(!box.hidden)); e.currentTarget.textContent = box.hidden ? "Options" : "Hide options";
      requestAnimationFrame(resizeCanvases);
    });
    [["rhHands", "hands"], ["rhStageOn", "stage"]].forEach(([id, key]) => {
      const box = document.getElementById(id);
      RH.settings[key] = loadFretPrefs()[key] !== false;
      box.checked = RH.settings[key];
      box.addEventListener("change", () => {
        RH.settings[key] = box.checked;
        const all = loadFretPrefs(); all[key] = box.checked; saveFretPrefs(all);
      });
    });
    document.getElementById("rhDynDiff").addEventListener("change", (e) => {
      RH.settings.dynamicDifficulty = e.target.checked;
    });

    document.getElementById("rhMonitorExt").addEventListener("change", (e) => {
      callNative("rhMonitorExternally", e.target.checked);
    });

    document.getElementById("rhSaveBtn").addEventListener("click", () => quickSaveThat());
  }

  function quickSaveThat() {
    const btn = document.getElementById("rhSaveBtn");
    btn.classList.add("busy");
    callNative("rhSaveThat", 12, 120).then((res) => {
      btn.classList.remove("busy");
      if (res && res.ok) { showToast("Saved idea to Inbox", "success"); window.dispatchEvent(new CustomEvent("rh:capture")); }
      else showToast("Could not save - try again", "error");
    });
  }

  /* ---------------- lesson tools ----------------
     Study a part: hear it from the recording or a guide guitar, step through
     it note by note, tap the 3D neck to hear any fret, fix a note that was
     heard wrong, and keep a video of it in time. Rules are in rh-lesson.js. */

  function initLesson() {
    const el = (id) => document.getElementById(id);
    Object.assign(RH.mix, loadFretPrefs().mix || {});
    [["rhMixSong", "song"], ["rhMixGuide", "guide"], ["rhToneDrive", "drive"], ["rhToneTone", "tone"], ["rhToneSpace", "space"]].forEach(([id, key]) => {
      const v = Number(RH.mix[key]); RH.mix[key] = isFinite(v) ? clamp(v, 0, 1) : 0.5;
      el(id).value = RH.mix[key];
      el(id).addEventListener("input", (e) => { RH.mix[key] = parseFloat(e.target.value); applyMix(); });
      el(id).addEventListener("change", saveMix);
    });
    document.querySelectorAll("#rhHear button").forEach((b) => b.addEventListener("click", () => { RH.mix.hear = b.dataset.hear; saveMix(); renderSound(); applyMix(); }));
    el("rhStart").addEventListener("click", () => seek(0));
    el("rhPrev").addEventListener("click", () => step(-1));
    el("rhNext").addEventListener("click", () => step(1));
    initOverview();
    el("rhEdit").addEventListener("click", () => {
      if (!RH.chart) { showToast("Load a chart first", "error"); return; }
      setEditing(!RH.editing);
    });
    el("rhEditDelete").addEventListener("click", () => { const n = noteHere(); if (n) editNote(n, { t: n0(n), gone: true }); else showToast("Step to a note first", "error"); });
    el("rhEditUndo").addEventListener("click", () => { if (!RH.undo.length) { showToast("Nothing to undo"); return; } RH.lesson.edits = RH.undo.pop(); editsChanged(); });
    el("rhEditReset").addEventListener("click", () => { if (!Object.keys(RH.lesson.edits).length) return; RH.undo.push(RH.lesson.edits); RH.lesson.edits = {}; editsChanged(); showToast("Back to the original chart. Undo brings your fixes back.", "success"); });
    el("rhVideoAdd").addEventListener("click", () => {
      if (!RH.chart) { showToast("Load a chart first", "error"); return; }
      callNative("rhVideoPick", RH.chart.id).then((info) => { if (info) openVideo(true); });
    });
    el("rhVideoOff").addEventListener("click", () => { callNative("rhVideoClear", RH.chart.id); closeVideo(); });
    el("rhVideoSize").addEventListener("click", (e) => { const big = el("rhVideo").classList.toggle("big"); e.target.textContent = big ? "Smaller" : "Larger"; });
    document.querySelectorAll("#rhVideo [data-nudge]").forEach((b) => b.addEventListener("click", (e) => {
      // Shift moves a whole second, for lining a clip up the first time. "Later" means the picture waits.
      RH.lesson.videoOffset = Math.round((RH.lesson.videoOffset - parseFloat(b.dataset.nudge) * (e.shiftKey ? 10 : 1)) * 100) / 100;
      showOffset(); saveLesson();
    }));
    renderSound(); applyMix();
  }

  const n0 = (n) => RH.chart.original[n.index][0];
  function saveMix() { const all = loadFretPrefs(); all.mix = RH.mix; saveFretPrefs(all); }
  function saveLesson() { if (RH.chart && RH.chart.id) callNative("rhLessonSave", RH.chart.id, JSON.stringify(RH.lesson)); }

  /** The chosen mode, or the nearest this chart can do. The choice itself is kept for the next song. */
  function hearNow() {
    const can = RHLesson.choices(RH.audio);
    return can[RH.mix.hear] ? RH.mix.hear : RH.mix.hear === "me" ? "original" : "guide";
  }
  function applyMix() {
    const g = RHLesson.levels(hearNow(), RH.mix, RH.audio);
    callNative("rhMix", g.song, g.part, g.guide);
    callNative("rhGuideTone", RH.mix.drive, RH.mix.tone, RH.mix.space);
  }
  function renderSound() {
    const can = RHLesson.choices(RH.audio), now = hearNow();
    document.querySelectorAll("#rhHear button").forEach((b) => {
      const k = b.dataset.hear;
      b.disabled = !can[k];
      b.classList.toggle("on", k === now); b.setAttribute("aria-pressed", String(k === now));
      b.title = can[k] ? "" : k === "me" ? "This song is one mixed recording, so the guitar can't be taken out. Import separated stems for that." : "This chart has no recording with it";
    });
    document.getElementById("rhGuideTone").hidden = now !== "guide" && now !== "both";
  }

  /** Go somewhere without counting the notes jumped over. */
  function seek(t) {
    if (!RH.chart) return;
    t = clamp(t, 0, songLength());
    if (RH.marks.size) saveRun();
    RH.waitingForNote = null;
    RH.jump = { to: t, until: performance.now() + 1500 };
    startRun(Math.max(0, t - 0.01));
    callNative("rhTransport", RH.wantPlay, t, 1.0);
  }
  const songLength = () => RH.chart ? Math.max(RH.chart.length || 0, (RH.chart.lastNoteEnd || 0) + 2) : 0;

  /** Pause, move one note along, and sound it. */
  function step(dir) {
    if (!RH.plan || !RH.live) return;
    const t = RHLesson.stepTime(RH.plan, hereNow(), dir);
    if (t == null) return;
    if (RH.wantPlay) setPlaying(false);
    seek(t);
    const m = RH.plan[RHCoach.momentIndex(RH.plan, t + 0.001)];
    if (m) m.items.forEach((it) => callNative("rhPluck", it.string, it.note[2], (it.flags || 0) & ~7));
  }

  /* The whole song in one strip: waveform, sections, loop, playhead. */
  function initOverview() {
    const cv = document.getElementById("rhOverview");
    let from = null, moved = false;
    const at = (e) => { const r = cv.getBoundingClientRect(); return clamp((e.clientX - r.left) / r.width, 0, 1) * songLength(); };
    cv.addEventListener("pointerdown", (e) => { if (!RH.chart) return; from = at(e); moved = false; try { cv.setPointerCapture(e.pointerId); } catch (err) { /* synthetic */ } });
    cv.addEventListener("pointermove", (e) => {
      if (from == null) return;
      const t = at(e), px = Math.abs(t - from) / songLength() * cv.clientWidth;
      if (px > 6) moved = true;
      if (moved) setLoop(Math.min(from, t), Math.max(from, t));
    });
    const end = (e) => {
      if (from == null) return;
      const t = at(e); from = null;
      if (!moved) { if (RH.loop.active && (t < RH.loop.a || t > RH.loop.b)) setLoop(null, null); seek(t); }
      else if (RH.loop.b - RH.loop.a < 0.4) setLoop(null, null);
      else seek(RH.loop.a);
    };
    cv.addEventListener("pointerup", end);
    cv.addEventListener("pointercancel", () => { from = null; });
  }

  function drawOverview(pos) {
    const len = songLength();
    const clock = fmtTime(pos) + " / " + fmtTime(len), el = document.getElementById("rhClock");
    if (el.textContent !== clock) el.textContent = clock;
    const cv = document.getElementById("rhOverview"), ctx = cv.getContext("2d"), w = cv.width, h = cv.height, dpr = window.devicePixelRatio || 1;
    ctx.clearRect(0, 0, w, h);
    if (!RH.chart || !len) return;
    const X = (t) => t / len * w, wave = RH.chart.wave || [], played = X(pos);
    if (RH.loop.a != null && RH.loop.b != null) { ctx.fillStyle = RH.loop.active ? "rgba(255,210,63,0.22)" : "rgba(255,255,255,0.08)"; ctx.fillRect(X(RH.loop.a), 0, X(RH.loop.b) - X(RH.loop.a), h); }
    if (wave.length) {
      const bw = w / wave.length;
      for (let i = 0; i < wave.length; i++) { const v = Math.max(0.03, wave[i]) * h * 0.46; ctx.fillStyle = i * bw < played ? "#5ec8b8" : "rgba(255,255,255,0.32)"; ctx.fillRect(i * bw, h / 2 - v, Math.max(1, bw * 0.75), v * 2); }
    } else { // no recording: the notes themselves, high notes high
      const [lo, hi] = chartNoteRange();
      for (const n of RH.chart.notes) { ctx.fillStyle = n[0] < pos ? "#5ec8b8" : "rgba(255,255,255,0.45)"; ctx.fillRect(X(n[0]), h * (0.92 - 0.84 * (n[2] - lo) / Math.max(1, hi - lo)), Math.max(1.5 * dpr, X(n[1])), 2.5 * dpr); }
    }
    ctx.font = `600 ${11 * dpr}px sans-serif`; ctx.textAlign = "left";
    for (const s of RH.chart.sections || []) { ctx.fillStyle = "rgba(255,255,255,0.3)"; ctx.fillRect(X(s[0]), 0, dpr, h); ctx.fillStyle = "rgba(255,255,255,0.85)"; ctx.fillText(s[1], X(s[0]) + 4 * dpr, 11 * dpr); }
    ctx.fillStyle = "#ffd23f"; ctx.fillRect(played - dpr, 0, 2 * dpr, h);
  }

  /* Fixing notes */
  function setEditing(on) {
    RH.editing = on;
    const b = document.getElementById("rhEdit");
    b.classList.toggle("on", on); b.setAttribute("aria-pressed", String(on)); b.textContent = on ? "Done fixing" : "Fix notes";
    document.getElementById("rhEditBar").hidden = !on;
    if (!on) return;
    if (RH.wantPlay) { setPlaying(false); callNative("rhTransport", false, RH.live ? RH.live.pos : 0, 1.0); }
    if (RH.settings.view !== "3d") { const v = document.getElementById("rhView"); v.value = "3d"; v.dispatchEvent(new Event("change")); }
  }
  function momentHere() {
    if (!RH.plan || !RH.live) return null;
    const pos = hereNow(), i = RHCoach.momentIndex(RH.plan, pos + RH.settings.latencyMs / 1000 + 0.03), m = RH.plan[i];
    return m && pos - m.t < Math.max(0.3, m.dur) ? m : null;
  }
  function noteHere(string) { return RHLesson.noteToMove(momentHere(), string == null ? 0 : string); }

  /** A tap on the 3D neck: hear that fret, and while fixing, put the current note there. */
  function tapNeck(string, fret) {
    const tuning = currentTuning();
    if (string >= tuning.length) return;
    const midi = tuning[string] + fret;
    callNative("rhPluck", string, midi, 0);
    if (!RH.editing) { showToast(midiToName(midi) + " - " + describePosition({ string, fret }, tuning)); return; }
    if (RH.wantPlay) return;
    const n = noteHere(string);
    if (!n) { showToast("Step to the note you want to change first", "error"); return; }
    editNote(n, { t: n0(n), string, fret, midi });
  }
  function editNote(n, change) {
    RH.undo.push(Object.assign({}, RH.lesson.edits));
    if (RH.undo.length > 100) RH.undo.shift();
    RH.lesson.edits = Object.assign({}, RH.lesson.edits, { [n.index]: change });
    editsChanged();
  }
  function editsChanged() {
    RH.marks = new Map(); // the notes are new objects; this run isn't a score any more
    if (RH.session) RH.session.judged.clear();
    useNotes(); rebuildPlan(); saveLesson();
  }
  function drawEditHint(ctx, w, h, pos) {
    const dpr = window.devicePixelRatio || 1, n = noteHere(), count = Object.keys(RH.lesson.edits).length;
    const text = (n ? "Tap the neck where this note should be: now " + midiToName(n[2]) : "Use the Note buttons to reach the note to fix") + (count ? "   (" + count + (count === 1 ? " fix)" : " fixes)") : "");
    ctx.font = `600 ${13 * dpr}px sans-serif`; ctx.textAlign = "center";
    const tw = ctx.measureText(text).width + 22 * dpr, y = (RH.settings.view === "3d" ? h * (1 - tabPart(h)) : h) - 34 * dpr;
    ctx.fillStyle = "#ffd23f"; roundRect(ctx, w / 2 - tw / 2, y, tw, 26 * dpr, 8 * dpr); ctx.fill();
    ctx.fillStyle = "#1a1408"; ctx.fillText(text, w / 2, y + 17.5 * dpr);
  }

  /* Video. The plugin's page address can't seek inside a file, so it's fetched whole and played from memory. */
  function closeVideo() {
    const v = document.getElementById("rhVideoEl");
    v.pause(); v.removeAttribute("src"); v.load();
    if (RH.video) URL.revokeObjectURL(RH.video.url);
    RH.video = null;
    document.getElementById("rhVideo").hidden = true;
    document.getElementById("rhVideoAdd").hidden = false;
  }
  async function openVideo(picked) {
    closeVideo();
    const id = RH.chart.id, info = await callNative("rhVideoInfo", id);
    if (!info || !RH.chart || RH.chart.id !== id) return;
    if (!info.found) { showToast("The video for this song has moved: " + info.name, "error"); return; }
    if (info.tooBig) { showToast(info.name + " is over 400 MB. Export a smaller copy and add that.", "error"); return; }
    try {
      const res = await fetch("rhvideo/" + encodeURIComponent(id));
      if (!res.ok) throw new Error("status " + res.status);
      const url = URL.createObjectURL(await res.blob());
      if (!RH.chart || RH.chart.id !== id) { URL.revokeObjectURL(url); return; }
      const v = document.getElementById("rhVideoEl");
      RH.video = { url };
      v.onerror = () => { if (RH.video) { closeVideo(); showToast("Couldn't play " + info.name + ". Try an MP4.", "error"); } };
      v.src = url;
      document.getElementById("rhVideo").hidden = false; document.getElementById("rhVideoAdd").hidden = true;
      showOffset();
      if (picked) showToast("Line it up with - and +. Hold Shift for a whole second.", "success");
    } catch (e) { console.error("video:", e); showToast("Couldn't open " + info.name, "error"); }
  }
  function showOffset() {
    const o = RH.lesson.videoOffset;
    document.getElementById("rhVideoOffset").textContent = Math.abs(o) < 0.005 ? "in time" : Math.abs(o).toFixed(1) + "s " + (o < 0 ? "later" : "earlier");
  }
  function syncVideo(pos) {
    const v = document.getElementById("rhVideoEl");
    if (!RH.video || !(v.duration > 0) || v.seeking) return;
    const s = RHLesson.videoSync(pos, RH.lesson.videoOffset, RH.settings.rate, v.currentTime, v.duration, !!RH.live.playing);
    if (s.seek) v.currentTime = s.time;
    if (s.run) { v.playbackRate = clamp(s.rate, 0.25, 2); if (v.paused) v.play().catch(() => { /* the next frame tries again */ }); }
    else if (!v.paused) v.pause();
  }

  /* ---------------- songs / charts ---------------- */

  function refreshCharts() {
    const list = document.getElementById("rhChartList");
    renderCareer();
    callNative("rhListCharts").then((charts) => {
      RH.charts = charts || [];
      if (!RH.charts.length) {
        list.innerHTML = '<div class="rh-empty">No charts yet. Import a song or capture an idea to get started.</div>';
        return;
      }
      list.innerHTML = "";
      for (const c of RH.charts) {
        const card = document.createElement("div");
        card.className = "rh-chart-card";
        const saved = RH.stats.songs[c.id], best = saved && saved.best;
        card.innerHTML = `<span class="title">${escapeHtml(c.title || "Untitled")}</span>
          <span class="rh-card-stars">${best ? starText(best.stars) + " " + pct(best.accuracy) : saved && Object.keys(saved.sections || {}).length ? "Sections started" : "Not played yet"}</span>
          <span class="meta">${escapeHtml(c.instrument || "")} · ${c.bpm ? c.bpm + " bpm" : ""}${c.positions ? " · exact fingering" : ""}</span>`;
        card.addEventListener("click", () => loadChart(c.id));
        list.appendChild(card);
      }
    });
  }

  function loadChart(id) {
    document.getElementById("rhChartTitle").textContent = "Loading...";
    Promise.all([callNative("rhLoadChart", id, RH.settings.hearPart, RH.settings.rate), callNative("rhLessonLoad", id)]).then(([chart, lessonText]) => {
      if (!chart) { showToast("Could not load chart", "error"); return; }
      RH.chart = chart;
      chart.id = chart.id || id;
      chart.original = chart.notes || [];
      chart.lastNoteEnd = RHCoach.lastTime(chart.original);
      RH.session = newSession();
      RH.marks = new Map(); RH.runFrom = 0; RH.lastPos = 0; RH.assisted = false; RH.waitingForNote = null;
      setPlaying(false); setLoop(null, null);
      document.getElementById("rhResults").hidden = true;
      RH.lesson = RHLesson.read(lessonText); RH.undo = []; setEditing(false);
      RH.audio = { backing: !!chart.backingLoaded, part: !!chart.partLoaded };
      useNotes();
      rebuildPlan();
      renderSound(); applyMix();
      openVideo(false);
      const diff = RH.plan ? RHCoach.difficulty(RH.plan) : null;
      document.getElementById("rhChartTitle").textContent = chart.title + " (" + (chart.instrument || "") + ")"
        + (chart.reach ? " - tuned to " + chart.reach.name + (chart.leftOut ? " (" + chart.leftOut + " unplayably low notes left out)" : "") : "")
        + (diff ? " - " + diff.label + (diff.reasons.length ? ": " + diff.reasons.join(", ") : "") : "");
      document.querySelectorAll(".rh-chart-card").forEach((el) => el.classList.remove("selected"));
      showToast("Loaded " + chart.title, "success");
      selectSubnav("play");
    });
  }

  /** Your fixes on top of the chart, minus anything this tuning can't reach. */
  function useNotes() {
    const chart = RH.chart;
    chart.notes = chart.original;
    const tuned = currentTuning();
    const mine = RHLesson.applyEdits(chart.original, RH.lesson.edits, tuned);
    // Wrong-octave slips below the lowest string can't be played, so they aren't scored.
    chart.notes = chart.reach ? mine.filter((n) => n[2] >= tuned[0]) : mine;
    chart.leftOut = mine.length - chart.notes.length;
    chart.lastNoteEnd = RHCoach.lastTime(chart.notes);
  }

  function selectSubnav(name) {
    const btn = document.querySelector(`.rh-subnav button[data-pane="${name}"]`);
    if (btn) btn.click();
  }

  function initSongsControls() {
    document.getElementById("rhImportFile").addEventListener("click", () => {
      promptModal("Instrument for this import", "e.g. guitar", (instrument) => {
        callNative("rhImport", "file", instrument || "guitar").then((res) => {
          if (!res) return; // cancelled
          if (res.error) { showToast(res.error, "error"); return; }
          showToast("Ready to practice: " + (res.title || "your song"), "success");
          refreshCharts();
          if (res.id) loadChart(res.id);
        });
      });
    });
    document.getElementById("rhImportArrangement").addEventListener("click", () => {
      callNative("rhImport", "arrangement").then((res) => {
        if (!res) return; // cancelled
        if (res.error) { showToast(res.error, "error"); return; }
        const n = (res.charts || []).length;
        showToast("Imported " + n + (n === 1 ? " arrangement" : " arrangements")
          + (res.audio ? " with song audio" : " (no song audio found beside it - add a WAV/OGG/MP3 with the same name for play-along)"), "success");
        refreshCharts();
      });
    });
    document.getElementById("rhImportFolder").addEventListener("click", () => {
      promptModal("Instrument for this import", "e.g. guitar", (instrument) => {
        callNative("rhImport", "folder", instrument || "guitar").then((res) => {
          if (!res) return; // cancelled
          if (res.error) { showToast(res.error, "error"); return; }
          const n = (res.charts || []).length;
          showToast(n ? "Ready to practice: " + n + (n === 1 ? " part" : " parts") : "No parts with enough notes in that folder", n ? "success" : "error");
          refreshCharts();
        });
      });
    });
    document.getElementById("rhRevealInbox").addEventListener("click", () => callNative("rhRevealInbox"));
    document.getElementById("rhRefreshCharts").addEventListener("click", refreshCharts);
  }

  /* ---------------- Note Ninja arcade ----------------
     A note to find, shown by name AND by place: string, fret and a dot on a
     real fretboard - so a learner sees exactly where to put a finger. Any
     place that sounds the right pitch counts as a hit (a guitar through the
     input, or a MIDI guitar/keyboard). */

  const NINJA = { fretboard: null, prefs: null, lastTargetKey: "" };

  function ninjaTuning() { return (TUNINGS[NINJA.prefs.tuning] || TUNINGS.standard).notes; }

  function initArcade() {
    NINJA.prefs = Object.assign({ tuning: "standard", frets: 3, strings: "all", natural: true, others: false }, loadFretPrefs().ninja || {});
    NINJA.fretboard = createFretboard(document.getElementById("rhNinjaFretboard"));

    const tuningSel = document.getElementById("rhNinjaTuning");
    Object.entries(TUNINGS).forEach(([id, t]) => {
      const o = document.createElement("option");
      o.value = id; o.textContent = t.name;
      tuningSel.appendChild(o);
    });
    tuningSel.value = NINJA.prefs.tuning;
    document.getElementById("rhNinjaFrets").value = String(NINJA.prefs.frets);
    document.getElementById("rhNinjaStrings").value = NINJA.prefs.strings;
    document.getElementById("rhNinjaNatural").checked = !!NINJA.prefs.natural;
    document.getElementById("rhNinjaOthers").checked = !!NINJA.prefs.others;

    const onChange = () => {
      NINJA.prefs = {
        tuning: tuningSel.value,
        frets: parseInt(document.getElementById("rhNinjaFrets").value, 10) || 3,
        strings: document.getElementById("rhNinjaStrings").value,
        natural: document.getElementById("rhNinjaNatural").checked,
        others: document.getElementById("rhNinjaOthers").checked,
      };
      const all = loadFretPrefs(); all.ninja = NINJA.prefs; saveFretPrefs(all);
      if (RH.ninja) nextNinjaTarget(); else drawNinjaBoard();
    };
    ["rhNinjaTuning", "rhNinjaFrets", "rhNinjaStrings", "rhNinjaNatural", "rhNinjaOthers"].forEach((id) =>
      document.getElementById(id).addEventListener("change", onChange));

    document.getElementById("rhNinjaStart").addEventListener("click", () => {
      if (RH.ninja) stopNinja(); else startNinja();
    });
    drawNinjaBoard();
  }

  function startNinja() {
    RH.ninja = { streak: 0, best: 0, hits: 0, target: null, pos: null, lastHitAt: 0, hitUntil: 0 };
    document.getElementById("rhNinjaStartLabel").textContent = "Stop";
    nextNinjaTarget();
  }

  function stopNinja() {
    RH.ninja = null;
    document.getElementById("rhNinjaStartLabel").textContent = "Start";
    document.getElementById("rhNinjaTarget").textContent = "--";
    document.getElementById("rhNinjaWhere").textContent = "Press Start - a note appears with where to play it.";
    drawNinjaBoard();
  }

  /** Every (string, fret) the current settings allow. */
  function ninjaCandidates() {
    const tuning = ninjaTuning();
    const { frets, strings, natural } = NINJA.prefs;
    const allowString = (s) => strings === "low" ? s <= 2 : strings === "high" ? s >= 3 : true;
    const out = [];
    for (let s = 0; s < tuning.length; s++) {
      if (!allowString(s)) continue;
      for (let f = 0; f <= frets; f++) {
        if (natural && pitchClassName(tuning[s] + f).includes("#")) continue;
        out.push({ string: s, fret: f });
      }
    }
    return out;
  }

  function nextNinjaTarget() {
    if (!RH.ninja) return;
    const options = ninjaCandidates();
    if (!options.length) return;
    let pick, tries = 0;
    do { pick = options[Math.floor(Math.random() * options.length)]; tries++; }
    while (options.length > 1 && pick.string + ":" + pick.fret === NINJA.lastTargetKey && tries < 10);
    NINJA.lastTargetKey = pick.string + ":" + pick.fret;

    const tuning = ninjaTuning();
    RH.ninja.pos = pick;
    RH.ninja.target = tuning[pick.string] + pick.fret;
    document.getElementById("rhNinjaTarget").textContent = midiToName(RH.ninja.target);
    document.getElementById("rhNinjaWhere").textContent = describePosition(pick, tuning);
    drawNinjaBoard();
  }

  function drawNinjaBoard() {
    if (!NINJA.fretboard) return;
    const tuning = ninjaTuning();
    NINJA.fretboard.tuning = tuning;
    NINJA.fretboard.maxFret = Math.max(5, NINJA.prefs.frets);
    const n = RH.ninja;
    const target = n && n.pos;
    const others = target && NINJA.prefs.others
      ? fretPositions(n.target, tuning, NINJA.fretboard.maxFret).filter((p) => p.string !== target.string || p.fret !== target.fret)
      : [];
    NINJA.fretboard.render({
      target, others,
      live: livePositions(tuning, NINJA.fretboard.maxFret),
      hit: n && performance.now() < n.hitUntil,
    });
  }

  function judgeNinja(live) {
    const heard = live && live.hz && live.clarity > 0.55 ? midiToName(Math.round(hzToMidi(live.hz)))
      : (live && live.held && live.held.length ? live.held.map(midiToName).join(" ") : "--");
    document.getElementById("rhNinjaHeard").textContent = heard;
    drawNinjaBoard();
    if (!RH.ninja || RH.ninja.target == null) return;
    const now = performance.now();
    if (now - RH.ninja.lastHitAt < 400) return;
    if (noteMatches(RH.ninja.target)) {
      RH.ninja.lastHitAt = now;
      RH.ninja.hitUntil = now + 350;
      RH.ninja.streak++;
      RH.ninja.hits++;
      RH.ninja.best = Math.max(RH.ninja.best, RH.ninja.streak);
      document.getElementById("rhNinjaStreak").textContent = RH.ninja.streak;
      document.getElementById("rhNinjaBest").textContent = RH.ninja.best;
      document.getElementById("rhNinjaHits").textContent = RH.ninja.hits;
      drawNinjaBoard();
      setTimeout(nextNinjaTarget, 350); // a moment to see the green "got it" before moving on
    }
  }

  /* Play highway: the next note's place on the neck, kept close to the last
     one (charts are pitches only, so the position is a suggestion). */
  const PLAYFB = { fretboard: null, midi: null, pos: null };

  function updatePlayFretboard(nextUp) {
    const el = document.getElementById("rhPlayFretboard");
    if (!el) return;
    if (!PLAYFB.fretboard) { PLAYFB.fretboard = createFretboard(el); PLAYFB.fretboard.maxFret = 15; }
    const tuning = (TUNINGS[(NINJA.prefs && NINJA.prefs.tuning) || "standard"] || TUNINGS.standard).notes;
    PLAYFB.fretboard.tuning = tuning;
    const midi = nextUp ? nextUp.midi : null;
    if (midi !== PLAYFB.midi) {
      PLAYFB.midi = midi;
      const where = document.getElementById("rhPlayWhere");
      if (midi == null) {
        where.textContent = "Next note's place on the neck shows here.";
      } else {
        PLAYFB.pos = (nextUp.note && notePosition(nextUp.note, tuning)) || bestPosition(fretPositions(midi, tuning, 15), PLAYFB.pos);
        const c = nextUp.note && nextUp.note.length >= 7 ? nextUp.note[6] : -1;
        const chordName = c >= 0 && RH.chart.chords && RH.chart.chords[c] ? RH.chart.chords[c][1] : "";
        where.textContent = PLAYFB.pos
          ? (chordName ? "Chord " + chordName + " - " : "") + midiToName(midi) + " - " + describePosition(PLAYFB.pos, tuning)
            + (chartHasPositions() ? "" : " (suggested)")
          : midiToName(midi) + " - outside the guitar's range in this tuning";
      }
    }
    el.style.display = RH.settings.view === "lanes" ? "" : "none"; // the neck view already is a fretboard
    PLAYFB.fretboard.maxFret = Math.max(15, PLAYFB.pos ? PLAYFB.pos.fret + 1 : 0);
    if (RH.settings.view === "lanes")
      PLAYFB.fretboard.render({ target: PLAYFB.midi != null ? PLAYFB.pos : null, live: livePositions(tuning, 15) });
  }

  /* ---------------- capture pane ---------------- */

  function initCapture() {
    document.getElementById("rhCapSave").addEventListener("click", () => {
      const sec = parseFloat(document.getElementById("rhCapSeconds").value) || 12;
      const bpm = parseFloat(document.getElementById("rhCapBpm").value) || 120;
      callNative("rhSaveThat", sec, bpm).then((res) => {
        if (res && res.ok) { showToast("Saved to Inbox", "success"); refreshWave(); window.dispatchEvent(new CustomEvent("rh:capture")); }
        else showToast("Save failed", "error");
      });
    });
    document.getElementById("rhCapWave").addEventListener("click", refreshWave);
    document.getElementById("rhExportLoopBtn").addEventListener("click", () => {
      if (RH.loop.a == null || RH.loop.b == null) { showToast("Set loop A and B on the Play tab first", "error"); return; }
      const bpm = parseFloat(document.getElementById("rhCapBpm").value) || 120;
      callNative("rhExportLoop", RH.loop.a, RH.loop.b, bpm).then((res) => {
        showToast(res && res.ok ? "Loop exported" : "Export failed", res && res.ok ? "success" : "error");
      });
    });
    document.getElementById("rhExportSliceBtn").addEventListener("click", () => {
      if (RH.loop.a == null || RH.loop.b == null) { showToast("Set loop A and B on the Play tab first", "error"); return; }
      const bpm = parseFloat(document.getElementById("rhCapBpm").value) || 120;
      callNative("rhExportSlices", RH.loop.a, RH.loop.b, 0.5, bpm).then((res) => {
        showToast(res && res.ok ? "Slices exported" : "Export failed", res && res.ok ? "success" : "error");
      });
    });
  }

  function refreshWave() {
    callNative("rhCaptureWave", 400).then((peaks) => {
      RH.waveform = peaks;
      drawWave();
    });
  }

  function drawWave() {
    const cv = document.getElementById("rhWave");
    if (!cv) return;
    const ctx = cv.getContext("2d");
    const w = cv.width, h = cv.height;
    ctx.clearRect(0, 0, w, h);
    if (!RH.waveform || !RH.waveform.length) return;
    const mid = h / 2;
    ctx.fillStyle = "rgba(94,200,184,0.7)";
    const n = RH.waveform.length;
    for (let i = 0; i < n; i++) {
      const v = clamp(RH.waveform[i], 0, 1);
      const x = (i / n) * w;
      const barW = Math.max(1, w / n);
      ctx.fillRect(x, mid - v * mid, barW, v * mid * 2);
    }
  }

  /* ---------------- boot ---------------- */

  function init() {
    window.__RH = RH; // read-only window onto game state for routine.js (practice log)
    initViewSwitch();
    buildRoot();
    initSubnav();
    initPlayControls();
    initLesson();
    initSongsControls();
    initRocksmith();
    initArcade();
    initCapture();
    document.getElementById("rhMidiSetup").addEventListener("click", () => {
      const nav = document.getElementById("navLaunchpad");
      if (nav) nav.click();
      const rig = document.querySelector('.fl-subnav button[data-pane="rig"]');
      if (rig) rig.click();
    });
    RH.session = newSession();
    resizeCanvases();
    onNative("rhLive", onLive);
    requestAnimationFrame(gameTick);
    loadStats().then(refreshCharts);
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
