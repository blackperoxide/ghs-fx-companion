# Vendored: SonyResearch/diffvox

Source: https://github.com/SonyResearch/diffvox
Pinned commit: `97ae464c758346a2b1474f533639135b114c0ce4` (2025-10-28)
License: MIT, Copyright (c) 2025 Chin-Yun Yu (see `LICENSE` in this folder).

Used by `tools/vocal_chain_suggest.py` to fit DiffVox's own effects chain
(6-band parametric EQ, compressor/expander, ping-pong delay, FDN reverb,
panner, send) to the gap between a dry vocal take and a reference recording.

## What's vendored here (and why)

Only the subset `main.run()` and the config actually need:

- `main.py` - the `run()` function that does the fitting (we call it directly,
  not DiffVox's own `@hydra.main` CLI entrypoint).
- `modules/` - the effects chain itself (`fx.py`), the shared parametrization
  helpers (`utils.py`), and their dependencies.
- `data/internal.py`, `data/medley_db.py` - `find_time_offset` (FFT
  cross-correlation alignment) and the loudness-normalization pattern we
  mirror in our own loader.
- `loss/` - the loss function `main.run()` instantiates.
- `cfg/config.yaml` - the exact model topology, optimizer, and loss config.
  This file already embeds the full effects-chain definition inline (no
  `presets/` indirection needed).

## What's deliberately NOT vendored

- Notebooks (`visualisation.ipynb`, `mushra.ipynb`) - not code we run.
- `eval_data/`, `scripts/`, `ito.py`, `st_ito/`, `ltng/` - DiffVox's own
  training/evaluation/style-transfer harnesses; our tool calls `main.run()`
  directly instead.
- `reg-ckpts/` - the pretrained regression-CNN checkpoints (git-lfs pointers
  only, not the actual weights). Not used by our reference-match path. If
  `tools/vocal_chain_suggest.py`'s optimization turns out impractically slow
  on CPU, this is the named fallback (one forward pass instead of an
  optimization loop) - see that script's docstring.
- `presets/` - alternate configs (e.g. a real-time Numba version); not needed
  since `cfg/config.yaml` is already self-contained for our use.

## Updating the pin

Re-clone `SonyResearch/diffvox` at the new commit, diff `modules/fx.py` and
`cfg/config.yaml` against this folder's copies before replacing them -
`tools/vocal_chain_suggest.py`'s parameter-extraction code assumes the exact
module topology and parameter names those two files currently declare.
