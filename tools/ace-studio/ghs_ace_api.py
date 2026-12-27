"""Starts the ACE-Step API with style add-ons that really work on a Mac.

On Apple Silicon ACE-Step generates with a separate MLX copy of the decoder, made once when the
model loads. Its add-on (LoRA) endpoints only change the PyTorch copy, so they answer "enabled"
and the music comes out exactly as without the add-on. Seen 2026-12-26 on ACE-Step 1.5 ca1e85f.
Here the MLX copy is brought in line right before each generation: weight = base + strength x add-on.
Nothing in ACE-Step's own folder is changed. Same arguments as `acestep-api`."""
import functools
import time

PREFIX = "base_model.model."


def wanted(handler):
    """Which add-on state the next generation should have; () = plain model."""
    if not (getattr(handler, "lora_loaded", False) and getattr(handler, "use_lora", False)):
        return ()
    return tuple(sorted((getattr(handler, "_active_loras", None) or {}).items()))


def lora_weights(decoder, names):
    """Yield (weight name, tensor) for every add-on layer in `decoder`. `names` = add-ons to blend
    in; empty gives the untouched base weights. PEFT layers hold the strength in `scaling`."""
    for path, layer in decoder.named_modules():
        if not (hasattr(layer, "lora_A") and hasattr(layer, "base_layer")):
            continue
        weight = layer.base_layer.weight.detach().cpu().float()
        for name in names:
            if name in layer.lora_A and name in layer.active_adapters:
                a, b = layer.lora_A[name].weight, layer.lora_B[name].weight
                weight = weight + layer.scaling[name] * (b.detach().cpu().float() @ a.detach().cpu().float())
        yield (path[len(PREFIX):] if path.startswith(PREFIX) else path) + ".weight", weight


def sync(handler):
    """Blend the current add-on into the MLX decoder if anything changed. Returns layers changed."""
    mlx_decoder, state = getattr(handler, "mlx_decoder", None), wanted(handler)
    if mlx_decoder is None:
        return 0
    if getattr(handler, "_ghs_synced", None) == (id(mlx_decoder), state):
        return 0
    if not state and getattr(handler, "_ghs_synced", (None,))[0] != id(mlx_decoder):
        handler._ghs_synced = (id(mlx_decoder), state)  # fresh model, no add-on: nothing to undo
        return 0
    import mlx.core as mx
    from mlx.utils import tree_flatten
    have = dict(tree_flatten(mlx_decoder.parameters()))
    started, new = time.time(), []
    for name, weight in lora_weights(handler.model.decoder, [n for n, _ in state]):
        if name not in have or tuple(have[name].shape) != tuple(weight.shape):
            raise RuntimeError(f"Style add-on doesn't fit this model at {name}")
        new.append((name, mx.array(weight.numpy()).astype(have[name].dtype)))
    if not new:
        raise RuntimeError("Style add-on is on, but no add-on layers were found in the model")
    mlx_decoder.load_weights(new, strict=False)
    mx.eval(mlx_decoder.parameters())
    handler._ghs_synced = (id(mlx_decoder), state)
    print(f"[GHS add-on] {dict(state) or 'off'}: {len(new)} layers updated in {time.time()-started:.1f}s", flush=True)
    return len(new)


def install(cls):
    original = cls._execute_service_generate_diffusion

    @functools.wraps(original)
    def generate(self, *args, **kwargs):
        if getattr(self, "_adapter_type", None) == "lokr" and wanted(self):
            # LoKr add-ons rewrite the PyTorch model in place; use that copy (slower, but correct).
            kept, self.use_mlx_dit = self.use_mlx_dit, False
            try:
                return original(self, *args, **kwargs)
            finally:
                self.use_mlx_dit = kept
        sync(self)
        return original(self, *args, **kwargs)

    cls._execute_service_generate_diffusion = generate


if __name__ == "__main__":
    from acestep.handler import AceStepHandler
    from acestep.api_server import main
    install(AceStepHandler)
    main()
