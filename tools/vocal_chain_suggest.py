#!/usr/bin/env python3
# /// script
# requires-python = ">=3.9"
# dependencies = [
#   "torch",
#   "torchaudio",
#   "torchlpc",
#   "torchcomp",
#   "torch_fftconv",
#   "torchlibrosa",
#   "auraloss",
#   "hydra-core",
#   "omegaconf",
#   "pyloudnorm",
#   "numpy",
#   "scipy",
# ]
# ///
"""
vocal_chain_suggest.py - fits a real EQ/compressor/delay/reverb chain to close
the gap between your dry vocal take and a reference vocal (e.g. a vocal stem
pulled from a Suno multitrack export), using Sony's DiffVox, vendored at
tools/vendor/diffvox/ (pinned commit 97ae464c758346a2b1474f533639135b114c0ce4,
MIT licensed - see tools/vendor/diffvox/VENDORED.md).

    pip install torch torchaudio torchlpc torchcomp torch_fftconv \
        torchlibrosa auraloss hydra-core omegaconf pyloudnorm numpy scipy

Usage:
    python3 tools/vocal_chain_suggest.py --dry take.wav --reference suno_vocal_stem.wav \
        --out vocal_chain.json [--epochs 2000] [--lr 0.01] [--cpu]

Then in GHS FX Companion's Rack tab, click "Vocal Chain..." and pick the JSON
this writes.

What this does, grounded directly in the vendored DiffVox source (not
invented - see VENDORED.md for exactly which files and why):

  1. Loads both files. The dry take is mono-summed (DiffVox's own stereo-
     broadcast hook in modules/fx.py expects a single input channel); the
     reference keeps however many channels it has, matching DiffVox's own
     medley_vocal()/internal_vocal() loaders (data/medley_db.py, data/internal.py).
  2. Time-aligns the dry take to the reference using DiffVox's own
     data.internal.find_time_offset (FFT cross-correlation) - reused
     directly, not reimplemented. Your own take and a Suno stem will never be
     sample-aligned on their own.
  3. Loudness-normalizes both to -18 LUFS (DiffVox's own default) via
     pyloudnorm, same as DiffVox's own loaders.
  4. Chunks into overlapping windows per cfg/config.yaml's own
     chunk_duration/chunk_overlap (12s/5s default), dropping near-silent
     chunks below -60dB - exactly what main.py's own train() does.
  5. Calls DiffVox's own main.run(x, y, sr, overlap_size, cfg) directly (the
     plain function, not its @hydra.main CLI entrypoint, to avoid fighting
     its dataset-iterator coupling) to fit the chain: a 6-band parametric EQ,
     a compressor/expander, a ping-pong delay, an FDN reverb, a panner, and a
     delay-to-reverb send.
  6. Bakes every learned parameter to its real-world value via DiffVox's own
     modules.utils.remove_fx_parametrisation (the normal pre-save step its
     own train() already does - no sigmoid/exp math is reimplemented here),
     then reads each submodule's own named parameters directly.
  7. Writes a flat, named-value JSON (schema in the README section below) -
     not DiffVox's raw logits.

What this does NOT do: zero-reference suggestion. DiffVox's whole design
needs a reference/processed example to fit against; there is no "just
analyze one vocal, no reference" mode here, by design (see the project plan).

Honesty, not yet verified by anyone who's actually run this:
  - Wall-clock time for --epochs 2000 on CPU is unknown. DiffVox's own README
    says its evaluation "assumes a GPU is available" unless --cpu is passed.
    If this is impractically slow, DiffVox's pretrained regression CNN
    (tools/vendor diffvox's un-vendored reg-ckpts/, needs git-lfs) is the
    named fallback - a single forward pass instead of an optimization loop -
    not a redesign of this script.
  - The exact real-world numbers this produces on real vocal audio have never
    been checked against what they actually sound like.
"""

import argparse
import importlib.util
import json
import sys
from datetime import datetime, timezone
from pathlib import Path

DIFFVOX_DIR = Path(__file__).resolve().parent / "vendor" / "diffvox"
DIFFVOX_COMMIT = "97ae464c758346a2b1474f533639135b114c0ce4"


def need(*mods: str) -> None:
    missing = [m for m in mods if importlib.util.find_spec(m) is None]
    if missing:
        print("vocal_chain_suggest.py: missing Python package(s): " + ", ".join(missing), file=sys.stderr)
        print(
            "    pip install torch torchaudio torchlpc torchcomp torch_fftconv "
            "torchlibrosa auraloss hydra-core omegaconf pyloudnorm numpy scipy",
            file=sys.stderr,
        )
        sys.exit(1)


def extract_chain(fx, sr: int) -> dict:
    """Reads DiffVox's fixed 8-module chain by position, after
    remove_fx_parametrisation has baked every learned tensor to its
    real-world value. Not generic - this assumes the exact module order
    tools/vendor/diffvox/cfg/config.yaml declares: Peak, Peak, LowShelf,
    HighShelf, LowPass, HighPass, CompressorExpander,
    SendFXsAndSum[SurrogateDelay, FDN]. If the vendored config is ever
    updated, re-check this against it (see VENDORED.md)."""
    import torch
    from torchcomp import coef2ms

    peak1, peak2, low_shelf, high_shelf, low_pass, high_pass, comp, send = list(fx.children())
    delay, fdn = send.effects[0], send.effects[1]

    def pan_degrees(panning_module) -> float:
        return panning_module.params.pan.item() * 200.0 - 100.0

    # The FDN has no learned scalar "size"/"decay" - its delay lines are a
    # fixed buffer (trainable_delay=False); only the per-band decay (gamma),
    # mixing matrix (U), and input/output vectors (b/c) are learned. So we
    # render the FDN's own impulse response (feed it a unit impulse exactly
    # ir_length samples long, since its forward() is a causal conv expecting
    # that much input to trace out its full kernel) and measure T60 from
    # that, rather than inventing a field DiffVox's model doesn't have.
    with torch.no_grad():
        ir_length = fdn.ir_length
        impulse = torch.zeros(1, 1, ir_length)
        impulse[..., 0] = 1.0
        h = fdn(impulse)[0]  # (channels, ir_length)
        energy = h.pow(2).cumsum(-1)
        total = energy[..., -1:].clamp_min(1e-12)
        remaining_db = 10 * torch.log10((total - energy).clamp_min(1e-12) / total)
        crossed = remaining_db <= -60.0
        decay_seconds = None
        if bool(crossed.any()):
            # first sample per channel that's dropped 60dB, averaged across channels
            first_cross = crossed.float().argmax(dim=-1).float()
            valid = crossed.any(dim=-1)
            if bool(valid.any()):
                decay_seconds = round((first_cross[valid].mean() / sr).item(), 3)

    return {
        "eq": {
            "peak1": {"freqHz": round(peak1.params.freq.item(), 1), "gainDb": round(peak1.params.gain.item(), 2), "q": round(peak1.params.Q.item(), 3)},
            "peak2": {"freqHz": round(peak2.params.freq.item(), 1), "gainDb": round(peak2.params.gain.item(), 2), "q": round(peak2.params.Q.item(), 3)},
            "lowShelf": {"freqHz": round(low_shelf.params.freq.item(), 1), "gainDb": round(low_shelf.params.gain.item(), 2)},
            "highShelf": {"freqHz": round(high_shelf.params.freq.item(), 1), "gainDb": round(high_shelf.params.gain.item(), 2)},
            "lowPass": {"freqHz": round(low_pass.params.freq.item(), 1), "q": round(low_pass.params.Q.item(), 3)},
            "highPass": {"freqHz": round(high_pass.params.freq.item(), 1), "q": round(high_pass.params.Q.item(), 3)},
        },
        "compressor": {
            "ratio": round(comp.params.cmp_ratio.item(), 3),
            "thresholdDb": round(comp.params.cmp_th.item(), 2),
            "attackMs": round(coef2ms(comp.params.at, comp.sr).item(), 2),
            "releaseMs": round(coef2ms(comp.params.rt, comp.sr).item(), 2),
            "makeupDb": round(comp.params.make_up.item(), 2),
            "expanderRatio": round(comp.params.exp_ratio.item(), 3),
            "expanderThresholdDb": round(comp.params.exp_th.item(), 2),
        },
        "delay": {
            "timeMs": round(delay.params.delay.item(), 1),
            "feedback": round(delay.params.feedback.item(), 3),
            "gain": round(delay.params.gain.item(), 3),
            "panSpreadDegrees": round(abs(pan_degrees(delay.odd_pan) - pan_degrees(delay.even_pan)), 1),
        },
        "reverb": {
            "decaySeconds": decay_seconds,
            "note": "DiffVox's FDN has no single 'size' parameter (fixed delay lines; learned per-band decay only).",
        },
        "pan": {
            "degrees": round(pan_degrees(send.pan), 1) if hasattr(send, "pan") else 0.0,
        },
        "send": {
            "delayToReverbLevel": round(send.params.sends_0.item(), 3) if hasattr(send.params, "sends_0") else None,
            "note": "DiffVox's own delay-to-reverb cross-send gain, not a conventional vocal-bus send.",
        },
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dry", required=True, type=Path, help="your dry/live vocal take")
    ap.add_argument("--reference", required=True, type=Path, help="the reference vocal to match (e.g. a Suno vocal stem)")
    ap.add_argument("--out", required=True, type=Path, help="where to write the suggestion JSON")
    ap.add_argument("--epochs", type=int, default=2000, help="optimization steps (DiffVox's own cfg/config.yaml default)")
    ap.add_argument("--lr", type=float, default=0.01, help="optimizer learning rate (DiffVox's own default)")
    ap.add_argument("--cpu", action="store_true", help="force CPU even if CUDA is available")
    args = ap.parse_args()

    need("torch", "torchaudio", "torchcomp", "pyloudnorm", "hydra", "omegaconf")

    if not (DIFFVOX_DIR / "main.py").exists():
        print(f"vocal_chain_suggest.py: vendored DiffVox not found at {DIFFVOX_DIR}", file=sys.stderr)
        print(f"  Expected main.py there (pinned commit {DIFFVOX_COMMIT}) - see tools/vendor/diffvox/VENDORED.md.", file=sys.stderr)
        return 1
    if not args.dry.exists():
        print(f"vocal_chain_suggest.py: dry take not found: {args.dry}", file=sys.stderr)
        return 1
    if not args.reference.exists():
        print(f"vocal_chain_suggest.py: reference not found: {args.reference}", file=sys.stderr)
        return 1

    sys.path.insert(0, str(DIFFVOX_DIR))

    import torch
    import torch.nn.functional as F
    import torchaudio
    import pyloudnorm as pyln
    from omegaconf import OmegaConf
    from torchcomp import amp2db

    from data.internal import find_time_offset
    import main as diffvox_main
    from modules.utils import remove_fx_parametrisation

    device = "cpu" if (args.cpu or not torch.cuda.is_available()) else "cuda"

    dry_path, ref_path = args.dry.resolve(), args.reference.resolve()
    print(f"Loading {dry_path.name} (dry) and {ref_path.name} (reference)...")
    dry, sr_dry = torchaudio.load(str(dry_path))
    ref, sr_ref = torchaudio.load(str(ref_path))
    if sr_dry != sr_ref:
        print(f"vocal_chain_suggest.py: sample rates differ ({sr_dry} vs {sr_ref}) - resampling the dry take to match.", file=sys.stderr)
        dry = torchaudio.functional.resample(dry, sr_dry, sr_ref)
    sr = sr_ref

    # Trim to the shorter of the two, align the dry take to the reference -
    # same FFT cross-correlation DiffVox uses internally for its own pairs.
    n = min(dry.shape[-1], ref.shape[-1])
    dry, ref = dry[..., :n], ref[..., :n]
    shift = int(find_time_offset(dry.mean(0), ref.mean(0)).item())
    dry = torch.roll(dry, shifts=shift, dims=-1)
    print(f"Aligned: shifted the dry take by {shift} samples ({shift / sr * 1000:.1f} ms).")

    # Mono-sum the dry take - the model's own stereo-broadcast hook expects a
    # single input channel; the reference stays however many channels it has.
    dry = dry.mean(0, keepdim=True)

    lufs = -18.0
    meter = pyln.Meter(sr)

    def normalise(x: "torch.Tensor") -> "torch.Tensor":
        arr = x.numpy().T
        loud = meter.integrated_loudness(arr)
        return torch.from_numpy(pyln.normalize.loudness(arr, loud, lufs).T).float()

    dry, ref = normalise(dry), normalise(ref)

    cfg = OmegaConf.load(str(DIFFVOX_DIR / "cfg" / "config.yaml"))
    cfg.sr = sr
    cfg.device = device
    cfg.epochs = args.epochs
    cfg.optimiser.lr = args.lr

    chunk_size = int(sr * cfg.chunk_duration)
    overlap_size = int(sr * cfg.chunk_overlap)
    hop = chunk_size - overlap_size
    if dry.shape[-1] < chunk_size:
        pad = chunk_size - dry.shape[-1]
        dry = F.pad(dry, (0, pad))
        ref = F.pad(ref, (0, pad))

    x = dry.unfold(-1, chunk_size, hop).transpose(0, 1)
    y = ref.unfold(-1, chunk_size, hop).transpose(0, 1)

    # Drop near-silent chunks, exactly as main.py's own train() does.
    energies = amp2db(y[..., overlap_size:].abs().amax((1, 2)))
    mask = energies > -60
    if bool(mask.any()):
        x, y = x[mask], y[mask]
    print(f"{x.size(0)} chunk(s) after silence filtering.")
    if x.size(0) == 0:
        print("vocal_chain_suggest.py: every chunk was below -60dB in the reference - nothing to fit.", file=sys.stderr)
        return 1

    print(f"Fitting DiffVox's chain for {cfg.epochs} step(s) on {device}...")
    losses, fx, _state_dict, terminated = diffvox_main.run(x, y, sr, overlap_size, cfg)
    if terminated is not None:
        print(f"vocal_chain_suggest.py: optimization stopped early: {terminated}", file=sys.stderr)

    fx = fx.cpu()
    remove_fx_parametrisation(fx)

    result = extract_chain(fx, sr)
    result.update(
        {
            "schema": "vocal-chain-suggestion-v1",
            "source": "diffvox-ito",
            "diffvoxCommit": DIFFVOX_COMMIT,
            "generatedAt": datetime.now(timezone.utc).isoformat(timespec="seconds"),
            "dryFile": str(dry_path),
            "referenceFile": str(ref_path),
            "epochs": cfg.epochs,
            "finalLoss": losses[-1] if losses else None,
        }
    )

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(result, indent=2))
    print(f"Wrote {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
