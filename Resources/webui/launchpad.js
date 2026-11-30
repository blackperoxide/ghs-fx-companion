"use strict";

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
        <button data-pane="chords" disabled title="Coming soon">Chords</button>
      </nav>

      <section class="fl-pane on" id="flPaneFlip">
        <div class="fl-row">
          <button id="flLoadBtn" class="btn btn-ghost small">Load audio...</button>
          <span id="flFileName" class="muted small">No file loaded</span>
          <span class="fl-spacer"></span>
          <span id="flPosition" class="muted small">0:00 / 0:00</span>
          <button id="flPlayBtn" class="btn btn-ghost small" disabled>Play</button>
        </div>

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

        <div class="fl-row">
          <button id="flHeartBtn" class="btn btn-ghost small" disabled>&#9825; Heart</button>
          <button id="flExportBtn" class="btn btn-ghost small" disabled>Export...</button>
        </div>

        <div class="fl-tray" id="flTray"></div>
      </section>

      <section class="fl-pane" id="flPaneChords">
        <p class="muted small">Chord pads are coming soon.</p>
      </section>
    `;
  }

  function initSubnav() {
    const buttons = Array.from(document.querySelectorAll(".fl-subnav button"));
    const panes = { flip: document.getElementById("flPaneFlip"), chords: document.getElementById("flPaneChords") };
    buttons.forEach((b) => {
      if (b.disabled) return;
      b.addEventListener("click", () => {
        buttons.forEach((o) => o.classList.toggle("on", o === b));
        Object.entries(panes).forEach(([k, el]) => el.classList.toggle("on", k === b.dataset.pane));
      });
    });
  }

  function setControlsEnabled(enabled) {
    ["flPlayBtn", "flPressBtn", "flReverseBtn", "flBackBtn", "flPitch", "flFilterType", "flFilterCutoff", "flHeartBtn", "flExportBtn"]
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

  function wireControls() {
    document.getElementById("flLoadBtn").addEventListener("click", async () => {
      const live = await callNative("flLoadFile");
      if (live) { onLive(live); setControlsEnabled(true); }
    });

    document.getElementById("flPlayBtn").addEventListener("click", async () => {
      const btn = document.getElementById("flPlayBtn");
      if (btn.textContent === "Play") { await callNative("flPlay"); btn.textContent = "Stop"; }
      else { await callNative("flStop"); btn.textContent = "Play"; }
    });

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
    FL.live = live;
    document.getElementById("flFileName").textContent = live.loadedFileName || "No file loaded";
    document.getElementById("flPosition").textContent =
      fmtTime(live.positionSeconds || 0) + " / " + fmtTime(live.lengthSeconds || 0);
    document.getElementById("flPlayBtn").textContent = live.playing ? "Stop" : "Play";
    Array.from(document.querySelectorAll("#flProfiles button")).forEach((b) =>
      b.classList.toggle("on", b.dataset.profile === live.profile)
    );
    document.getElementById("flBackBtn").disabled = !((live.historyCount || 0) > 0) || !live.loadedFileName;
    renderTray();
  }

  async function refresh() {
    onLive(await callNative("flGetState"));
  }

  FL.onShow = function () {
    refresh();
  };

  function init() {
    buildRoot();
    initSubnav();
    buildProfileButtons();
    wireControls();
    setControlsEnabled(false);
    onNative("flipLive", onLive);
    refresh();
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
