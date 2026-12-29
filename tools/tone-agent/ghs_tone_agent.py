#!/usr/bin/env python3
"""Local, read-only inventory + reviewable GHS recipe handoff (stdlib only)."""
import argparse
import json
import math
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

AXES = {"drive", "brightness", "space", "movement", "punch", "width", "lofi"}
MODES = {"audio", "hum", "midi"}
DEFAULT_SCAN = Path.home() / "Library/Application Support/GHS FX Companion/KnownPlugins.xml"

def fail(msg):
    raise ValueError(msg)

def word(value, label, limit=160):
    if not isinstance(value, str) or not value.strip() or len(value) > limit:
        fail(f"Invalid {label}")
    return value.strip()

def read_inventory(file):
    # JUCE KnownPluginList stores PluginDescription entries as PLUGIN elements.
    root = ET.parse(file).getroot()
    plugins = []
    for el in root.iter("PLUGIN"):
        name = el.get("name", "").strip()
        brand = el.get("manufacturer", "").strip()
        if not name or not brand:
            continue
        raw = el.get("isInstrument", "").lower()
        instrument = True if raw in ("1", "true") else False if raw in ("0", "false") else None
        plugins.append(dict(plugin=name, brand=brand, format=el.get("format", ""), instrument=instrument))
    if not plugins:
        fail("No named plugins in scan cache. Run the GHS Scanner outside the DAW first.")
    return plugins

def norm_candidate(name):
    # Mirror RecipeImport.cpp: strips qualifiers before the first "(".
    return name.split("(", 1)[0].strip().lower()

def importer_pick(candidate, inventory):
    n = norm_candidate(candidate["plugin"])
    b = candidate["brand"].lower()
    if not n:
        return None
    hits = []
    for p in inventory:
        pn = p["plugin"].strip().lower()
        pb = p["brand"].lower()
        if pn and (pn in n or n in pn):
            score = 1 + 2 * (pn == n) + (b in pb or pb in b)
            hits.append((score, p))
    if not hits:
        return None
    best = max(x[0] for x in hits)
    # C++ preserves scan order for ties.
    winners = [p for score, p in hits if score == best]
    if any(p["plugin"].lower() != winners[0]["plugin"].lower() or
           p["brand"].lower() != winners[0]["brand"].lower() or
           p["instrument"] != winners[0]["instrument"] for p in winners):
        return None
    return winners[0]

def make_recipe(request, inventory):
    if not isinstance(request, dict) or request.get("schema") != "ghs-tone-intent-v1":
        fail("Expected ghs-tone-intent-v1")
    name = word(request.get("name"), "name")
    intent = word(request.get("intent"), "intent", 1000)
    mode = request.get("source_mode")
    if not isinstance(mode, str) or mode not in MODES:
        fail("source_mode must be audio, hum, or midi")
    axes = request.get("axes", {})
    if not isinstance(axes, dict) or set(axes) - AXES:
        fail("Unknown target axis")
    if any(type(v) not in (int, float) or not math.isfinite(v) or not 0 <= v <= 10 for v in axes.values()):
        fail("Axes must be numbers from 0 to 10")
    stages = request.get("stages")
    if not isinstance(stages, list) or not 1 <= len(stages) <= 4:
        fail("Start with 1–4 stages")
    output, matches, instrument_count = [], [], 0
    for i, stage in enumerate(stages):
        if not isinstance(stage, dict):
            fail("Invalid stage")
        title = word(stage.get("name"), "stage name")
        category = stage.get("category")
        if category not in ("instrument", "effect"):
            fail("Stage category must be instrument or effect")
        instrument_count += category == "instrument"
        if category == "instrument" and (i != 0 or mode == "audio"):
            fail("Only hum or MIDI can use an instrument, in the first slot")
        candidates = stage.get("candidates")
        if not isinstance(candidates, list) or not 1 <= len(candidates) <= 8:
            fail("Each stage needs 1–8 plugin candidates")
        selected = None
        for candidate in candidates:
            if not isinstance(candidate, dict):
                fail("Invalid candidate")
            c = {k: word(candidate.get(k), k) for k in ("brand", "plugin")}
            match = importer_pick(c, inventory)
            # Exact name and manufacturer only, even though the actual GHS importer uses fuzzy matching.
            if match and match["plugin"].lower() == c["plugin"].lower() and match["brand"].lower() == c["brand"].lower() and match["instrument"] is (category == "instrument"):
                selected = (c, match)
                break
        if selected is None:
            fail(f"No unambiguous scanned {category} matched stage {i+1}: {title}")
        c, match = selected
        output.append(dict(name=title, category=category, candidates=[c]))
        matches.append(dict(slot=i+1, **match))
    if mode in ("hum", "midi") and instrument_count != 1:
        fail("Hum and MIDI requests must start with one scanned instrument")
    return {
        "name": name,
        "schema": "ghs-tone-intent-v1",
        "source_mode": mode,
        "intent": intent,
        "axes": axes,
        "stages": output
    }, matches

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--scan", type=Path, default=DEFAULT_SCAN)
    subs = p.add_subparsers(dest="action", required=True)
    subs.add_parser("inventory", help="Print plugin names and formats; no file paths or plugin state")
    plan = subs.add_parser("plan", help="Validate an agent's intent and resolve scanned plugins")
    plan.add_argument("intent", type=Path)
    plan.add_argument("--out", type=Path, help="Create a new .ghsrecipe.json; never overwrite")
    args = p.parse_args()
    try:
        inventory = read_inventory(args.scan)
        if args.action == "inventory":
            print(json.dumps(inventory, indent=2))
            return 0
        request = json.loads(args.intent.read_text(encoding="utf-8"))
        recipe, matches = make_recipe(request, inventory)
        if args.out:
            if not args.out.name.endswith(".ghsrecipe.json"):
                fail("Output must end with .ghsrecipe.json")
            with args.out.open("x", encoding="utf-8") as f:
                json.dump(recipe, f, indent=2)
                f.write("\n")
        print(json.dumps({"status": "recipe_created" if args.out else "preview_only",
                          "matches": matches, "recipe": recipe,
                          "note": "No plugin was loaded or configured. Import into an empty scratch Rack, then audition."}, indent=2))
        return 0
    except (OSError, ValueError, ET.ParseError) as e:
        print(f"ghs-tone-agent: {e}", file=sys.stderr)
        return 1

if __name__ == "__main__":
    sys.exit(main())

