#!/usr/bin/env python3
"""Step 8 on a rented GPU: ACE-Step's own auto-captions, without its API server.

    cd ACE-Step-1.5 && uv run python /path/label_pod.py --json dataset.json --audio dataset --out labeled.json

Each clip is saved as it finishes, so a stopped run picks up where it was. Lyrics, tempo and key
are left alone; merge_captions.py combines this with them. A clip that can't be captioned is
listed and skipped (merge_captions.py then uses its source tag and the voice line)."""
import argparse, json, os, sys, time
from pathlib import Path


def load_models(root, lm):
    sys.path.insert(0, str(root))
    from acestep.handler import AceStepHandler
    from acestep.llm_inference import LLMHandler
    dit, llm = AceStepHandler(), LLMHandler()
    msg, ok = dit.initialize_service(project_root=str(root), config_path="acestep-v15-turbo", device="cuda")
    if not ok:
        sys.exit(f"Audio model didn't load: {msg}")
    msg, ok = llm.initialize(checkpoint_dir=str(root / "checkpoints"), lm_model_path=lm, backend="pt", device="cuda")
    if not ok:
        sys.exit(f"Language model didn't load: {msg}")

    def caption(path):
        codes = dit.convert_src_audio_to_codes(str(path))
        if not codes or codes.startswith("❌"):
            raise RuntimeError(f"encode failed: {codes}")
        meta, status = llm.understand_audio_from_codes(audio_codes=codes, temperature=0.7, use_constrained_decoding=True)
        if not meta or not meta.get("caption"):
            raise RuntimeError(f"no caption: {status}")
        return meta["caption"], meta.get("genres", "") or ""
    return caption


def label(samples, audio, out, caption, stop_after=None, clock=time.time):
    """Caption every sample not already in `out`. Returns (done, failed names)."""
    done = {}
    if out.exists():
        done = {s["filename"]: s for s in json.loads(out.read_text(encoding="utf-8"))["samples"]}
    failed, start = [], clock()
    for i, s in enumerate(samples, 1):
        name = s["filename"]
        if name in done:
            continue
        if stop_after and clock() - start > stop_after:
            print(f"Time limit: {len(done)} of {len(samples)} captioned", flush=True)
            break
        try:
            text, genre = caption(audio / name)
        except Exception as e:  # one bad clip must not cost the whole run
            failed.append(name)
            print(f"{i}/{len(samples)} SKIPPED {name}: {e}", flush=True)
            continue
        done[name] = dict(filename=name, caption=text, genre=genre)
        tmp = out.with_suffix(".tmp")
        tmp.write_text(json.dumps({"metadata": {}, "samples": list(done.values())}, ensure_ascii=False, indent=1), encoding="utf-8")
        os.replace(tmp, out)
        print(f"{i}/{len(samples)} {name}: {text[:90]}", flush=True)
    return len(done), failed


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--json", required=True, type=Path)
    ap.add_argument("--audio", required=True, type=Path)
    ap.add_argument("--out", required=True, type=Path)
    ap.add_argument("--root", type=Path, default=Path.cwd())
    ap.add_argument("--lm", default="acestep-5Hz-lm-1.7B")
    ap.add_argument("--max-minutes", type=float, default=90)
    a = ap.parse_args(argv)
    samples = json.loads(a.json.read_text(encoding="utf-8"))["samples"]
    done, failed = label(samples, a.audio, a.out, load_models(a.root.resolve(), a.lm), a.max_minutes * 60)
    print(f"{done} of {len(samples)} clips captioned, {len(failed)} skipped")
    if done < len(samples) * 0.5:
        sys.exit("Under half the clips were captioned; not going on to training.")


if __name__ == "__main__":
    main()
