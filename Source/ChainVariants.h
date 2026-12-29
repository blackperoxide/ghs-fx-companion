#pragma once

#include "ChainAxes.h"
#include <juce_core/juce_core.h>
#include <optional>
#include <vector>

/**
 * Native port of ghs-fx-chain-builder's chain builders, for every track type
 * that web app offers:
 *  - drums, guitar, atmosphere, vocals: slot chains (lib/drum-, guitar-,
 *    atmosphere-, vocal-chain-variants.ts). Each slot appears only when its
 *    include rule passes at the axis point; the variant whose center is
 *    nearest (on that slot's axes) supplies the stage.
 *  - bass, keys: one hand-written chain per vibe (lib/bass-chain-data.ts,
 *    keys-chain-data.ts); the vibe nearest the axis point is used.
 *
 * All content and rules come from Resources/chain_variants.json, written by
 * that repo's scripts/export-companion-data.ts - never edit it by hand.
 * tools/test_chain_variants.cpp checks this builder against the web app's own
 * output (tools/chain_golden.json, written by the same script).
 */
namespace GHSChainVariants
{
    enum class TrackType { Drums, Bass, Guitar, Keys, Atmosphere, Vocals };

    /** "drums", "bass", "guitar", "keys", "atmosphere", "vocals" - the web app's keys. */
    juce::String trackTypeKey(TrackType t);
    std::optional<TrackType> trackTypeFromKey(const juce::String& key);

    struct PluginOption
    {
        juce::String brand, plugin, tip;
    };

    struct BuiltStage
    {
        juce::String id;
        juce::String name;   // already numbered, e.g. "1. Snap the Attack"
        juce::String role;
        juce::String note;   // empty if none
        std::vector<PluginOption> options; // preference order - first is the top pick
    };

    /** Best-effort chain for this track type at the given axis point. Empty if the embedded JSON failed to parse. */
    std::vector<BuiltStage> buildChain(TrackType type, const GHSChainAxes::AxisScores& axes);

    /** Display label for a vibe id ("nu-metal" -> "Nu-Metal"); the id itself if unknown. */
    juce::String vibeLabel(const juce::String& vibeId);
}
