GHS  /  ACE Studio                                  Mac • Local edition 1.0

START
1. Connect your AI drive. If the API is offline, the launcher looks for
   Start ACE-Step API.command inside AI on a mounted drive. Verify the path
   and press Return to open your trusted script, or type skip. No install is
   performed. If your launch script has another name, run it manually first.
2. Unzip the kit. Open “Open Studio.command” and leave its window open.
   Requires Python 3.9+ with no additional packages. If Finder will not open
   the launcher, use a fresh Terminal window, type python3 followed by a space,
   drag studio.py into that window and press Return. Paths with spaces work.
3. The local interface opens at http://127.0.0.1:8017/ in your Mac browser.
   Studio.html opened directly is a preview. The server provides live controls.
   Your iPhone has a different localhost. No LAN access is required or enabled.
4. Pick a WAV, audition it, set direction, select instrumental or enter lyrics.
   Choose Generate. Use 8 steps with Turbo. For slower models choose the step
   count recommended for the checkpoint. Batch size is one. The first model
   load may take several minutes. The online indicator checks /health only.
5. Play or download your result. Send to GHS copies a finished WAV into
   ~/Music/GHS/Studio/Drop. Open Studio in GHS FX Companion and click Check now
   after 4 seconds. It becomes a new reference song, not a multitrack session.
   The retained WAV and JSON recipe are in ~/Music/GHS/Studio/ACE Renders.
   Recipes store prompts and lyrics locally. Protect private client material.
6. Stop the interface with Control-C after rendering. This does not stop
   ACE-Step. Restart the interface and choose Resume check for a paused task.
   If submission timed out before returning a task ID, inspect the ACE-Step
   queue first to avoid spending compute on another take.

MOVE THIS MOUNTAIN
Unzip MTM-ACE.zip separately. Select its Instrumental.wav (166.8 seconds).
Use Heavy riff, 84% influence and Instrumental. For a vocal guide choose
Full.wav, uncheck Instrumental and add your own lyrics. Existing takes are
never overwritten. Source influence does not guarantee exact alignment.
MTM-Rebuild.wav is the already layered demo. Avoid double layering by
starting with the original instrumental. A ZIP is not an audio input.

OPTIONAL NATIVE BUTTON
If already on the GitHub feature branch, skip the helper and just rebuild.
The Drop workflow works without a rebuild. For the button, run the included
add_to_ghs.py with the path to a clean ghs-studio-full checkout as its only
argument. It checks the patch first, creates a local feature branch and copies
the interface into tools/ace-studio. It never commits or pushes. Rebuild the
JUCE app using the repo instructions. The new button opens the local UI in
your browser. Start the launcher first. Run integration from the downloaded
kit only. The patch and helper are not needed after integration.

REVIEW
The source patch adds a fixed loopback URL exception and checks audio copy
and song persistence before moving imports to Done. It does not verify all
individual files in multitrack ZIPs or address simultaneous app instances.
Use a test folder or backup when validating native import. Test a read-only
destination, a failed save and normal WAV and ZIP import before merging.
A failed move into Done can still cause a repeat import. Use one Studio window.

Local interface tests: python3 test_studio.py and node test-ui.cjs (Node 18+).
The tests use a temporary folder, simulated API and DOM. No real inference.
On Mac check actual playback, disk permissions, template routing, and model
behavior. If your API requires auth, set ACESTEP_API_KEY locally in the shell
that launches studio.py. Do not paste keys into a prompt or share them.
