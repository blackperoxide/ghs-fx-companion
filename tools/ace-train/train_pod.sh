#!/usr/bin/env bash
# Train a style add-on on a rented NVIDIA GPU (RunPod or similar), from the folder made by
# steps 1-9. Run INSIDE the pod, after the data folder has been copied to it:
#
#   bash train_pod.sh /workspace/ace-data dataset.json shawn-style
#
# Env overrides: ADAPTER=lora|lokr (default lora, the stable one), EPOCHS (60), SAVE_EVERY (10),
# MAX_HOURS (2.5: training stops there; checkpoints so far are kept), ACE_REF (git ref, main).
# Leaves <data>/addon-<name>.tar.gz to download. Then STOP AND DELETE THE POD and its volume:
# an idle pod or volume keeps billing.
set -euo pipefail

DATA=${1:?data folder}; JSON=${2:-dataset.json}; NAME=${3:-my-style}
ADAPTER=${ADAPTER:-lora}; EPOCHS=${EPOCHS:-60}; SAVE_EVERY=${SAVE_EVERY:-10}
MAX_HOURS=${MAX_HOURS:-2.5}; ACE_REF=${ACE_REF:-main}
WORK=${WORK:-/workspace}
DATA=$(cd "$DATA" && pwd)

[[ -f "$DATA/$JSON" ]] || { echo "Missing $DATA/$JSON (merge_captions.py --relative output)"; exit 1; }
[[ -d "$DATA/dataset" ]] || { echo "Missing $DATA/dataset"; exit 1; }
nvidia-smi --query-gpu=name,memory.total --format=csv,noheader || { echo "No NVIDIA GPU visible"; exit 1; }
df -h "$WORK" | tail -1

command -v uv >/dev/null || { curl -LsSf https://astral.sh/uv/install.sh | sh; export PATH="$HOME/.local/bin:$PATH"; }
cd "$WORK"
[[ -d ACE-Step-1.5 ]] || git clone --depth 1 --branch "$ACE_REF" https://github.com/ace-step/ACE-Step-1.5.git
cd ACE-Step-1.5
uv sync
[[ -d checkpoints/acestep-v15-turbo ]] || uv run acestep-download
SIDESTEP=(uv run --with 'rich>=13.0.0' --with 'textual>=0.47.0' python train.py fixed
          --checkpoint-dir ./checkpoints --model-variant turbo)

TENSORS="$DATA/tensors"
if [[ -z $(ls -A "$TENSORS" 2>/dev/null) ]]; then
  echo "== Preprocessing $(ls "$DATA/dataset"/*.wav | wc -l) clips"
  "${SIDESTEP[@]}" --preprocess --audio-dir "$DATA/dataset" --dataset-json "$DATA/$JSON" \
      --tensor-output "$TENSORS"
fi

OUT="$DATA/output/$NAME"
echo "== Training $ADAPTER for $EPOCHS epochs (stops after ${MAX_HOURS} h at most), checkpoint every $SAVE_EVERY"
start=$(date +%s)
set +e
timeout "${MAX_HOURS}h" "${SIDESTEP[@]}" --adapter-type "$ADAPTER" --dataset-dir "$TENSORS" \
    --output-dir "$OUT" --epochs "$EPOCHS" --save-every "$SAVE_EVERY"
status=$?
set -e
echo "== Training ended with status $status after $(( ($(date +%s) - start) / 60 )) min"
[[ $status -eq 124 ]] && echo "Stopped at the time limit; the newest checkpoint is in $OUT"

tar -czf "$DATA/addon-$NAME.tar.gz" -C "$DATA/output" "$NAME"
ls -lh "$DATA/addon-$NAME.tar.gz"
cat <<TXT

Download $DATA/addon-$NAME.tar.gz to the Mac (runpodctl send, or the pod's file browser),
unpack it into ~/Music/GHS/Studio/Style Add-ons, and pick it in ACE Studio.
Then STOP AND DELETE THIS POD AND ITS VOLUME so billing stops.
TXT
