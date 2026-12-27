#!/usr/bin/env bash
# Train a style add-on on a rented NVIDIA GPU (RunPod or similar), from the folder made by
# steps 1-9. Run INSIDE the pod, after the data folder has been copied to it:
#
#   bash train_pod.sh /workspace/ace-data dataset.json shawn-style
#
# Env overrides: ADAPTER=lora|lokr (default lora, the stable one), EPOCHS (60), SAVE_EVERY (10),
# MAX_HOURS (2.5: training stops there; checkpoints so far are kept), ACE_REF (git ref, main).
# HARD_HOURS (5: the pod is stopped by itself then, whatever is happening), LABEL_MINUTES (90),
# DRY=1 (caption 3 clips, train 1 epoch on them, to prove it works before paying for the rest).
# If <data>/dataset.json has no ACE-Step captions yet, they are made here first (label_pod.py).
# Leaves <data>/addon-<name>.tar.gz to download. Then STOP AND DELETE THE POD and its volume:
# an idle pod or volume keeps billing.
set -euo pipefail

DATA=${1:?data folder}; JSON=${2:-dataset.json}; NAME=${3:-my-style}
ADAPTER=${ADAPTER:-lora}; EPOCHS=${EPOCHS:-60}; SAVE_EVERY=${SAVE_EVERY:-10}
MAX_HOURS=${MAX_HOURS:-2.5}; ACE_REF=${ACE_REF:-main}
WORK=${WORK:-/workspace}
HARD_HOURS=${HARD_HOURS:-5}; LABEL_MINUTES=${LABEL_MINUTES:-90}; DRY=${DRY:-0}
HERE=$(cd "$(dirname "$0")" && pwd)
DATA=$(cd "$DATA" && pwd)

[[ -f "$DATA/$JSON" ]] || { echo "Missing $DATA/$JSON (merge_captions.py --relative output)"; exit 1; }
[[ -d "$DATA/dataset" ]] || { echo "Missing $DATA/dataset"; exit 1; }
nvidia-smi --query-gpu=name,memory.total --format=csv,noheader || { echo "No NVIDIA GPU visible"; exit 1; }
df -h "$WORK" | tail -1

# RunPod gives its variables to the container's first process, not to SSH sessions.
: "${RUNPOD_POD_ID:=$(tr '\0' '\n' < /proc/1/environ 2>/dev/null | sed -n 's/^RUNPOD_POD_ID=//p')}"

# Money guard: stop this pod after HARD_HOURS even if this script, SSH or the Mac has died.
if [[ -n "${RUNPOD_POD_ID:-}" && ! -f /tmp/ghs-guard ]]; then
  touch /tmp/ghs-guard
  nohup sh -c "sleep $(awk "BEGIN{print int($HARD_HOURS*3600)}"); runpodctl stop pod $RUNPOD_POD_ID || runpodctl pod stop $RUNPOD_POD_ID" >/tmp/ghs-guard.log 2>&1 &
  command -v runpodctl >/dev/null && echo "== Money guard on: pod stops after $HARD_HOURS h" || echo "== WARNING: no runpodctl here, the pod can NOT stop itself"
fi

command -v uv >/dev/null || { curl -LsSf https://astral.sh/uv/install.sh | sh; export PATH="$HOME/.local/bin:$PATH"; }
# The trainer reads audio through FFmpeg's shared libraries, which a bare pod image lacks.
command -v ffmpeg >/dev/null || { apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq ffmpeg >/dev/null; }
cd "$WORK"
[[ -d ACE-Step-1.5 ]] || git clone --depth 1 --branch "$ACE_REF" https://github.com/ace-step/ACE-Step-1.5.git
cd ACE-Step-1.5
# --frozen: without it uv re-reads a Windows-only wheel from GitHub and can hang for good.
# flash-attn is optional (PyTorch's own attention is used instead) and slow to fetch.
# The environment lives on the pod's local disk: /workspace is network storage.
export UV_PROJECT_ENVIRONMENT=${UV_PROJECT_ENVIRONMENT:-/root/ace-venv} UV_HTTP_TIMEOUT=60
uv sync --frozen --no-install-package flash-attn
RUN=(uv run --no-sync)
git rev-parse HEAD > "$DATA/ace-step-commit.txt"
[[ -d checkpoints/acestep-v15-turbo ]] || "${RUN[@]}" acestep-download
SIDESTEP=(uv run --no-sync --with 'rich>=13.0.0' --with 'textual>=0.47.0' python train.py --plain --yes fixed
          --checkpoint-dir ./checkpoints --model-variant turbo)

AUDIO="$DATA/dataset"; TAG=""
if [[ $DRY == 1 ]]; then
  TAG="-dry"; EPOCHS=1; SAVE_EVERY=1; AUDIO="$DATA/dataset-dry"; mkdir -p "$AUDIO"
  python3 - "$DATA" "$JSON" <<'PY'
import json, os, shutil, sys
d, j = sys.argv[1:]
js = json.load(open(f"{d}/{j}")); by = {}
for s in js["samples"]: by.setdefault(s["filename"].split(" - ")[0], s)
js["samples"] = [by[k] for k in ("song", "memo", "guitar") if k in by]
json.dump(js, open(f"{d}/dry-{j}", "w"))
for s in js["samples"]:
    t = f"{d}/dataset-dry/{s['filename']}"
    if not os.path.exists(t): shutil.copy(f"{d}/dataset/{s['filename']}", t)
PY
  JSON="dry-$JSON"
fi

if [[ ! -f "$DATA/captioned$TAG.json" ]]; then
  echo "== Captioning (at most $LABEL_MINUTES min)"
  "${RUN[@]}" python "$HERE/label_pod.py" --json "$DATA/$JSON" --audio "$AUDIO" --out "$DATA/labeled$TAG.json" --max-minutes "$LABEL_MINUTES"
  python3 "$HERE/apply_captions.py" --json "$DATA/$JSON" --labeled "$DATA/labeled$TAG.json" \
      --voice "$DATA/voice-profile.txt" --out "$DATA/captioned$TAG.json"
fi
JSON="captioned$TAG.json"

# The trainer refuses any folder outside its own, so tensors and results live inside it.
RUNS="$PWD/ghs-runs"; TENSORS="$RUNS/tensors$TAG"; mkdir -p "$RUNS/output"
if [[ -z $(ls -A "$TENSORS" 2>/dev/null) ]]; then
  echo "== Preprocessing $(ls "$AUDIO" | wc -l) clips"
  # --dataset-dir and --output-dir are unused here, but the command insists on them.
  "${SIDESTEP[@]}" --preprocess --audio-dir "$AUDIO" --dataset-json "$DATA/$JSON" \
      --tensor-output "$TENSORS" --dataset-dir "$TENSORS" --output-dir "$RUNS/output/$NAME$TAG"
fi

NAME="$NAME$TAG"; OUT="$RUNS/output/$NAME"
echo "== Training $ADAPTER for $EPOCHS epochs (stops after ${MAX_HOURS} h at most), checkpoint every $SAVE_EVERY"
start=$(date +%s)
set +e
timeout "${MAX_HOURS}h" "${SIDESTEP[@]}" --adapter-type "$ADAPTER" --dataset-dir "$TENSORS" \
    --output-dir "$OUT" --epochs "$EPOCHS" --save-every "$SAVE_EVERY"
status=$?
set -e
echo "== Training ended with status $status after $(( ($(date +%s) - start) / 60 )) min"
[[ $status -eq 124 ]] && echo "Stopped at the time limit; the newest checkpoint is in $OUT"

[[ $status -eq 0 || $status -eq 124 ]] || exit "$status"
# The trainer can fail and still report success, so look for the actual weights.
[[ -n $(find "$OUT" -name '*.safetensors' -size +0 2>/dev/null | head -1) ]] || { echo "== FAILED: no trained weights in $OUT"; exit 1; }
# training_state is only for resuming and doubles the download.
tar --exclude='training_state*' -czf "$DATA/addon-$NAME.tar.gz" -C "$RUNS/output" "$NAME"
ls -lh "$DATA/addon-$NAME.tar.gz"
cat <<TXT

Download $DATA/addon-$NAME.tar.gz to the Mac (runpodctl send, or the pod's file browser),
unpack it into ~/Music/GHS/Studio/Style Add-ons, and pick it in ACE Studio.
Then STOP AND DELETE THIS POD AND ITS VOLUME so billing stops.
TXT
