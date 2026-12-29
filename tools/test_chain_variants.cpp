// Checks Source/ChainVariants.cpp against the web app's own chain builders:
// tools/chain_golden.json holds sample axis points and the stage names
// ghs-fx-chain-builder built for them (scripts/export-companion-data.ts).
// Build + run: tools/build_chain_variants_test.sh
#include "../Source/ChainVariants.h"
#include <iostream>

using namespace GHSChainVariants;
using GHSChainAxes::Axis;

static int failures = 0, checks = 0;

static void expect(bool ok, const juce::String& what)
{
    ++checks;
    if (! ok)
    {
        ++failures;
        if (failures <= 20)
            std::cout << "FAIL: " << what << "\n";
    }
}

static juce::String joinNames(const std::vector<BuiltStage>& stages)
{
    juce::StringArray names;
    for (auto& s : stages)
        names.add(s.name);
    return names.joinIntoString(" | ");
}

int main(int argc, char** argv)
{
    auto golden = juce::File::getCurrentWorkingDirectory().getChildFile(argc > 1 ? argv[1] : "tools/chain_golden.json");
    auto parsed = juce::JSON::parse(golden.loadFileAsString());
    auto* points = parsed.getArray();
    if (points == nullptr || points->isEmpty())
    {
        std::cout << "could not read " << golden.getFullPathName() << "\n";
        return 1;
    }

    const std::pair<const char*, TrackType> slotTracks[] = {
        { "drums", TrackType::Drums }, { "guitar", TrackType::Guitar },
        { "atmosphere", TrackType::Atmosphere }, { "vocals", TrackType::Vocals } };

    for (auto& pointVar : *points)
    {
        auto* obj = pointVar.getDynamicObject();
        GHSChainAxes::AxisScores axes;
        juce::String where;
        for (int i = 0; i < GHSChainAxes::numAxes; ++i)
        {
            const auto key = GHSChainAxes::axisKey((Axis) i);
            axes[(Axis) i] = (float) (double) obj->getProperty("axes").getDynamicObject()->getProperty(key);
            where << key << "=" << axes[(Axis) i] << " ";
        }

        for (auto& [key, type] : slotTracks)
        {
            juce::StringArray expected;
            if (auto* arr = obj->getProperty(key).getArray())
                for (auto& n : *arr)
                    expected.add(n.toString());

            const auto got = joinNames(buildChain(type, axes));
            const auto want = expected.joinIntoString(" | ");
            expect(got == want, juce::String(key) + " at " + where + "\n  want: " + want + "\n  got:  " + got);
        }
    }

    // Bass and keys use the nearest vibe's hand-written chain.
    for (auto& [vibe, point] : GHSChainAxes::getVibeAxisPoints())
    {
        expect(GHSChainAxes::nearestVibe(point) == vibe, "nearest vibe of " + vibe + "'s own point");
        expect(! buildChain(TrackType::Bass, point).empty(), "bass chain for " + vibe);
        expect(! buildChain(TrackType::Keys, point).empty(), "keys chain for " + vibe);
    }
    expect(GHSChainAxes::getVibeAxisPoints().size() == 7, "7 vibes in axis_config.json");
    expect(vibeLabel("nu-metal") == "Nu-Metal", "nu-metal label");
    expect(vibeLabel("post-hardcore") == "Post-Hardcore", "post-hardcore label");

    // Track keys round-trip; unknown falls back to nothing.
    for (auto t : { TrackType::Drums, TrackType::Bass, TrackType::Guitar, TrackType::Keys,
                    TrackType::Atmosphere, TrackType::Vocals })
        expect(trackTypeFromKey(trackTypeKey(t)) == t, "track key " + trackTypeKey(t));
    expect(! trackTypeFromKey("kazoo").has_value(), "unknown track key");

    // Spot checks that matter for Shawn's music.
    auto nuMetalGuitar = joinNames(buildChain(TrackType::Guitar, { { 9, 3, 3, 3, 8, 7, 4 } }));
    expect(nuMetalGuitar.contains("Hard Gate") && nuMetalGuitar.contains("Real Doubles"), "nu-metal guitar: " + nuMetalGuitar);
    auto heavyVocals = joinNames(buildChain(TrackType::Vocals, { { 8, 7, 6, 4, 7, 8, 2 } }));
    expect(! heavyVocals.containsIgnoreCase("desync"), "post-hardcore vocals skip OVO stages: " + heavyVocals);

    std::cout << (checks - failures) << "/" << checks << " checks passed over "
              << points->size() << " golden points\n";
    return failures == 0 ? 0 : 1;
}
