# ACE-Step style add-on: training pipeline

Turns your own recordings (finished songs, phone memos, raw amp/guitar and vocal takes) into a
LoRA/LoKr "style add-on" for ACE-Step, so ACE Studio (`tools/ace-studio`) can render ideas in your
voice and tone. Everything runs on the Mac except the optional training run on a rented GPU.
Nothing is deleted at any step: clips that are dropped are *moved* into `_rejected`,
`_held-ai` or `_extra-stems` inside the data folder.

| Step | Script | Runs on | What it does |
|---|---|---|---|
| 1 | `pick_files.py`, `pick_stems.py` | Mac | Choose songs (from your `songs.txt`), memos, amp takes; best vocal + amped guitar per project |
| 2 | `prepare.py` | Mac | Copy (iCloud originals untouched), decode to 48 kHz WAV, split at 240 s |
| 3 | `flag_ai.py --move` | Mac | Hold back anything tagged by Suno/Udio/etc. (Suno's terms forbid training on its outputs) |
| 4 | `clean.py` | Mac | Drop near-silent clips and exact duplicates, cap parts per long session |
| 5 | `rebalance.py` | Mac | Keep raw stems from outnumbering songs and memos (default guitar 60, vocal 40) |
| 6 | `transcribe.py` | Mac (Apple GPU) | Whisper lyrics, hallucinations filtered, `[Instrumental]` otherwise |
| 7 | `analyze.py` | Mac | Measured tempo and key per clip |
| 8 | ACE-Step API | Mac | ACE-Step's own auto-captions (how each clip sounds) |
| 9 | `merge_captions.py` | Mac | Final JSON: source tag + ACE caption + your voice description + lyrics + tempo/key |
| 10 | Side-Step / `train_pod.sh` | Mac or rented GPU | Preprocess and train |
| 11 | ACE Studio | Mac | Unpack into `~/Music/GHS/Studio/Style Add-ons`, pick it per take |

## Setup (once, on the Mac)

Keep the tools and caches on an external drive if the internal one is tight:

```bash
export DATA=~/ace-data                      # or a folder on the external drive
python3 -m venv ~/ace-tools && source ~/ace-tools/bin/activate
pip install numpy soundfile librosa av mlx-whisper
```

Long steps: start them with `python3 bg.py <logfile> <command...>` so they keep running if the
Terminal or a remote session closes, and run the heavy ones **one at a time**. Whisper, the
ACE-Step server with its language model, and Logic together can exhaust 32 GB, especially with a
nearly full internal drive (swap has nowhere to go).

## Steps

```bash
# 1. choose
python3 pick_files.py --root "$HOME/Library/Mobile Documents/com~apple~CloudDocs" \
    --songs songs.txt --exclude exclude.txt --out "$DATA/manifest.tsv"
python3 pick_stems.py --root "/Volumes/Extreme SSD" --out "$DATA/manifest-stems.tsv"
# 2. prepare (re-run after any interruption; finished files are skipped)
python3 prepare.py --data "$DATA" --manifest manifest.tsv
python3 prepare.py --data "$DATA" --manifest manifest-stems.tsv --root "/Volumes/Extreme SSD"
# 3-5. curate
python3 flag_ai.py --data "$DATA"            # look at the report, then:
python3 flag_ai.py --data "$DATA" --move
python3 clean.py --data "$DATA"
python3 rebalance.py --data "$DATA" --cap guitar=60 --cap vocal=40
# 6-7. lyrics, tempo, key
python3 bg.py "$DATA/transcribe.log" python3 transcribe.py --data "$DATA"
python3 analyze.py --data "$DATA"
```

Check the lyrics of finished songs by hand before step 9; they teach the add-on the most.

### 8. ACE-Step auto-captions

ACE-Step's API only reads folders inside its own install, so link the dataset there and start the
server (`Start ACE-Step API.command`). Load the model with its language model, then label:

```bash
ln -s "$DATA/dataset" "<ACE-Step-1.5>/datasets/my-style"
curl -X POST localhost:8001/v1/init -H 'Content-Type: application/json' \
  -d '{"init_llm":true,"lm_model_path":"acestep-5Hz-lm-1.7B"}'
curl -X POST localhost:8001/v1/dataset/scan -H 'Content-Type: application/json' \
  -d '{"audio_dir":"datasets/my-style","dataset_name":"my-style","all_instrumental":false}'
curl -X POST localhost:8001/v1/dataset/auto_label_async -H 'Content-Type: application/json' \
  -d '{"skip_metas":true,"save_path":"datasets/my-style.labeled.json"}'
curl localhost:8001/v1/dataset/auto_label_status      # until done
```

`skip_metas` keeps the measured tempo and key from step 7. Stop the server afterwards to free memory.

### 9. Final training JSON

```bash
python3 merge_captions.py --data "$DATA" --labeled "<ACE-Step-1.5>/datasets/my-style.labeled.json" \
    --voice voice-profile.txt --out "$DATA/dataset.json" --relative
```

`voice-profile.txt` is one line describing your voice (see `voice-profile.example.txt`). Without
`--labeled`, captions are the source tags plus your voice line only.

### 10a. Train on the Mac (free, slow, experimental on Apple GPUs)

```bash
cd <ACE-Step-1.5>
uv run --with 'rich>=13.0.0' --with 'textual>=0.47.0' python train.py fixed \
  --checkpoint-dir ./checkpoints --model-variant turbo --preprocess \
  --audio-dir "$DATA/dataset" --dataset-json "$DATA/dataset.json" --tensor-output "$DATA/tensors" \
  --device mps --precision fp16 --num-workers 0
uv run --with 'rich>=13.0.0' --with 'textual>=0.47.0' python train.py fixed \
  --checkpoint-dir ./checkpoints --model-variant turbo --dataset-dir "$DATA/tensors" \
  --output-dir "$DATA/output/my-style" --epochs 60 --save-every 10 \
  --device mps --precision fp16 --num-workers 0 --gradient-checkpointing --offload-encoder
```

Time one epoch first. If it is hours, rent a GPU instead.

### 10b. Train on a rented GPU (captions included, so step 8 can be skipped)

Labelling on a 32 GB Mac crashed it twice; the pod does it instead. Build the JSON without
`--labeled` (step 9), then:

```bash
python3 pack.py --data "$DATA/dataset" --json "$DATA/dataset.json" --voice voice-profile.txt --out "$DATA/pack"
```

Copy `pack` to the pod as `/workspace/ace-data`, prove it on three clips, then run it all:

```bash
DRY=1 bash /workspace/ace-data/train_pod.sh /workspace/ace-data dataset.json my-style
nohup bash /workspace/ace-data/train_pod.sh /workspace/ace-data dataset.json my-style > /workspace/train.log 2>&1 &
```

24 GB (RTX 4090) should be enough. The script stops the pod by itself after `HARD_HOURS` (5).
Prefer Secure Cloud for unreleased recordings: Community machines belong to private hosts.
Download `addon-my-style.tar.gz`, then **delete the pod**: a stopped pod's disk still bills.

### 11. Use it

Unpack into `~/Music/GHS/Studio/Style Add-ons`, open ACE Studio, choose it under *Style add-on*.
Start around 80% strength and lower it if takes copy your recordings too literally. Compare
against your real songs by ear before training a second round.

## Verified

`python3 -B -m unittest test_ace_train` (16 checks, synthetic audio, no GPU): decoding WAV/MP3 and
Opus-in-M4A, picking and exclusion rules, stem choice per project, splitting and re-run safety,
silence/duplicate/cap cleanup, AI-tag detection (metadata only, not audio bytes) and holding back,
rebalancing, lyric filtering, tempo/key measurement on a synthetic click track and chord, caption
merge. `bash -n train_pod.sh` passes.

**Not verified here:** `mlx-whisper` itself (Apple Silicon only), `afconvert`, the real ACE-Step
API labelling run, Side-Step preprocessing/training on MPS or CUDA, `train_pod.sh` end to end on a
pod, and how good an add-on trained this way sounds. Steps 1-7 were run by hand on the real
library on 2026-12-17 with earlier versions of these scripts (274 clips kept from ~420).
