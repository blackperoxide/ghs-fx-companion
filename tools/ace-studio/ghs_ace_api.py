"""Starts the ACE-Step API with style add-ons that really work on a Mac.

On Apple Silicon ACE-Step generates with a separate MLX copy of the decoder, made once when the
model loads. Its add-on (LoRA) endpoints only change the PyTorch copy, so they answer "enabled"
and the music comes out exactly as without the add-on. They also back up the whole decoder (6 GB),
which got the server killed for memory on a 32 GB Mac. Both seen 2026-12-26, ACE-Step 1.5 ca1e85f.

Here a LoRA folder is read directly and blended into the MLX copy right before a generation:
weight = base + strength x add-on. The PyTorch copy stays as it was and supplies the base weights.
LoKr add-ons, and machines without MLX, go through ACE-Step's own code. Nothing in ACE-Step's
folder is changed. Same arguments as `acestep-api`."""
import functools
import json
import os
import time

PREFIX = "base_model.model."


def read_lora(folder):
    """{layer path: (A, B)} and the add-on's built-in multiplier, from a PEFT LoRA folder."""
    from safetensors.torch import load_file
    with open(os.path.join(folder, "adapter_config.json"), encoding="utf-8") as f:
        cfg = json.load(f)
    for key in ("use_dora", "use_rslora", "rank_pattern", "alpha_pattern", "modules_to_save", "lora_bias"):
        if cfg.get(key):
            raise ValueError(f"this add-on uses '{key}', which isn't supported here")
    pairs = {}
    for key, value in load_file(os.path.join(folder, "adapter_model.safetensors")).items():
        path, _, kind = key.removeprefix(PREFIX).rpartition(".lora_")
        if kind not in ("A.weight", "B.weight"):
            raise ValueError(f"unexpected part in the add-on: {key}")
        pairs.setdefault(path, {})[kind[0]] = value.float()
    if not pairs or any(len(p) != 2 for p in pairs.values()):
        raise ValueError("the add-on file is empty or incomplete")
    return {k: (p["A"], p["B"]) for k, p in pairs.items()}, cfg["lora_alpha"] / cfg["r"]


def mlx_params(handler):
    from mlx.utils import tree_flatten
    return dict(tree_flatten(handler.mlx_decoder.parameters()))


def sync(handler):
    """Make the MLX decoder match the current add-on, strength and on/off. Returns layers changed."""
    addon = getattr(handler, "_ghs_addon", None)
    strength = handler.lora_scale if addon and handler.use_lora else 0.0
    state = (addon["path"], strength) if strength else None
    if getattr(handler, "_ghs_blended", None) == state:
        return 0
    import mlx.core as mx
    old = getattr(handler, "_ghs_layers", ())
    pairs = addon["pairs"] if state else {}
    base, have, started, changed = handler.model.decoder, mlx_params(handler), time.time(), 0
    for path in sorted(set(old) | set(pairs)):
        weight = base.get_submodule(path).weight.detach().cpu().float()
        if path in pairs:
            a, b = pairs[path]
            weight = weight + strength * addon["multiplier"] * (b @ a)
        name = path + ".weight"
        array = mx.array(weight.numpy()).astype(have.pop(name).dtype)
        mx.eval(array)
        handler.mlx_decoder.load_weights([(name, array)], strict=False)
        changed += 1
    handler._ghs_blended, handler._ghs_layers = state, tuple(pairs)
    print(f"[GHS add-on] {addon['name'] + f' at {strength:.0%}' if state else 'off'}: "
          f"{changed} layers in {time.time() - started:.1f}s", flush=True)
    return changed


def install(cls):
    own = {n: getattr(cls, n) for n in ("add_lora", "unload_lora", "set_use_lora", "set_lora_scale",
                                        "get_lora_status", "_execute_service_generate_diffusion")}

    def ours(self):
        return getattr(self, "_ghs_addon", None)

    def add_lora(self, lora_path, adapter_name=None):
        path = (lora_path or "").strip()
        simple = os.path.isfile(os.path.join(path, "adapter_model.safetensors"))
        if getattr(self, "mlx_decoder", None) is None or not simple:
            return own["add_lora"](self, lora_path, adapter_name)
        if self.lora_loaded:
            return "❌ Unload the current add-on first (one at a time here)."
        try:
            pairs, multiplier = read_lora(path)
            have = mlx_params(self)
            for layer, (a, b) in pairs.items():
                if layer + ".weight" not in have or tuple(have[layer + ".weight"].shape) != (b.shape[0], a.shape[1]):
                    raise ValueError(f"it was made for a different model (at {layer})")
        except Exception as exc:  # noqa: BLE001 - the API shows this text
            return f"❌ Failed to load LoRA: {exc}"
        name = adapter_name or os.path.basename(path.rstrip(os.sep)) or "add-on"
        self._ghs_addon = dict(name=name, path=path, pairs=pairs, multiplier=multiplier)
        self.lora_loaded = self.use_lora = True
        self.lora_scale, self._adapter_type = 1.0, "lora"
        return f"✅ LoRA '{name}' loaded from {path}"

    def unload_lora(self):
        if not ours(self):
            return own["unload_lora"](self)
        self._ghs_addon, self._adapter_type = None, None
        self.lora_loaded = self.use_lora = False
        self.lora_scale = 1.0
        return "✅ LoRA unloaded, using base model"

    def set_use_lora(self, use_lora):
        if not ours(self):
            return own["set_use_lora"](self, use_lora)
        self.use_lora = bool(use_lora)
        return f"✅ LoRA {'enabled' if use_lora else 'disabled'}"

    def set_lora_scale(self, name_or_scale, scale=None):
        if not ours(self):
            return own["set_lora_scale"](self, name_or_scale, scale)
        if scale is not None and name_or_scale != ours(self)["name"]:
            return f"❌ Unknown adapter: {name_or_scale}"
        self.lora_scale = max(0.0, min(1.0, float(name_or_scale if scale is None else scale)))
        return f"✅ LoRA scale ({ours(self)['name']}): {self.lora_scale:.2f}"

    def get_lora_status(self):
        if not ours(self):
            return own["get_lora_status"](self)
        name = ours(self)["name"]
        return dict(loaded=True, active=self.use_lora, scale=self.lora_scale, scales={name: self.lora_scale},
                    active_adapter=name, adapters=[name], synthetic_default_mode=False)

    @functools.wraps(own["_execute_service_generate_diffusion"])
    def generate(self, *args, **kwargs):
        run = own["_execute_service_generate_diffusion"]
        if getattr(self, "mlx_decoder", None) is None:
            return run(self, *args, **kwargs)
        if not ours(self) and self.lora_loaded and self.use_lora:
            # ACE-Step loaded this one itself (LoKr): only the PyTorch copy has it. Slower, correct.
            kept, self.use_mlx_dit = self.use_mlx_dit, False
            try:
                return run(self, *args, **kwargs)
            finally:
                self.use_mlx_dit = kept
        sync(self)
        if not (ours(self) and self.use_lora):
            return run(self, *args, **kwargs)

        def refuse(*_, **__):
            raise RuntimeError("The Mac engine failed, and the backup engine can't use this style add-on.")
        self.model.generate_audio = refuse  # else a failure falls back to a take without the add-on
        try:
            return run(self, *args, **kwargs)
        finally:
            del self.model.generate_audio

    for f in (add_lora, unload_lora, set_use_lora, set_lora_scale, get_lora_status):
        setattr(cls, f.__name__, f)
    cls._execute_service_generate_diffusion = generate


if __name__ == "__main__":
    from acestep.handler import AceStepHandler
    from acestep.api_server import main
    install(AceStepHandler)
    main()
