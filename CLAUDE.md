# Handoff: GHS FX Companion

## Newest work: everything in one branch + Riff House lessons (branch `ghs-all-in-one`, 2026-12-27)
- Holds `main` (Riff House hands/3D), `flip-beat-lock`, Drum Gate, `feature/ace-style-addon`, `feature/riffhouse-rocksmith-m1`
  and the latency helper. `main` does not have the Flip/Drum Gate/ACE work yet: Shawn merges this once he has tried it.
- Modelled on the viewer in the "AI just broke guitar" video (ideas only). `rh-lesson.js` = pure rules, `riffhouse.js` "lesson tools" = screen:
  Original / Guide guitar / Both / Just me; song and guide levels; drive, tone, echo; step note by note; whole-song strip (click = go,
  drag = loop); tap the 3D neck to hear a fret; Fix notes (move/remove, undo, reset); your own video in time.
- `Source/GuideGuitar.h`: plucked-string synth, no JUCE. Bends are always a whole step (charts don't store the amount).
- Engine: the recorded part is its own mono buffer now, so its level changes live. Speed slider: last request wins (`audioAsk`).
- Fixes live in `~/Music/GHS/RiffHouse/Lessons/<chart>.lesson.json`, keyed by note index + time; the chart is never rewritten.
  Video path in `<chart>.video.txt`; the page asks for `rhvideo/<chart id>` (whole file, 400 MB cap, never a path from the page).
- Importing a .mp4/.mov takes its sound with macOS `avconvert` (to `RiffHouse/Audio`) and attaches the picture. In-plugin transcription is
  one note at a time: fine for a lick, wrong for chords or a full mix - use tools/riffhouse_import.py for those.
VERIFIED: node tests, `tools/test_guide_guitar.cpp` (in tune to 0.1 cent), browser runs with a mock bridge; on the M1 Pro: full build, `tools/test_riffhouse_lesson.cpp`
(real engine), his own .mp4 and .mov in WKWebView (`tools/riffhouse_webview_check.swift`; add `clock` when the screen is locked), auval for both plugins.
NOT verified: inside Logic, a real guitar or the Jammy, how the guide sounds to him.
Install by hand while Logic is open: move the old bundle aside, copy the new one in, `codesign --force --deep -s -`, then auval. Backup: ~/"GHS plugin backup 2026-12-27".

## Before that: Flip follows the song + playable slices (branch `flip-beat-lock`, 2026-12-25)
- **Follow song tempo** (on by default, needs beat lock): the flip is stretched to the DAW's tempo at the
  same pitch (`BeatGrid::retime`: each beat on its own, placed exactly) and preview runs on the DAW's
  position: in time through loops/jumps, silent when the song stops. Tempo changes re-render once the
  tempo has held still ~250 ms, so it does not track a tempo ramp. Beyond ~1.41x it uses half/double time.
- **Play slices with MIDI** (`Source/SlicePlayer.*`, off by default): C1 (note 36) up = slice 1 up, or "any
  hit plays the next slice". One slice at a time. Slices go in BEFORE the Rack; used notes are removed
  from the MIDI. On an audio track use Rig > Instrument MIDI in.
- **Saved with the song** (`FlipState`; not in Rack presets): stores the file path + the steps, not audio.
  Moved file = a line in the UI, settings kept. Hearts now bring back their own pitch and filter
  (before, loading one applied pitch twice).
- With beat lock on, an unflipped file plays its whole bars only (intro silence/tail trimmed).
VERIFIED (Linux, JUCE 8.0.4): `tools/beatgrid` 84/84; `tools/hosttest` runs the built VST3 in a small host
(MIDI plays a slice on time, save, reopen); screen in Chromium with a mock bridge, desktop + phone.
INSTALLED on Shawn's Mac 2026-12-26 from ~/ghs-flip-beat-lock (own clone; previous plugin kept in
~/"GHS plugin backup 2026-12-26"). auval passes. In Logic, by hand: loads, UI draws, 75 BPM / 8 bars found,
follows a 110 song in half time, Play stays in place with the song, slice click and MIDI notes play.
- **In Logic, put GHS in the INSTRUMENT slot** of a software instrument track (AU MIDI-controlled Effects >
  Grand Healing Studio). MIDI then arrives directly. As an insert on an empty audio track Logic never runs it.
- iCloud "Optimize Storage" placeholders can't be read inside a plugin: `Source/CloudFile.*` downloads first.
- Play twice failed to start on first use in Logic, then worked 6/6; cause unproven, guarded empty host blocks.
NOT verified: save + reopen inside Logic, his real MIDI gear, how stretching sounds on a dense mix. Next from the
Reshape list: per-slice controls + swap, moving FX pads.

## Before that: Flip locks to the beat (branch `flip-beat-lock`, off `ghs-studio-drum-gate`, 2026-12-25)
`Source/BeatGrid.*` (new, pure, no ML): tempo from the file name or an onset autocorrelation, first
beat, a whole-bar grid, and `build()` = the on-grid flip. Flip > "Lock to beat" is ON by default; off
= the old free-time `buildFlip`, unchanged. Chops never cross a bar line, every "1" comes from a "1",
most chops come from the same spot in another bar (groove survives), pitch moves are only
octave/fourth/fifth. Result is exactly N whole bars so it loops. UI: tempo box + half/double, cut
size (1/4, 1/8, 1/16), "Keep bars" chips (locked bars stay sample-exact), Turn > Last Bar is a real bar.
Also fixed: the big FLIP button had no click handler (now re-flips the current profile), and Flip's
controls stayed disabled when the window was reopened with a file loaded.
Asked for with Reshape (retroloops.com) as the reference; ideas only, nothing copied. Not built yet,
in suggested order: per-slice controls + swap, moving
FX pads. Stutter exists inside the profiles but has no knob.
VERIFIED (Linux, JUCE 8.0.4): `tools/beatgrid` 45/45 (cuts within 2 samples of the grid, exact length,
locks, engine end to end); detects 75 BPM / 8 bars on the real "Hear Me Answer" bounce; full VST3
builds; screen exercised in Chromium with a mock bridge (desktop + phone). NOT verified: macOS/AU,
Logic, tempo detection on beatless or loose live takes (type the tempo there). Fast loops (140) can
read as half time - use 2x.

## Before that: Drum Gate merged in (branch `ghs-studio-drum-gate`, 2026-12-24)
`ghs-studio-full` (including the Dec 14 Flip > Find chords commit 7b2e49f, which until now existed
only on Shawn's Mac) + `claude/focused-brown-sgios6` (GHS Drum Gate). Only conflict was
`.gitignore`; both sides kept. Drum Gate stays its own AU/VST3 (`DrumGate/`, read its README), built
by the same `./rebuild.sh`; it is not inside the Companion window. `feature/ace-*` is NOT merged.
VERIFIED here (Linux, JUCE 8.0.4): full project builds (Companion VST3 + Standalone, scanner, Drum
Gate VST3), all 4 Drum Gate ctest suites pass, Console 1 + Studio lattice node tests pass.
ON SHAWN'S MAC (2026-12-26): auval passes; in Logic it loads in mono, draws, gates "Pocket Kit.wav", the
threshold drag works, and Replace fires one synth kick per hit. It was missing from Logic's menu only because
Logic had stayed open since before the install: Logic scans plugins at launch, so restart it after installing.
Init has Retrigger 0 (some hits open twice); most drum presets set it. Quiet drums (peak -16 dB) give low velocities.
NOT verified: Align with several instances in Logic (this Mac hosts AUs in AUHostingServiceXPC_arrow, not in
Logic's own process as DrumGate/README.md assumed), Hit Match, stereo, live mic'd drums.

## Flip > Find chords: audio to chords (branch `ghs-studio-full`, 2026-12-14)
`Source/ChordDetect.*` (new, pure, no ML, nothing uploaded): FFT chromagram (~0.34 s window,
~90 ms hop, 40 Hz-1.6 kHz folded onto pitch classes, gentle per-frame log compression) scored
against 36 overtone-aware templates (12 roots x major/minor/power "5") + "no chord", a small
bass-root nudge, a Viterbi pass with a cost per chord change, short chords merged away, and the
key from Krumhansl-Kessler + tonic-chord time + first/last chord. Power chords are their own
quality on purpose (heavy riffs are root+5th; templates expect a low root's 5th harmonic, which is
a faint major 3rd). Flip > "Find chords" runs it on the loaded ORIGINAL file (job pool), shows
key + a chord timeline (tap a chip = start point), "Send N to Chords" -> `chApplyDetected` ->
`Chords::Engine::applyDetectedChords`: sets key (Major/Minor scale only), maps each chord to a
built-in pad with the same root + 3rd, else adds/reuses a Library pad voiced as found (power
chords stay root/5th/octave), fills the progression strip (max 8), switches to the Chords pane.
Library full -> those chords are skipped and a toast says so. Last result is kept in Flip's live
state (`chords`) so the timeline survives reopening the window; loading a new file clears it.
VERIFIED here (Linux, JUCE 8.0.4 core/audio_basics/audio_formats/dsp): synthetic progressions
(C pop, A minor, low Bb power riff with silent lead-in) all correct chords, changes within 0.3 s,
right keys; on the real "Move This Mountain" instrumental (2:46) it took ~0.55 s and its chord
roots matched the kit's bass MIDI 82% of the time where bass plays (most misses Bbm vs Db).
Pad mapping test (key set, in-key pads, Library add/reuse, full-library skip) passes. Tuned
defaults: bassWeight 0.08, changePenalty 0.12 (higher values tested worse on that song).
NOT verified: the UI in a real plugin window; chord-rich jazz/7th-heavy material (no 7th
templates yet - those come out as the nearest triad). Next Chordio-style pieces Shawn picked
from: lock + re-roll chords, pedal (held bass) mode, formula (custom chord shape) mode.
## Newest work: add-on trained and heard on the Mac (branch `feature/ace-style-addon`, 2026-12-26)
- Trained on RunPod (Secure RTX 4090): 273 of his clips, 60 epochs, 108 min, loss 1.01 -> ~0.69, flat after about epoch 30.
  Whole session cost about $3.10; pod deleted. Per clip ~1.6 s an epoch, captions ~8 s a clip.
- On the Mac: `Style Add-ons/Shawn style` (epoch 60) and `Shawn style (halfway, lighter)` (epoch 30). All checkpoints,
  captions and logs: Seagate `AI/trained-addons/shawn-style 2026-12-26`. Private: never publish or upload them.
- `tools/ace-studio/ghs_ace_api.py` (copied to Seagate `AI/`, started by `Start ACE-Step API.command`; old one kept as
  `.before-addon-fix.txt`): stock ACE-Step says "LoRA enabled" on a Mac but its MLX decoder never gets the add-on, and
  its loader's 6 GB backup got the server killed. The launcher blends the LoRA into MLX itself. Re-copy it after edits.
- Pod lessons are in train_pod.sh: ffmpeg needed, runs must live inside the ACE-Step folder, the trainer exits 0 on failure.
VERIFIED: launcher vs PEFT on a tiny model on the Mac (on/off/strength/unload); 5 real 30 s takes, same seed with and
without; files are valid and differ. NOT verified: how much it sounds like him (his ears), the ACE Studio window with a
real add-on, LoKr through the launcher. Known weak spot: auto-captions (some memos called piano/synth, a vocal "French").

## Before that: ACE-Step style add-on (branch `feature/ace-style-addon`, off `feature/ace-producer-desk`, 2026-12-17)
Goal in Shawn's words: make ACE-Step his "private Suno" that has studied *him*. Two parts:
- `tools/ace-studio`: Style add-on picker (LoRA dirs with adapter_config.json or LoKr dirs with
  lokr_weights.safetensors under ~/Music/GHS/Studio/Style Add-ons, 4 levels, symlinks followed).
  ACE-Step's adapter is server-wide (`/v1/lora/load|scale|toggle|unload|status`, nothing per
  task), so `apply_addon` sets it right before each take: init the model if needed, reuse the
  loaded path, unload+load on change, toggle off for base-model takes. Recipe records name +
  strength. "My sound" prompt preset. 5 mock-API tests + UI harness.
- `tools/ace-train`: the training pipeline actually run by hand on his library that night (274
  clips: 16 own finished songs, 153 memos, 60 amp takes, 40 vocal takes, 5 bass), now as
  re-runnable scripts with 16 synthetic-audio tests. README has the order and commands.
Rules that came from Shawn's real library: 20 files carried Suno tags (incl. "finished" songs
and some .m4a "memos") - never train on them (Suno ToS forbids training other models on its
outputs; he asked, was told no, agreed to re-record instead). Whisper hallucinates "Thank
you." over instrumentals - keep the filters. Running Whisper + ACE-Step LM + other apps at once
with a 97%-full internal drive took the Mac offline - run heavy steps one at a time.
NOT verified: real ACE-Step lora endpoints (mocked from their source, ACE-Step-1.5 main,
acestep/api/http/lora_routes.py), mlx-whisper, Side-Step training on MPS/CUDA, train_pod.sh on
a pod, add-on quality.
## Riff House hands, 3D guitar, results (branch `riffhouse-hands-stage`, 2026-12-27)
Based on `ghs-studio-full`. Goal: show the picking and fretting hand, and make practice rewarding.
- `rh-coach.js` (pure logic, Node-testable: `node tools/test_rh_coach.js`, 18 checks): picks a finger for
  every note (dynamic programming over fingers 1-4, chords handled separately), hand position over time,
  pick strokes, sections, stars, saved bests, venue ladder, difficulty estimate. Fingers are a
  SUGGESTION - charts carry string/fret, not fingers. Checked against one filmed lick (7 slide 8, 10, 11
  = fingers 1 1 3 4).
- `rh-stage.js`: canvas drawing - venue + original guitarist, numbered fretting hand on the neck view,
  picking-hand close-up, scrolling tab. `rh-3d.js`: "3D guitar" view (own model, no third-party art),
  camera presets + drag/zoom, both hands posed from the coach. Lazy-loads `three.module.min.js`
  (three.js r170, MIT, licence beside it); without WebGL it falls back to the neck view.
- Results screen after a song, weakest section -> loops it at 0.75x. Bests in
  `~/Music/GHS/RiffHouse/stats.json` (`rhStatsLoad/Save`). Wait mode / dynamic difficulty never set bests.
  Slower runs top out at 4 stars (under 0.95x) or 3 (under 0.75x). Songs are never locked.
- Fixed: charts with NO backing audio never moved (the engine only advanced while audio played); loops
  scored nothing after the first pass.
VERIFIED: coach tests; full simulated runs in Chromium (perfect run, weak section -> practice loop, pause,
short audio, bass, chords, no WebGL). On the user's M1 Pro (macOS 27.3): AU, VST3 and Standalone
compile; the web UI runs in WKWebView over a custom scheme at 60 fps in 3D with a real chart; engine
test for silent charts passes (`tools/test_riffhouse_silent.cpp`, links the SharedCode library).
NOT verified: inside Logic, auval, scoring from a real guitar/Jammy. The installed plugin on the Mac was
built from `flip-beat-lock`, which is NOT in main yet - installing main would drop Flip beat lock,
Drum Gate and the ACE work. Those branches conflict with this one only in CLAUDE.md.

## Newest work: phone remote + host latency (branch `ghs-studio-full`, 2026-12-10)
- Phone remote (`Source/RemoteServer.*`, `Resources/webui/remote.html`): a small HTTP server
  (juce::StreamingSocket, ports 8780-8789, all interfaces) serving one self-contained phone page.
  Off by default; Rig tab > Phone remote turns it on, shows the URLs (hostname.local + LAN IPs)
  and a 6-digit pairing code. Pairing gives the phone a random 128-bit token (phone localStorage;
  Mac side in ~/Library/Application Support/GHS FX Companion/Remote.json so phones stay paired).
  5 wrong codes -> new code. Only a fixed call list (processor's handleRemoteCall): chord pads/
  settings/target/loop/all-off, Flip profiles/reverse/back/heart/play, Rack bypass + preset load,
  state/live. Plain HTTP - home Wi-Fi only (UI says so). Remembered as on, but only starts
  listening once a GHS window opens (never during host scanning/validation). One server per
  process; calls go to the most recently opened instance.
- The Rack now reports its latency to the host (series + slowest lane), re-checked at 2 Hz.
VERIFIED: server test over real HTTP with curl (16 checks: serving, path tricks, unpaired/wrong
code refused, pairing, calls on the message thread, live, lockout, forget, restart behaviour);
end-to-end in Chromium as an iPhone 13 against the real server + real ChordEngine state (pair,
pads, scale change, bypass, Flip, reload stays paired). All sources compile. NOT verified: macOS
firewall prompt, a real phone on real Wi-Fi, Logic's delay compensation with the new latency.

## Chart import with exact fingering (branch `ghs-studio-full`, 2026-12-10)
`Source/ArrangementImport.*` reads Rocksmith-style arrangement XML (the open format EOF and
DLC Builder write; on macOS DLC Builder saves these XMLs when it opens a custom song). Riff House
> Songs > "Import chart XML (exact fingering)..." takes one XML or a folder (and its
`arrangements/` subfolder); song audio beside the XML (same name first, preview clips skipped,
never searches wider than the song folder) becomes the backing. Never opens .psarc or anything
encrypted, and .wem audio isn't readable - convert it to OGG/WAV first.
- Parsing: single-level charts as-is; multi-level (dynamic difficulty) charts take each phrase
  iteration from that phrase's maxDifficulty level; falls back to transcriptionTrack. Chords use
  chordNotes, or the chordTemplate shape for "high density" repeats. linkNext notes merge into one
  held note. ignore="1" skipped. Tuning offsets -> open-string MIDI; bass = 4 strings (E1..G2).
  ASSUMPTION (unverified against a real capo chart): frets are absolute and an open string under a
  capo is shown/sounded at the capo fret.
- Chart notes become [t, dur, midi, string, fret, techniqueFlags, chordIndex] plus chart fields
  positions/tuning/stringCount/capo/chords/anchors/sections - older charts (3-field notes) still work.
- Neck view uses it: real string/fret (no "(suggested)"), the chart's anchors as the hand band,
  chord names, technique marks (H P / b PM harmonic x tr ~ > T PH), section name, 4-string bass,
  frets up to 24. A chord is judged as one strum (any of its pitches counts; a miss settles it once).
VERIFIED: 23-check importer test (JUCE core, Linux) on hand-written XML covering all of the above;
all sources compile; neck view exercised in Chromium with importer-format charts. NOT verified:
real DLC Builder/EOF exports, real capo charts, macOS.

## Riff House fretboard + direct MIDI input (branch `ghs-studio-full`, 2026-12-10)
- Note Ninja (Riff House) now shows WHERE to play, not just the note name: a fretboard (SVG,
  tab orientation - high e on top) with the target dot labelled, plus "3rd fret, string 4 (D)".
  Settings (saved in localStorage): tuning (standard / drop D / half-step down), fret range
  (0-3 for first lessons up to 0-12), strings (all / low three / high three), natural notes
  only, show every place a note lives. Any position sounding the right pitch scores.
- Play tab has a new default "Guitar neck" view: notes fly in perspective toward a fretboard,
  each a gem on its own string carrying its fret number; a band marks where the hand should
  sit; the next note's landing spot is ringed and named. One colour per string everywhere
  (GHS's own palette - genre-inspired by Rocksmith/Guitar Hero, not copying either game's art).
  Charts are still pitch-only, so string/fret is a suggestion (least hand movement). The old
  pitch-lane view stays as "Pitch lanes (keys / voice)".
- Why the user's MIDI didn't reach Riff House: GHS only ever got MIDI from the host, and Logic
  doesn't send keyboard MIDI to an audio-effect plugin by default (the Standalone app needs
  each MIDI input ticked in Options > Audio/MIDI Settings). New: Rig > "Instrument MIDI in" -
  MidiLink::Hub opens that device itself and the active instance merges its notes into the
  block's MIDI (Riff House, one-finger chords, Rack instruments). Learned pedal messages are
  filtered out; notes older than 300 ms are dropped (host not processing). Riff House has a
  "MIDI input..." button that jumps there. Picking the same device the DAW already routes
  doubles the notes - the UI says so.
VERIFIED: all sources compile vs JUCE 8.0.4 (Linux); MidiLink test now 22 checks, all pass
(incl. instrument feed); Note Ninja + neck highway exercised in Chromium with a fake chart and
fake live pitch (target shown, hit scores, readout correct), phone width fixed (Riff House
tab bar now wraps). NOT verified: real MIDI devices, macOS, a DAW.
Idea on file (not built): import Rocksmith-style arrangement XML (community CDLC authoring
format) so charts carry real string/fret/technique data. github.com/CyanIC64/RS_CDLCPlayer
does this in a browser, but has NO license file - don't copy its code; write our own parser.

## MIDI Link / Rig pane (branch `ghs-studio-full`, 2026-12-05)
`Source/MidiLink.*` + a third Launchpad sub-pane, "Rig". The user's rig: BOSS Katana Mk2 whose
USB goes through a CME WIDI Uhost (Bluetooth MIDI - user reports say this works with a
Katana-100 Mk2), a CME WIDI Jack for pedals/controllers, and Tone Ninja (independent Katana
editor/librarian app, Bluetooth or direct USB on Mac/iPad) for editing tones. Division of
labour: Tone Ninja edits tones; GHS only switches Katana channels and takes pedal input.
- One `MidiLink::Hub` per process (SharedResourcePointer, like Console 1's DeviceHub): owns one
  input + one output port by name, reconnects every 2 s (Bluetooth ports come and go), settings
  in `~/Library/Application Support/GHS FX Companion/MidiLink.json` (rig-level, not per song).
- In: learn (press a pedal) -> action: chord pad (held), chord loop toggle, chords all-off, Flip
  again/reverse/back/heart/play, Rack slot bypass, next/previous Rack preset, Katana channel.
  Notes, CCs (>=64 = pressed) and Program Changes; toggles fire on press only. Actions go to the
  instance whose window opened most recently (`claim`).
- Out: Program Change per Katana channel (Panel, A1-A4, B1-B4), MIDI channel + program numbers
  editable. Defaults 0-8 are a GUESS - no official Katana Mk2 PC table was found; the user must
  confirm on the amp. Rack chain presets can be linked to a channel (sent on preset load).
- Caveat told to the user: a Bluetooth MIDI adapter usually holds one connection, so Tone Ninja
  on the phone and GHS on the Mac probably can't both use the Uhost at once; with the amp on the
  Mac, CoreMIDI lets both apps share the port.
VERIFIED here: compiles against JUCE 8.0.4 (Linux); a 17-check hub test passed (learn, press vs
release, channel matching, relearn replaces, owner claim/fallback, settings persist). Rig pane
rendered in Chromium (desktop + phone, no errors). NOT verified: real Bluetooth/USB MIDI ports,
the Katana's actual response to Program Changes, macOS.
Paused, not started: the Wi-Fi phone remote (option 2 from the iOS question) - user interrupted
it for this; next up.

## Chords pane in Launchpad (branch `ghs-studio-full`, 2026-12-05)
`Source/ChordEngine.*` + the Chords sub-pane in `Resources/webui/launchpad.js/.css`. Rule-based,
no AI. Key + scale (Major/Minor/Dorian/Mixolydian/Harmonic minor/Phrygian) gives 7 in-key pads
+ 6 borrowed "colour" pads (major keys: iv bVI bVII II bIII III; minor keys: IV V bII I II
vii°) = 13 built-in, plus up to 16 Library pads imported from the user's own MIDI chord packs
(notes starting within a 32nd = one chord, played exactly as voiced in the file). Chord types:
triad, 7th, 9th, 11th, 13th, sus2, sus4, add9, 6/9 (scale-stacked; 11ths drop a clashing major
3rd, 13ths drop the 5th). Voicing close/open/+bass, optional smooth voice leading. Plays into
one chosen Rack slot (its target follows the plugin on reorder): pads by mouse or computer keys
(1-7, Q-Y, A-K/Z-,), one-finger mode (the user's MIDI keyboard: scale note -> that chord, host
notes stripped on that slot only), and a free-running loop of a progression at host tempo.
Progression ideas + Capture build a strip of up to 8; Export MIDI writes to
~/Music/GHS/Studio/Chords. Settings + library persist in a `ChordsState` sibling node.
Processor change: per-slot MIDI is now assembled in a preallocated scratch buffer whenever a
slot gets more than plain host MIDI (host-only still passes the shared buffer, as before).
VERIFIED here (first real compiles this project has had in this sandbox): JUCE 8.0.4 cloned to
a scratch dir; every `Source/*.cpp` passes `g++ -fsyntax-only -Wall` against it on Linux;
ChordEngine compiled + linked with juce_core/juce_audio_basics and a 20-check test passed (chord
names/notes for every type, one-finger mapping, no stuck notes over a messy press sequence,
loop step = exactly one bar, library import, persistence round-trip, MIDI export length). The
pane was rendered in Chromium against real engine state (desktop + phone width, no errors).
NOT verified: macOS build (JUCE_MAC paths), real instruments in a DAW, AU/VST3 behaviour.

## Rack routing - M/S, parallel lanes, sidechain (branch `ghs-studio-full`, 2026-12-02)
Asked for after comparing against Nuro's Blockchain Ultra: real multi-FX reach out of the
user's *own* plugin library. Three per-slot controls on each Rack card, all in
`Source/PluginProcessor.*` (`processSlot` is now the one place a slot gets processed):
- **M/S** (`slotMidSide{i}` param): encode L/R->M/S right before that slot, decode right after.
  Brackets one slot only. No-op on mono.
- **Lane** (`slotLane{i}` param: Series / A / B / C). From the first lane-tagged slot, each
  used lane gets a copy of the signal, runs its slots in index order, and they're mixed back
  (`laneGainA/B/C` -24..+6 dB, `parallelDry` -60 = off). Series slots after the split run after
  the mix. Lanes + dry are latency-aligned with internal delays (`LaneDelay`, 1 s max). No lane
  tagged = exactly the old series chain. A "Parallel mix" bar appears at the top of the rack
  when a lane is in use. Dragging is now a real reorder (was a swap); bypass/MIDI/M/S/lane/
  sidechain, Console 1 mappings and Voice's target all follow their plugin.
- **SC** (sidechain, non-parameter state, saved as `sidechain` on each `Slot` node). v1 source
  is always the dry input (the raw signal before the rack) - "keep the original reference" in
  the user's words. Only shown when the plugin has a second input bus that accepts mono/stereo
  (checked at load with `checkBusesLayoutSupported`). Toggling re-prepares that one plugin
  under the callback lock (a short blip). Also: a plugin whose extra bus can't be disabled now
  gets a correctly wide buffer instead of being fed too few channels; a failed manual load now
  leaves the slot's previous plugin in place; load/unload swap plugins under the callback lock.
NOT verified: no JUCE build/DAW here. Sidechain bus negotiation has never run against a real
AU/VST3 compressor or gate - AU bus activation in particular may need adjusting. The Rack
still doesn't report its total latency to the host (`setLatencySamples` is never called) -
pre-existing, and now more noticeable with lookahead plugins in lanes. Check after building:
plain (no-lane) drag reorder still behaves, a lane setup sums without phasing, and a
sidechain compressor ducks from the dry input.

## Flip, rule-based sample flipping (branch `ghs-studio-full`, 2026-11-30)
A new "Launchpad" tab, Flip sub-pane. Load your own audio (`Source/FlipEngine.*`), press
FLIP for a deterministic chopped/reversed/resequenced/pitched variation (four fixed profiles:
Bounce/Roll/Drift/Space), Turn/Reverse/pitch/filter it further, heart up to 8 favorites into
a tray, Export writes a WAV to `~/Music/GHS/Studio/Flips/` and reveals it in Finder. No
generative AI, no ML - inspired by Looplair's Flip and oneplugin.ai's FLIPSHIT. The sub-nav
has a disabled "Chords" tab already in place for the next Launchpad piece (below) to land in
without restructuring. Caught and fixed during review, not left for the user to hit: preview
playback and WAV export were both briefly going out at the loaded file's own sample rate
instead of the host's - fixed to resample the same way RiffHouse's own backing-track
playback already has to. NOT verified: no macOS/DAW build test; the actual chop/resequence
*feel* of the four profiles is a creative-tuning question that needs real ears on real audio.

## Newest work before that: Vocal Chain, DiffVox reference matching (2026-11-30)
A "Vocal Chain..." button next to Import Recipe in the Rack tab. Give it a dry vocal take
and a reference recording (typically a Suno vocal stem), and `tools/vocal_chain_suggest.py`
fits Sony's DiffVox (vendored at `tools/vendor/diffvox`, MIT, pinned commit confirmed in
that folder's `VENDORED.md`) to the gap between them, writing a named-value JSON
(EQ/compressor/delay/reverb/pan) that `Source/VocalChainImport.cpp` turns into the same
suggestion-modal flow the guitar-tone "Record & Suggest" path already uses. Deliberately no
zero-reference mode - DiffVox needs a reference by design, and this user's workflow always
has one (the Suno stem). Grounded by actually cloning and reading DiffVox's source (not just
its README) - see the plan this was built from if questions come up about parameter mapping.
NOT verified: no PyTorch/GPU in this sandbox, so `vocal_chain_suggest.py` has never actually
run. First job when tested: run it for real, report back wall-clock time for the default
2000 epochs on CPU, and whether `reg-ckpts/`'s pretrained regression CNN is needed instead
(see the script's own docstring for that fallback).

## Also in flight this session (a unified "Studio Launchpad" push, in this order)
1. Vocal Chain - done.
2. Flip (above) - done.
3. Chord-pad grid - done (see top).
4. Voice latency tuning (v1 is ~90-150ms, stated honestly in its own plan) - next.
5. Voice v2: a trainable vocal-percussion rhythm classifier (deferred from v1 on purpose -
   genuinely new ML work, not a quick add; gets its own planning pass when its turn comes).

## Newest work: Voice tab, voice-to-MIDI (branch `ghs-studio-full`, 2026-11-26)
Real-time voice-to-MIDI: sing/hum a melody, it drives one chosen Rack slot's hosted
instrument/sampler directly - no external virtual MIDI port, no DAW routing, unlike
Dubler 2. Melody mode only (v1); vocal-percussion rhythm mode (trainable hit
classification) is a separate, later v2, not started or scaffolded. See
`Source/VoiceEngine.h/.cpp` - reuses `RiffHouse::decimate`/`rmsOf`/`detectPitchYin`
(now externally linked, were anonymous-namespace-private to RiffHouseEngine.cpp) and
`Visuals::Engine`'s fast/slow envelope-follower idiom for note onset/offset.
Built and syntax-reviewed line-by-line against the real surrounding code (no vendored
JUCE checkout in this sandbox, so **not compiled here**). NOT verified: actual AU/VST3
build (`BinaryData::voice_js`/`voice_css` symbol names are inferred from the existing
hyphen-stripping behavior, not confirmed by a real build), real microphone input against
the chosen gate (0.0015-0.012 RMS)/clarity (0.72) thresholds, any DAW/Logic host test of
the new `voiceEnabled`/`voiceSensitivity` parameters or the modified rack `processBlock`
loop. First job when Shawn is home: `./rebuild.sh`, then the Voice tab's own verification
steps in `/root/.claude/plans/valiant-seeking-meadow.md` (load any sampler into a Rack
slot, pick it as Voice's target, sing/hum, confirm it plays with zero extra MIDI routing).

## Combined branch: `ghs-studio-full` (2026-11-09)
Shawn asked for Riff House and GHS FX Companion to be one full branch. `ghs-studio-full` =
`console1-controller` (which already contained riffhouse -> riffhouse-routine -> studio-launchpad,
linear history) + TRIO work. Work here from now on; the older branches are kept, not deleted.
New in this branch: `docs/TRIO.md`, `tools/trio_capture.py` (+ `tools/test_trio_capture.py`),
`tools/trio_firmware.py`, `tools/rea_mac_install.sh` + `tools/rea/` (REA 6.5.0 pinned).
Trio rule: never build or flash a modified TRIO MCU image; DSP experiments only, stock DSP first.

## Newest work: Console 1 controller (branch `console1-controller`, off `studio-launchpad`)
Read `docs/CONSOLE1.md`. Console 1 Mk I as hands-on knobs for hosted plugins: on-screen map, Learn, auto-map
suggestions, per-plugin profiles, ring/LED feedback, simulator. Built while Shawn was away from his hardware:
verified in a Linux sandbox only (engine tests 52 pass incl. ASan/UBSan, real engine behind the real UI in
headless Chromium). NOT verified: macOS build, JUCE webview, physical MIDI port, rings on hardware, real
plugin parameter names. First job when he's home: the "Home test" in docs/CONSOLE1.md, then fix in the
order of its troubleshooting list. Treat the CC table as an assumption until the MIDI Monitor confirms it.

# Studio launchpad branch (previous work)

Read this first. Owner: Shawn (musician, combat veteran with TBI and executive dysfunction).
His product goal: one calm dashboard that helps him finish songs. Suno export -> DAW (Logic / Luna / Ableton)
-> rebuild with his own instruments -> mix -> master -> perform. Later, a quiet assistant that acts like a
producer / mix engineer without nagging.

## Branch and rules
- Work on `studio-launchpad` (off `riffhouse-routine`). Do not touch `main`. Open a PR when asked.
- Read `docs/STUDIO.md` (what exists, folders, design rules, planned order, known limits).
- Shawn works best with small, digestible, sequential steps. Do one milestone at a time and report plainly.
- UI must stay calm: no pop-ups, sounds, flashing, streaks or guilt. Assistant suggests, never changes a session without a click.
- Never delete or overwrite his files. Templates are copied, never edited; imported originals go to Drop/Done.
- Do not claim something works unless you ran it. Say what you could not test.

## State (as of 2026-10-11)
Built and pushed: Studio tab (template launcher, Suno Drop folder import, six song stages with checklists,
rule-based next-step card with Quiet/Nudge/Coach, "I'm stuck").

Verified in a Linux sandbox only:
- `Source/StudioEngine.*` compiled against JUCE 8.0.4 core and run on fake data (zip import, session copy, JSON).
- `addStudioFunctions` in `PluginEditor.cpp` syntax-checked against JUCE headers.
- UI exercised in headless Chromium with a mock bridge. `node tools/test_studio_lattice.js` passes (17).

NOT verified (do this first, on macOS):
1. `./rebuild.sh` builds AU + VST3 + Standalone with the new files and BinaryData names
   (`studio_js`, `studiolattice_js`, `studio_css`).
2. Studio tab renders in the real JUCE webview and the `st*` native calls work.
3. Add a real Logic `.logicx` template (a package) and a `.als`; confirm the copy opens in the right DAW.
   Check the file picker can select packages, and that a folder-style template (Luna) copies correctly.
4. Drop a real Suno Multitrack zip; confirm stems import (Suno exports are 32-bit/48 kHz WAV).
5. The window is opened inside Logic as a plugin: confirm file picker and "open in default app" behave there;
   the Standalone target is the intended home for the launchpad.

## Side branch: `riffhouse-latency-suggest` (2026-11-10, off `studio-launchpad`)
Riff House Play tab: the Latency slider is now remembered, and after 8+ steady hits a quiet button offers a
measured value ("About 40ms late. Use -40ms"). Nothing changes without a click. Logic is in
`Resources/webui/rh-timing.js`; `node tools/test_rh_timing.js` passes (13).
Verified: unit tests, and headless Chrome with a mock bridge (suggest, apply, persists across reload).
NOT verified: the macOS build (new BinaryData name `rhtiming_js`), and whether localStorage persists
inside the real JUCE webview. If it does not, the slider simply starts at 0 as before.

## Next milestones (in order)
1. Fix whatever step 1-5 above reveals.
2. Local mix analysis from stems (reuse `ToneAnalyzer`): loudness, spectral balance, stereo width, masking. Numbers only.
3. Optional advice layer: turns those numbers into 1-2 sentences. Off by default, user's own API key, never send audio.
4. Attach per-stem chain suggestions (existing recommender) to the Mix steps.
5. Setting knobs inside hosted plugins from a suggestion (hard; last).
6. Auto-detect BPM / key on import.

## Open questions for Shawn
- Which templates and DAWs should be default buttons (Logic, Luna, Ableton)?
- Does WAX load Suno Studio and keep a sign-in inside a DAW track? (Untested; he runs the test on his machine.)
- Meaw:Chain / Meaw:Assist purchase planned for November sale; use it only as a comparison, not a dependency.
