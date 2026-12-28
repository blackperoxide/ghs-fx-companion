"""ghs_ace_api.py with about half the memory, same sound (2026-12-28, ACE-Step 1.5 ca1e85f).

ACE-Step loads its 4.8 GB model at double size, then makes a second full copy of the decoder for
the Mac engine (MLX), which is the one that plays. The first copy only serves as the reference for
style add-ons. Here that copy is read straight from the model file on the drive (memory-mapped, so
it takes no swap) and the Mac engine's copy is unchanged. LoKr add-ons need the full first copy:
use ghs_ace_api.py for those. Delete this file to undo."""
import os
import torch
import ghs_ace_api
import transformers

real = transformers.AutoModel


class LeanAutoModel:
    @staticmethod
    def from_pretrained(path, *args, **kwargs):
        model = real.from_pretrained(path, *args, **kwargs)
        weights = os.path.join(str(path), "model.safetensors")
        if not hasattr(model, "decoder") or not os.path.isfile(weights):
            return model
        from safetensors import safe_open
        f = safe_open(weights, framework="pt")
        own = {k[len("decoder."):]: f.get_tensor(k) for k in f.keys() if k.startswith("decoder.")}
        missing = [k for k, _ in model.decoder.named_parameters() if k not in own]
        if missing:
            print("[GHS lean] model file looks different, using the normal way:", missing[:3], flush=True)
            return model
        model.decoder.load_state_dict(own, strict=False, assign=True)

        def to(*a, **k):  # everything but the decoder moves and converts as before
            for name, child in model.named_children():
                if name != "decoder":
                    child.to(*a, **k)
            for name, p in list(model._parameters.items()):
                if p is not None:
                    model._parameters[name] = torch.nn.Parameter(p.data.to(*a, **k), requires_grad=False)
            for name, b in list(model._buffers.items()):
                if b is not None:
                    model._buffers[name] = b.to(*a, **k)
            return model
        model.to = to
        print("[GHS lean] decoder reference is read from the drive", flush=True)
        return model

    def __getattr__(self, name):
        return getattr(real, name)


transformers.AutoModel = LeanAutoModel  # ACE-Step imports it when it loads the model

if __name__ == "__main__":
    import mlx.core as mx
    mx.set_cache_limit(2 << 30)
    from acestep.handler import AceStepHandler
    from acestep.api_server import main
    ghs_ace_api.install(AceStepHandler)
    load = AceStepHandler._load_main_model_from_checkpoint

    def lean_load(self, *args, **kwargs):  # ACE-Step's startup can swap the library back, so set it right here
        import sys
        global real
        lib = sys.modules["transformers"]
        if lib.AutoModel is not LeanAutoModel:
            real, lib.AutoModel = lib.AutoModel, LeanAutoModel
        return load(self, *args, **kwargs)
    AceStepHandler._load_main_model_from_checkpoint = lean_load
    main()
