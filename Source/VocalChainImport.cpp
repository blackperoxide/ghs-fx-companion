#include "VocalChainImport.h"
#include "RecipeImport.h"

namespace
{
    using GHSToneRecommendation::SuggestedOption;
    using GHSToneRecommendation::SuggestedStage;

    double num(const juce::var& parent, const char* key, double fallback = 0.0)
    {
        auto v = parent.getProperty(key, juce::var());
        return v.isVoid() ? fallback : (double) v;
    }

    bool hasNum(const juce::var& parent, const char* key)
    {
        return !parent.getProperty(key, juce::var()).isVoid();
    }

    /**
     * Small static candidate list per stage role - not axis-matched (there's
     * no axis point here, just a fitted chain), just plausible brand/plugin
     * picks to check against what's actually installed. A starting set, not
     * a final curated list - the same kind of product content decision the
     * drum/vocal axis variant files already carry, worth the user's own eye
     * before relying on it day to day.
     */
    std::vector<SuggestedOption> candidatesFor(const juce::String& role,
                                                const juce::Array<juce::PluginDescription>& knownPlugins)
    {
        struct Pick { const char* brand; const char* plugin; const char* tip; };
        std::vector<Pick> picks;

        if (role == "EQ")
            picks = { { "FabFilter", "Pro-Q 3", "Dial in each band from the note above." },
                      { "Waves", "F6 Floating-Band Dynamic EQ", "" },
                      { "iZotope", "Neutron", "" } };
        else if (role == "Dynamics")
            picks = { { "FabFilter", "Pro-C2", "Match ratio/threshold/attack/release from the note above." },
                      { "Universal Audio", "1176", "" },
                      { "Waves", "CLA-2A", "" } };
        else if (role == "Delay")
            picks = { { "Soundtoys", "EchoBoy", "" },
                      { "Valhalla DSP", "Valhalla Delay", "" },
                      { "Waves", "H-Delay", "" } };
        else if (role == "Reverb")
            picks = { { "Valhalla DSP", "Valhalla Room", "" },
                      { "FabFilter", "Pro-R", "" },
                      { "Waves", "H-Reverb", "" } };
        else // "Width"
            picks = { { "Waves", "S1 Stereo Imager", "" },
                      { "iZotope", "Ozone Imager", "" },
                      { "Polyverse", "Wider", "" } };

        std::vector<SuggestedOption> options;
        for (auto& p : picks)
        {
            SuggestedOption opt;
            opt.brand = p.brand;
            opt.plugin = p.plugin;
            opt.tip = p.tip;
            if (auto* found = GHSRecipeImport::findBestMatch(opt.plugin, opt.brand, knownPlugins))
            {
                opt.owned = true;
                opt.description = *found;
            }
            options.push_back(opt);
        }
        return options;
    }

    juce::String fmt(double v, int decimals = 1)
    {
        return juce::String(v, decimals);
    }
}

std::vector<SuggestedStage> GHSVocalChainImport::loadAndConvert(
    const juce::File& jsonFile, const juce::Array<juce::PluginDescription>& knownPlugins)
{
    std::vector<SuggestedStage> stages;

    auto json = juce::JSON::parse(jsonFile);
    auto* root = json.getDynamicObject();
    if (root == nullptr || root->getProperty("schema").toString() != "vocal-chain-suggestion-v1")
        return stages;

    auto eq = root->getProperty("eq");
    auto comp = root->getProperty("compressor");
    auto delay = root->getProperty("delay");
    auto reverb = root->getProperty("reverb");
    auto pan = root->getProperty("pan");
    auto send = root->getProperty("send");

    {
        SuggestedStage s;
        s.id = "eq";
        s.name = "1. EQ (from DiffVox)";
        s.role = "EQ";
        auto peak1 = eq.getProperty("peak1", juce::var());
        auto peak2 = eq.getProperty("peak2", juce::var());
        auto lowShelf = eq.getProperty("lowShelf", juce::var());
        auto highShelf = eq.getProperty("highShelf", juce::var());
        auto lowPass = eq.getProperty("lowPass", juce::var());
        auto highPass = eq.getProperty("highPass", juce::var());
        s.note = "Peak " + fmt(num(peak1, "freqHz")) + "Hz " + fmt(num(peak1, "gainDb")) + "dB Q" + fmt(num(peak1, "q"), 2)
                + " | Peak " + fmt(num(peak2, "freqHz")) + "Hz " + fmt(num(peak2, "gainDb")) + "dB Q" + fmt(num(peak2, "q"), 2)
                + " | Low shelf " + fmt(num(lowShelf, "freqHz")) + "Hz " + fmt(num(lowShelf, "gainDb")) + "dB"
                + " | High shelf " + fmt(num(highShelf, "freqHz")) + "Hz " + fmt(num(highShelf, "gainDb")) + "dB"
                + " | Low-pass " + fmt(num(lowPass, "freqHz")) + "Hz"
                + " | High-pass " + fmt(num(highPass, "freqHz")) + "Hz";
        s.options = candidatesFor(s.role, knownPlugins);
        stages.push_back(s);
    }
    {
        SuggestedStage s;
        s.id = "compressor";
        s.name = "2. Compressor";
        s.role = "Dynamics";
        s.note = "Ratio " + fmt(num(comp, "ratio"), 2) + ":1, threshold " + fmt(num(comp, "thresholdDb")) + "dB, attack "
                + fmt(num(comp, "attackMs")) + "ms, release " + fmt(num(comp, "releaseMs")) + "ms, makeup "
                + fmt(num(comp, "makeupDb")) + "dB | Expander ratio " + fmt(num(comp, "expanderRatio"), 2)
                + " at " + fmt(num(comp, "expanderThresholdDb")) + "dB";
        s.options = candidatesFor(s.role, knownPlugins);
        stages.push_back(s);
    }
    {
        SuggestedStage s;
        s.id = "delay";
        s.name = "3. Delay";
        s.role = "Delay";
        s.note = "Time " + fmt(num(delay, "timeMs")) + "ms, feedback " + fmt(num(delay, "feedback"), 2) + ", gain "
                + fmt(num(delay, "gain"), 2) + ", stereo spread " + fmt(num(delay, "panSpreadDegrees")) + "deg";
        s.options = candidatesFor(s.role, knownPlugins);
        stages.push_back(s);
    }
    {
        SuggestedStage s;
        s.id = "reverb";
        s.name = "4. Reverb";
        s.role = "Reverb";
        s.note = hasNum(reverb, "decaySeconds")
                     ? ("Decay ~" + fmt(num(reverb, "decaySeconds"), 2) + "s"
                        + (hasNum(send, "delayToReverbLevel")
                               ? (" | fed from the delay at " + fmt(num(send, "delayToReverbLevel"), 2) + " (DiffVox's own cross-send, not a conventional bus send)")
                               : juce::String()))
                     : juce::String("Decay time wasn't measurable from this fit - DiffVox's reverb has no single "
                                     "\"size\" parameter, only a learned per-band decay.");
        s.options = candidatesFor(s.role, knownPlugins);
        stages.push_back(s);
    }
    {
        SuggestedStage s;
        s.id = "width";
        s.name = "5. Pan / Width";
        s.role = "Width";
        s.note = "Pan " + fmt(num(pan, "degrees")) + " degrees";
        s.options = candidatesFor(s.role, knownPlugins);
        stages.push_back(s);
    }

    return stages;
}
