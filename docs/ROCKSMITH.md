# Rocksmith 2014 in the Riff House tuner

This branch adds a launcher and input checks to GHS FX Companion. The game runs separately. It reads its own input and keeps its own songs and scores. GHS does not send audio to the game, install game files, or access Steam credentials.

## Build the standalone app on Apple Silicon

From an existing clone, create a separate working folder to preserve your studio checkout. Choose an unused path.

```sh
git fetch origin feature/riffhouse-rocksmith-m1
git worktree add --detach ../ghs-rocksmith-test FETCH_HEAD
cd ../ghs-rocksmith-test
bash tools/rocksmith_m1.sh
```

Use a native Mac terminal with Xcode command line tools, Git, CMake 3.22+ and internet for JUCE. The script builds only Standalone with two parallel jobs, checks ARM64 and microphone permission metadata, then opens the test build. Close any other GHS standalone instance first. The test app can use existing GHS preferences. Use --check for device and application discovery only. Skip riffhouse_mac_setup.sh because it changes branches.

## First test

1. Connect the Real Tone Cable. Start at low headphone volume. Grant GHS microphone access. In standalone audio settings select the cable for input and a wired output. Try 48 kHz and 128 frames if available. With headphones and the guitar connected, disable the standalone input mute if present.
2. Open Riff House > Tuner and press Check input. Play an open A string on a standard guitar. Expect about 110 Hz and a moving RMS reading. Check input refreshes the host configuration. Block duration excludes device and processing delays.
3. Select Steam if you have a compatible Mac installation. Steam launches app 221680. For a Windows-only Learn & Play license on a Mac, see the independent [RS Re-ARMed project](https://github.com/bbelgg/rs-rearmed) and review its installer before deciding to use it. GHS looks for RS Re-ARMed.app or RS Re-ARMed Learn & Play.app in your Applications folder or the system Applications folder. Open manually if installed elsewhere.
4. Launch game and calibrate the same dry input there. Verify the tuner continues responding while the game is running. If simultaneous capture fails, test each app separately and check permissions and sample rates. No virtual cable or device changes are made by GHS.
5. Monitor one guitar path. Check Monitor externally to hear the game with GHS rack output muted. For GHS effects, uncheck it and turn down the game's guitar volume while leaving the backing up. Stop any GHS backing track first. In a DAW this switch also mutes the rack on that track.
6. Check for glitches before trying 64 frames. Record the macOS version, game edition, actual input/output devices and behavior in both apps for troubleshooting.

For UI tests run `node tools/test_rocksmith.js` with Node 18+. These tests mock the native bridge. They do not exercise audio hardware, game launches or the Mac build.
