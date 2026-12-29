# GHS Studio | Agent tone handoff

**Goal:** Let Shawn describe, sing, hum, or play a musical idea and have a studio agent turn that intention into a playable sound with his own installed instruments and effects. Not a genre preset picker. Preserve the idea and offer variations rather than replace it.

## What is implemented

A small dependency-free local Python adapter for the existing GHS FX Companion recipe importer in the `ghs-studio-full` branch. It reads a JUCE plugin scan cache, lists only plugin names/manufacturers/formats/instrument flags, and validates a studio agent's proposed sequence against that inventory. It writes a new `.ghsrecipe.json` only when requested. The existing importer can consume its ordered stages; intent metadata and tone-axis values are for agent reasoning, not plugin parameter settings. This is **not yet a live MCP tool or audio renderer**.

## Agent workflow

1. Ask Shawn for the sound or listen to his own original recording where available. Keep his melody, rhythm and dynamics intact. A text prompt alone can describe a tone but does not supply a melody.
2. Read the local scanned inventory. Do not invent plugin names or claim a plugin is installed from a purchase list. If the scanner cache is unavailable, stop and report it rather than run a full scan in an active DAW.
3. Write a structured intent like the example. Seven optional axes (0–10): drive, brightness, space, movement, punch, width, lofi. For audio, use effects only. For hum or MIDI, use one instrument first followed by effects. Start with 1–4 stages. Use exact scanned names and manufacturers as candidates.
4. Preview the validated recipe. If an audition is requested, save a new recipe and import it in an **empty scratch GHS Rack**. The current importer loads from slot 1 and can replace active slots. Never import over a working chain or project.
5. Use GHS Voice input for monophonic live hum-to-MIDI, manually routing it to the instrument slot. MIDI input can also be played from Jammy G if connected; audio input can be guitar or a recording. Confirm the instrument actually sounds. Keep the dry recording intact.
6. Audition and compare. Match perceived level conservatively before judging. Let Shawn keep, refine or discard the chain. Do not claim exact sound matching without audio playback. Save as a new preset, not over the original.

## Commands (Python 3)

Use the scanner's actual local KnownPlugins.xml path:

```sh
python3 ghs_tone_agent.py --scan /path/to/KnownPlugins.xml inventory
python3 ghs_tone_agent.py --scan /path/to/KnownPlugins.xml plan intent.json
python3 ghs_tone_agent.py --scan /path/to/KnownPlugins.xml plan intent.json --out new-sound.ghsrecipe.json
```

The sample below uses a **mock inventory**, not Shawn's real installed plugins. It proves validation only, not audio or plugin loading.

```sh
python3 ghs_tone_agent.py --scan examples/mock-scan.xml plan examples/intent.json
python3 -m unittest -v
```

## Next integration milestones

- On Mac: confirm the scan cache and recipe import into an empty Rack; verify one audible note from a hummed phrase.
- Fix Flip preview routing so sample audition can optionally pass through the Rack. Verify no double playback, clipping, or monitoring feedback.
- Implement local, permission-bounded Studio Relay tools for inventory, plan, audition, keep and restore. Require an explicitly chosen scratch instance; do not extend the unauthenticated phone remote or open network ports.
- Support exact plugin parameter identifiers and verified ranges discovered from hosted plugins. Produce dry/wet level-matched A/B auditions and retain the routing, preset state and intent that generated the sound.
- Expand to phrase and multi-layer arrangements in cooperation with GHS Studio and Riff House. Treat each layer separately; don't force a genre label.

**Limitations:** The current GHS recipe importer chooses plugins, not their parameter settings, and this adapter does not change that. Voice pitch/MIDI tracking and live loading are not verified on Shawn's Mac. Plugin formats with identical names may resolve to the first scanned match. This kit does not send audio or inventory off-device, access accounts, modify DAW projects or open network ports.
