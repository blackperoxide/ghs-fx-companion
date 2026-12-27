"""Run with ACE-Step's own Python on the Mac (needs torch, peft, mlx); skipped elsewhere."""
import copy, tempfile, unittest
from types import SimpleNamespace as NS
try:
    import mlx.core as mx, mlx.nn as mnn, numpy as np, peft, torch
except ImportError:
    torch = None


@unittest.skipIf(torch is None, "needs torch, peft and mlx")
class AddOn(unittest.TestCase):
    def test_mac_engine_matches_peft(self):
        import ghs_ace_api as g
        torch.manual_seed(1)

        class Att(torch.nn.Module):
            def __init__(s):
                super().__init__(); s.q_proj = torch.nn.Linear(8, 6, bias=False); s.out = torch.nn.Linear(6, 8)

        class PT(torch.nn.Module):
            def __init__(s):
                super().__init__(); s.layers = torch.nn.ModuleList([Att(), Att()])
            def forward(s, x):
                for l in s.layers: x = l.out(l.q_proj(x))
                return x

        class MAtt(mnn.Module):
            def __init__(s):
                super().__init__(); s.q_proj = mnn.Linear(8, 6, bias=False); s.out = mnn.Linear(6, 8)

        class MX(mnn.Module):
            def __init__(s):
                super().__init__(); s.layers = [MAtt(), MAtt()]
            def __call__(s, x):
                for l in s.layers: x = l.out(l.q_proj(x))
                return x

        class Handler:
            lora_loaded = use_lora = False; lora_scale = 1.0; use_mlx_dit = True; _adapter_type = None
            def add_lora(s, *a): return "own"
            unload_lora = set_use_lora = set_lora_scale = add_lora
            def get_lora_status(s): return dict(loaded=False)
            def _execute_service_generate_diffusion(s, x):
                if s.fail: return s.model.generate_audio()
                return np.array(s.mlx_decoder(mx.array(x.numpy())))

        g.install(Handler)
        pt, m = PT(), MX()
        m.load_weights([(k, mx.array(v.numpy())) for k, v in pt.state_dict().items()])
        h = Handler(); h.model = NS(decoder=pt, generate_audio=None); h.mlx_decoder = m; h.fail = False
        h.model = type("Model", (), {"generate_audio": lambda s: "backup engine"})(); h.model.decoder = pt
        x = torch.randn(3, 8); base = pt(x).detach().numpy()
        out = lambda: h._execute_service_generate_diffusion(x)
        same = lambda a, b: np.testing.assert_allclose(a, b, atol=1e-4)
        ref = peft.get_peft_model(copy.deepcopy(pt), peft.LoraConfig(r=2, lora_alpha=4, target_modules=["q_proj"])).eval()
        for l in ref.base_model.model.layers: torch.nn.init.normal_(l.q_proj.lora_B["default"].weight)

        def expect(s):
            for l in ref.base_model.model.layers: l.q_proj.set_scale("default", s)
            return ref(x).detach().numpy()

        with tempfile.TemporaryDirectory() as d:
            ref.save_pretrained(d)
            same(out(), base)
            self.assertIn("✅", h.add_lora(d))
            self.assertIn("one at a time", h.add_lora(d))
            same(out(), expect(1.0)); self.assertGreater(abs(out() - base).max(), 0.05)
            h.set_lora_scale(0.5); same(out(), expect(0.5))
            h.fail = True
            with self.assertRaises(RuntimeError): out()
            h.fail = False
            h.set_use_lora(False); same(out(), base)
            h.set_use_lora(True); same(out(), expect(0.5))
            h.unload_lora(); same(out(), base)
            self.assertFalse(h.get_lora_status()["loaded"])
            h.fail = True; self.assertEqual(out(), "backup engine")
        self.assertEqual(h.add_lora("/nope"), "own")


if __name__ == "__main__":
    unittest.main()
