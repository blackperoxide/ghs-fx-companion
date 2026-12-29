import copy
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from ghs_tone_agent import make_recipe, read_inventory

SYNTH = dict(plugin="Test Synth", brand="Test Audio", format="AU", instrument=True)
FX = dict(plugin="Test Tape", brand="Test Audio", format="VST3", instrument=False)
VERB = dict(plugin="Test Space", brand="Test Audio", format="AU", instrument=False)

def stage(p, category):
    return {"name": p["plugin"], "category": category,
            "candidates": [{k: p[k] for k in ("plugin", "brand")}]}

def request():
    return {"schema": "ghs-tone-intent-v1", "name": "Hummed idea",
            "intent": "Soft, warm, moving sound with a little space",
            "source_mode": "hum", "axes": {"drive": 2, "space": 5},
            "stages": [stage(SYNTH, "instrument"), stage(FX, "effect"), stage(VERB, "effect")]}

class TestToneAgent(unittest.TestCase):
    def test_hum_recipe(self):
        recipe, matches = make_recipe(request(), [SYNTH, FX, VERB])
        self.assertEqual([m["slot"] for m in matches], [1,2,3])
        self.assertEqual(recipe["stages"][0]["candidates"], [{"plugin": "Test Synth", "brand": "Test Audio"}])
        self.assertEqual(recipe["axes"], {"drive": 2, "space": 5})

    def test_audio_recipe(self):
        r = request()
        r["source_mode"] = "audio"
        r["stages"] = r["stages"][1:]
        self.assertEqual(len(make_recipe(r, [FX, VERB])[1]), 2)

    def test_missing_plugin_and_wrong_type(self):
        for inventory in ([SYNTH, VERB], [SYNTH, dict(FX, instrument=True), VERB]):
            with self.assertRaises(ValueError):
                make_recipe(request(), inventory)

    def test_candidate_fallback(self):
        r = request()
        r["stages"][1]["candidates"].insert(0, {"plugin":"Missing", "brand":"Missing"})
        self.assertEqual(make_recipe(r,[SYNTH,FX,VERB])[1][1]["plugin"], FX["plugin"])

    def test_wrong_brand(self):
        r = request()
        r["stages"][1]["candidates"][0]["brand"] = "Other"
        with self.assertRaises(ValueError):
            make_recipe(r, [SYNTH,FX,VERB])

    def test_invalid_axes(self):
        for axes in ({"space": 11}, {"space": True}, {"space": float("nan")}, {"fake":3}):
            r = request(); r["axes"] = axes
            with self.assertRaises(ValueError):
                make_recipe(r,[SYNTH,FX,VERB])

    def test_invalid_source(self):
        for mode in ("audio", "nonsense", []):
            r = request(); r["source_mode"] = mode
            with self.assertRaises(ValueError):
                make_recipe(r,[SYNTH,FX,VERB])

    def test_effect_first_hum_rejected(self):
        r = request(); r["stages"].reverse()
        with self.assertRaises(ValueError):
            make_recipe(r,[SYNTH,FX,VERB])

    def test_inventory_and_exclusive_write(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp); scan = folder/"KnownPlugins.xml"; inp = folder/"intent.json"
            scan.write_text('<KNOWNPLUGINS>' + ''.join(
              '<PLUGIN name="{plugin}" manufacturer="{brand}" format="{format}" isInstrument="{ins}" file="/private/path"/>'.format(ins=int(p["instrument"]), **p)
              for p in (SYNTH,FX,VERB)) + '</KNOWNPLUGINS>')
            self.assertEqual(read_inventory(scan),[SYNTH,FX,VERB])
            inp.write_text(json.dumps(request()))
            out = folder/"new.ghsrecipe.json"
            cmd = [sys.executable,str(Path(__file__).with_name("ghs_tone_agent.py")),"--scan",str(scan),"plan",str(inp),"--out",str(out)]
            first = subprocess.run(cmd, capture_output=True, text=True)
            self.assertEqual(first.returncode,0,first.stderr)
            self.assertNotIn("/private/path",first.stdout)
            original = out.read_bytes()
            second = subprocess.run(cmd,capture_output=True,text=True)
            self.assertNotEqual(second.returncode,0)
            self.assertEqual(original,out.read_bytes())

if __name__ == "__main__":
    unittest.main()

