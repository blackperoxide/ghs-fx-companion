"""Run with ACE-Step's own Python on the Mac (needs torch, peft, mlx); skipped elsewhere."""
import unittest
from types import SimpleNamespace as NS
try:
    import mlx.core as mx, mlx.nn as mnn, numpy as np, peft, torch
except ImportError:
    torch = None


@unittest.skipIf(torch is None, "needs torch, peft and mlx")
class Sync(unittest.TestCase):
    def test_mlx_copy_follows_the_addon(self):
        import ghs_ace_api as g
        torch.manual_seed(1)

        class PT(torch.nn.Module):
            def __init__(s):
                super().__init__(); s.q_proj = torch.nn.Linear(8, 8, bias=False); s.other = torch.nn.Linear(8, 8, bias=False)
            def forward(s, x): return s.other(s.q_proj(x))

        class MX(mnn.Module):
            def __init__(s):
                super().__init__(); s.q_proj = mnn.Linear(8, 8, bias=False); s.other = mnn.Linear(8, 8, bias=False)
            def __call__(s, x): return s.other(s.q_proj(x))

        pt, mlx = PT(), MX()
        mlx.load_weights([(k, mx.array(v.numpy())) for k, v in pt.state_dict().items()])
        x = torch.randn(3, 8); base = pt(x).detach().numpy()
        out = lambda: np.array(mlx(mx.array(x.numpy())))
        h = NS(model=NS(decoder=pt), mlx_decoder=mlx, lora_loaded=False, use_lora=False, _active_loras={})
        self.assertEqual(g.sync(h), 0)
        lora = peft.get_peft_model(pt, peft.LoraConfig(r=2, lora_alpha=4, target_modules=["q_proj"]), adapter_name="My style")
        lora.eval()
        layer = lora.base_model.model.q_proj
        torch.nn.init.normal_(layer.lora_B["My style"].weight)
        h.model.decoder = lora; h.lora_loaded = h.use_lora = True
        for s in (1.0, 0.5):
            layer.set_scale("My style", s); h._active_loras = {"My style": s}
            self.assertEqual(g.sync(h), 1)
            np.testing.assert_allclose(out(), lora(x).detach().numpy(), atol=1e-4)
            self.assertGreater(abs(out() - base).max(), 0.05)
            self.assertEqual(g.sync(h), 0)
        h.use_lora = False; g.sync(h)
        np.testing.assert_allclose(out(), base, atol=1e-4)
        h.use_lora = True; g.sync(h)
        h.lora_loaded = h.use_lora = False; h._active_loras = {}; h.model.decoder = lora.get_base_model()
        g.sync(h)
        np.testing.assert_allclose(out(), base, atol=1e-4)


if __name__ == "__main__":
    unittest.main()
