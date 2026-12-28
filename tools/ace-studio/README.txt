GHS ACE Studio 2   /   Producer desk for Mac

START
Extract to a new folder. Leave your existing GHS, Relay and ACE-Step folders
intact. If the v1 interface is open, wait for any render to finish and stop
only the interface with Control-C. Keep your local ACE-Step API on 127.0.0.1:8001.
Run Open Studio.command for local mode. No additional Python packages required
with Python 3.9+. Alternatively run python3 studio.py in the extracted folder.
The browser opens at http://127.0.0.1:8017/ on the same Mac. Keep its Terminal
window open. If prompted for your server launcher, only choose a trusted script.
Skip that step if you just want to plan. Never disable macOS security to run it.
When an API key is required set ACESTEP_API_KEY in the launching Terminal only.

PRODUCE ONE CONTROLLED COMPARISON
1. Choose a clean instrumental WAV (10–600 seconds, up to 256 MiB). Audition
   it and check the peak and RMS. Use New song for text-only generation.
2. Pick an existing sound direction or edit it. Select the performance to
   preserve, a production change and a note. Draft locally, review and apply.
   Suggested influence values are starting points, never a guarantee of timing.
3. For a first comparison use a fixed seed (e.g. 4127) and one consistent
   model. The default is 8 steps for Turbo. Generate one take. The first model
   load may take several minutes. The API indicator checks service health only.
4. Check levels compares the take to the currently selected WAV. Sample peak
   and RMS are measurements, not true peak, LUFS or musical quality. Inspect
   flags by ear. Reuse settings and change one variable. A random seed cannot
   be recovered from a recipe without a stored seed. Re-select the right WAV.
5. Save WAV or send the selected take to GHS. Check Studio/Drop in FX Companion
   after four seconds. This copies a stereo or mono reference, not separate
   tracks. Existing WAVs and JSON recipes remain in ~/Music/GHS/Studio/ACE Renders.
   Resume check uses the existing task. For uncertain submissions check the
   server queue before retrying. Control-C stops the interface only.
6. Save choices is optional. It stores one direction, notes, priority, focus,
   influence, steps and seed in this browser profile. It excludes file contents
   and the lyrics field. Clear site data to remove saved choices.

YOUR STYLE ADD-ON (trained LoRA or LoKr)
Put each trained add-on folder in ~/Music/GHS/Studio/Style Add-ons (a folder
with adapter_config.json, or with lokr_weights.safetensors; up to four levels
deep, so a whole training output folder works; an alias or symlink works too).
Pick it under Style add-on and set its strength (start at 80%, lower it if the
take copies your recordings too closely). Studio loads it into ACE-Step just
before the take, reuses it while it stays selected, and switches it off for a
take set to None. ACE-Step holds one add-on for all its clients, so another app
using the same server can change it between takes. The recipe records the
add-on and strength. The training pipeline is in tools/ace-train.

ADVISORS
Default mode uses local templates and measurements. Prepare brief generates
editable text. Review for sensitive details, then copy it to Claude or Magica.
Paste the answer and review the proposal. No provider service is required.
For optional one-turn Claude Code use Enable Claude.command instead of the
normal launcher. Requires a compatible signed-in Claude Code CLI. Confirm its
path, then approve each request in the browser. Claude can incur usage charges.
The app passes the visible brief on stdin, no audio file, API key variables,
or lyrics field. Restricted mode, no built-in tools or MCP, temporary working
directory, no session persistence, one turn and no automatic retries. Your
Claude account, device policy and provider data handling still apply. Neither
the CLI nor the web UI is a sandbox for untrusted local applications. Stop
the interface and relaunch normally to disable. Manual review remains available
if the CLI, its flags or authentication are unavailable.

PERPLEXITY COMPUTER
Studio has no Perplexity network client. It cannot bill your account. The ledger
starts locked at 0 and tracks manually entered credits, not money. Set a total
allowance, reserve an estimate, then manually send the prepared text only if
you accept the provider's terms. Use actual usage from Perplexity to settle,
or 0 for a cancellation. A reservation cannot enforce a provider-side limit.
One outstanding reservation across tabs. The cap is cumulative, with no
automatic reset. Increase it by the new allowance for a new cycle. A paid
question with matching normalized text is blocked. New questions are allowed.
Only question hashes, IDs, amounts and timestamps persist in producer.sqlite3
under ~/Music/GHS/Studio. After reload the question is gone but a reservation
can still be settled. Keep this file private. No public ports or Relay access.

VALIDATION
python3 -B -m unittest test_studio test_producer
(test_studio includes the style add-on checks against a mock ACE-Step.)
node test-ui.cjs
node test-producer.cjs
Optional end-to-end test with Playwright and Chromium: python3 test_browser.py
Tests use mock APIs, synthetic WAVs and temporary storage. No paid calls.

REFERENCE MATCH AND FLOWAVE
For detailed measurements, install FFmpeg separately if needed. Use Compare
take or choose A, then choose a like-for-like B. Click Compare audio. This
uses the existing GHS comparison engine. In Review with Claude or Magica,
select Include reference match measurements, then prepare a fresh brief to
include the numerical differences. Paths and plug-in names are omitted.
Read FLOWAVE.md for the existing optional export and separate GHS Match tool.
The basic meters and producer desk work without FFmpeg. For the two
additional reference tests run python3 -B -m unittest test_match.


SESSIONS (multitrack page)
Run Open Sessions.command, or open http://127.0.0.1:8017/session while Studio runs.
It starts the light ACE-Step server from the external drive when that is there.
- Library adds finished takes. Two takes on one track become take lanes: drag
  across a lane to use that part. Joins are crossfaded.
- Record puts your voice on its own track, one lane per pass, after a one-bar
  count-in. Wear headphones. Mic tab: choose the input and shift late takes.
- Make: new music around what you tick, your take sung in another voice, redo
  a selected range, or a new song from words. Results land as new lanes.
- Export: full mix, the selection, or one WAV per track, all from bar 1.
Songs are saved in ~/Music/GHS/Studio/Sessions, voices in .../Voice.
Changing BPM moves clips with their bars. It does not stretch the audio.
Checks: node test-session.cjs; python3 -m pytest test_studio.py;
python3 test_session_browser.py (needs Playwright and Chrome).
