#pragma once

#include "ToneRecommendation.h"
#include <juce_audio_processors/juce_audio_processors.h>

/**
 * Reads a vocal_chain.json written by tools/vocal_chain_suggest.py (DiffVox
 * fit to a dry take + a reference vocal - see that script's docstring for the
 * exact schema) and turns it into the same SuggestedStage/SuggestedOption
 * shape the live tone-capture path produces, so the existing "Record &
 * Suggest" modal (Resources/webui/app.js's showSuggestions) can render and
 * load it with no new UI code.
 *
 * One fixed stage per chain section (EQ, Compressor, Delay, Reverb, Pan/Width).
 * Unlike the axis-based recommenders, these stages have real fitted values to
 * show (an EQ band's actual Hz/dB/Q, not a vibe match) - each stage's note
 * renders them directly. Candidate plugin options per stage come from a small
 * static list (not axis-matched - there's no axis point here, just a fitted
 * chain), checked against what's actually installed via the same
 * GHSRecipeImport::findBestMatch the recipe importer and axis recommenders
 * already use. Pure parsing - no plugin instantiation happens in here.
 */
namespace GHSVocalChainImport
{
    /** Returns an empty vector if the file can't be read/parsed as a vocal_chain.json. */
    std::vector<GHSToneRecommendation::SuggestedStage> loadAndConvert(
        const juce::File& jsonFile, const juce::Array<juce::PluginDescription>& knownPlugins);
}
