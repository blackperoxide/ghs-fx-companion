#!/usr/bin/env python3
"""Synthetic end-to-end test for vocal_chain_suggest.py (no real vocal needed).

Builds a short synthetic "dry" mono take and a "reference" stereo clip that's
the same tone shifted a few milliseconds and run through a simple low-pass +
gain (standing in for "what a vocal chain might do"), then runs the real tool
with a tiny --epochs count (this only checks the pipeline runs end-to-end and
writes a well-formed result - it cannot check that the fitted values sound
like anything, which needs a real PyTorch run on real vocal audio; see the
"Honesty" section in vocal_chain_suggest.py's own docstring).

Requires the same deps as vocal_chain_suggest.py itself (torch, torchaudio,
etc.) to actually run - this is a correctness check for the tool, not a
dependency-free test.
"""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
import soundfile as sf

SR = 44100
DUR = 3.0
here = Path(__file__).resolve().parent
tmp = Path(tempfile.mkdtemp())

t = np.arange(int(DUR * SR)) / SR
# A vowel-ish tone: a fundamental plus a couple of harmonics, amplitude-modulated
# a little so it isn't pure silence-adjacent in the quiet tails.
fundamental = 180.0
dry_mono = (
    0.6 * np.sin(2 * np.pi * fundamental * t)
    + 0.25 * np.sin(2 * np.pi * fundamental * 2 * t)
    + 0.1 * np.sin(2 * np.pi * fundamental * 3 * t)
) * (0.6 + 0.4 * np.sin(2 * np.pi * 0.5 * t))

shift_samples = 220  # ~5 ms - the tool must find and undo this
shifted = np.roll(dry_mono, shift_samples)

# Stand-in "processed" reference: a touch darker (simple one-pole low-pass)
# and quieter, duplicated to stereo with a tiny channel gain difference.
alpha = 0.2
darker = np.zeros_like(shifted)
state = 0.0
for i, s in enumerate(shifted):
    state = state + alpha * (s - state)
    darker[i] = state
reference = np.stack([darker * 0.5, darker * 0.47], axis=-1)

dry_path = tmp / "dry_take.wav"
ref_path = tmp / "reference_vocal.wav"
out_path = tmp / "vocal_chain.json"
sf.write(dry_path, dry_mono.astype(np.float32), SR)
sf.write(ref_path, reference.astype(np.float32), SR)

cmd = [
    sys.executable,
    str(here / "vocal_chain_suggest.py"),
    "--dry", str(dry_path),
    "--reference", str(ref_path),
    "--out", str(out_path),
    "--epochs", "5",
    "--cpu",
]
r = subprocess.run(cmd, capture_output=True, text=True)
print(r.stdout[-2000:])
print(r.stderr[-2000:])

fails = []


def check(ok, msg):
    print(("PASS " if ok else "FAIL ") + msg)
    ok or fails.append(msg)


check(r.returncode == 0, "tool exits 0")
check(out_path.is_file(), "wrote an output JSON")

if out_path.is_file():
    result = json.loads(out_path.read_text())
    check(result.get("schema") == "vocal-chain-suggestion-v1", "schema field correct")
    check(result.get("source") == "diffvox-ito", "source field correct")
    check(bool(result.get("diffvoxCommit")), "diffvoxCommit recorded")
    check(result.get("dryFile", "").endswith("dry_take.wav"), "dryFile path recorded")
    check(result.get("referenceFile", "").endswith("reference_vocal.wav"), "referenceFile path recorded")

    eq = result.get("eq", {})
    for band in ("peak1", "peak2", "lowShelf", "highShelf", "lowPass", "highPass"):
        check(band in eq and "freqHz" in eq[band], f"eq.{band}.freqHz present")
    check("gainDb" in eq.get("peak1", {}), "eq.peak1.gainDb present")
    check("q" in eq.get("peak1", {}), "eq.peak1.q present")

    comp = result.get("compressor", {})
    for key in ("ratio", "thresholdDb", "attackMs", "releaseMs", "makeupDb", "expanderRatio", "expanderThresholdDb"):
        check(key in comp, f"compressor.{key} present")
    check(comp.get("attackMs", -1) > 0, f"compressor.attackMs is a positive ms value (got {comp.get('attackMs')})")

    delay = result.get("delay", {})
    for key in ("timeMs", "feedback", "gain", "panSpreadDegrees"):
        check(key in delay, f"delay.{key} present")
    check(100.0 <= delay.get("timeMs", -1) <= 1000.0, f"delay.timeMs within DiffVox's own 100-1000ms range (got {delay.get('timeMs')})")

    reverb = result.get("reverb", {})
    check("decaySeconds" in reverb, "reverb.decaySeconds present (may be null)")

    check("degrees" in result.get("pan", {}), "pan.degrees present")
    check("delayToReverbLevel" in result.get("send", {}), "send.delayToReverbLevel present")

print("\n%d failed" % len(fails))
sys.exit(1 if fails else 0)
