# GHS Studio • Reference match

Run Open Studio.command on the Mac with Python 3.9+ and FFmpeg on PATH. With Homebrew, use brew install ffmpeg if needed. Stop any older Studio UI occupying 8017 first. You can skip starting ACE-Step for local comparisons. Generation uses your existing API on port 8001. No changes to the model server are required.

1. Run GHS FX Companion Scanner to refresh KnownPlugins.xml. Name matching is approximate. Check licensing and compatibility in the host.
2. Choose Compare take or select a mix WAV for A. Select the reference for B. Compare similar passages from the same offset, up to 256 MiB each. Switch A/B carries the playhead and attenuates the louder file in the player. No automatic time alignment. Use desktop audio controls that support software volume.
3. Export for Flowave saves the original A and Chain.json in ~/Music/GHS/Studio/Flowave/<id> on your Mac. B audio is discarded. GHS recipe import matches stage candidates. Suggested values are guidance, not serialized plugin states.
4. In Flowave Assistant add a local stdio program named GHS Match. Set program to /bin/bash and pass one argument, the absolute path to Start in this folder. In Finder select Start and press Option-Command-C to copy its path. Use the new bridge for ghs_mix_plan. Allow the exported folder in Flowave. Paste the copied instructions into a new empty song. The Assistant can receive paths, plugin names and measurements via its AI provider. The read-only bridge never changes tracks. Flowave must support and approve each import, insert and parameter operation. Verify the results before saving.
5. For a Suno Studio multitrack ZIP use GHS Studio Drop on the ACE branch. Keep all stems aligned to the same start. Match the bounced mix against the reference or compare corresponding stems individually. Do not apply a master chain to every track.

FFmpeg processes the WAV at 48 kHz. LUFS is gated integrated loudness, LRA is loudness range, PLR is true peak minus integrated loudness. Bands use eighth-order crossovers relative to broadband RMS. Arrangement, vocals and distortion can all change these measurements. Recommendations are conservative heuristics. Recheck a bounce and compare at equal loudness.

Tests in this folder use python3 -m unittest test_match test_studio and node test-ui.cjs.
