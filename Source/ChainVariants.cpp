#include "ChainVariants.h"
#include "BinaryData.h"
#include <cmath>
#include <limits>
#include <map>
#include <memory>

using GHSChainAxes::Axis;
using GHSChainAxes::AxisScores;

namespace
{
    std::optional<Axis> axisFromKey(const juce::String& key)
    {
        for (int i = 0; i < GHSChainAxes::numAxes; ++i)
            if (GHSChainAxes::axisKey((Axis) i) == key)
                return (Axis) i;
        jassertfalse; // the JSON names an axis this build doesn't know - re-export or update ChainAxes
        return std::nullopt;
    }

    // Mirrors lib/include-rule.ts: always, gte, lte, lt, all, any, not.
    struct IncludeRule
    {
        enum class Type { Always, Gte, Lte, Lt, All, Any, Not } type = Type::Always;
        Axis axis = Axis::Drive;
        float value = 0.0f;
        std::vector<IncludeRule> children; // all / any: the rules; not: exactly one

        bool evaluate(const AxisScores& a) const
        {
            switch (type)
            {
                case Type::Always: return true;
                case Type::Gte:    return a[axis] >= value;
                case Type::Lte:    return a[axis] <= value;
                case Type::Lt:     return a[axis] < value;
                case Type::All:
                    for (auto& c : children)
                        if (! c.evaluate(a))
                            return false;
                    return true;
                case Type::Any:
                    for (auto& c : children)
                        if (c.evaluate(a))
                            return true;
                    return false;
                case Type::Not:
                    return children.empty() || ! children.front().evaluate(a);
            }
            return true;
        }
    };

    IncludeRule parseRule(const juce::var& v)
    {
        IncludeRule rule;
        auto* obj = v.getDynamicObject();
        if (obj == nullptr)
            return rule;

        const auto type = obj->getProperty("type").toString();
        auto comparison = [&](IncludeRule::Type t)
        {
            rule.type = t;
            if (auto ax = axisFromKey(obj->getProperty("axis").toString()))
                rule.axis = *ax;
            rule.value = (float) (double) obj->getProperty("value");
        };

        if (type == "always")      rule.type = IncludeRule::Type::Always;
        else if (type == "gte")    comparison(IncludeRule::Type::Gte);
        else if (type == "lte")    comparison(IncludeRule::Type::Lte);
        else if (type == "lt")     comparison(IncludeRule::Type::Lt);
        else if (type == "all" || type == "any")
        {
            rule.type = type == "all" ? IncludeRule::Type::All : IncludeRule::Type::Any;
            if (auto* arr = obj->getProperty("rules").getArray())
                for (auto& r : *arr)
                    rule.children.push_back(parseRule(r));
        }
        else if (type == "not")
        {
            rule.type = IncludeRule::Type::Not;
            rule.children.push_back(parseRule(obj->getProperty("rule")));
        }
        else
        {
            jassertfalse; // unknown rule type - chain_variants.json shape changed
        }
        return rule;
    }

    struct Variant
    {
        GHSChainVariants::BuiltStage stage; // name not yet numbered
        AxisScores center;
        std::array<bool, (size_t) GHSChainAxes::numAxes> hasCenter{};
    };

    struct Slot
    {
        std::vector<Axis> axes;
        IncludeRule include;
        std::vector<Variant> variants;
    };

    GHSChainVariants::BuiltStage parseStage(const juce::DynamicObject& obj)
    {
        GHSChainVariants::BuiltStage s;
        s.id = obj.getProperty("id").toString();
        s.name = obj.getProperty("name").toString();
        s.role = obj.getProperty("role").toString();
        auto note = obj.getProperty("note");
        s.note = note.isVoid() || note.isUndefined() ? juce::String() : note.toString();

        if (auto* opts = obj.getProperty("options").getArray())
        {
            for (auto& o : *opts)
            {
                if (auto* oObj = o.getDynamicObject())
                    s.options.push_back({ oObj->getProperty("brand").toString(),
                                          oObj->getProperty("plugin").toString(),
                                          oObj->getProperty("tip").toString() });
            }
        }
        return s;
    }

    struct Data
    {
        std::map<juce::String, std::vector<Slot>> slotChains;                                         // track key -> slots
        std::map<juce::String, std::map<juce::String, std::vector<GHSChainVariants::BuiltStage>>> vibeChains; // track -> vibe -> stages
        std::map<juce::String, juce::String> vibeLabels;
    };

    const Data& getData()
    {
        static const Data data = []
        {
            Data d;
            auto parsed = juce::JSON::parse(juce::String::fromUTF8(BinaryData::chain_variants_json,
                                                                    BinaryData::chain_variants_jsonSize));
            auto* root = parsed.getDynamicObject();
            if (root == nullptr)
                return d;

            if (auto* vibes = root->getProperty("vibes").getArray())
                for (auto& v : *vibes)
                    if (auto* vObj = v.getDynamicObject())
                        d.vibeLabels[vObj->getProperty("id").toString()] = vObj->getProperty("label").toString();

            if (auto* chains = root->getProperty("slotChains").getDynamicObject())
            {
                for (auto& chainProp : chains->getProperties())
                {
                    auto& slots = d.slotChains[chainProp.name.toString()];
                    auto* slotArr = chainProp.value.getArray();
                    if (slotArr == nullptr)
                        continue;

                    for (auto& slotVar : *slotArr)
                    {
                        auto* slotObj = slotVar.getDynamicObject();
                        if (slotObj == nullptr)
                            continue;

                        Slot slot;
                        if (auto* axesArr = slotObj->getProperty("axes").getArray())
                            for (auto& a : *axesArr)
                                if (auto ax = axisFromKey(a.toString()))
                                    slot.axes.push_back(*ax);

                        slot.include = parseRule(slotObj->getProperty("include"));

                        if (auto* variants = slotObj->getProperty("variants").getArray())
                        {
                            for (auto& vv : *variants)
                            {
                                auto* vObj = vv.getDynamicObject();
                                if (vObj == nullptr)
                                    continue;

                                Variant variant;
                                variant.stage = parseStage(*vObj);
                                if (auto* c = vObj->getProperty("center").getDynamicObject())
                                {
                                    for (auto& p : c->getProperties())
                                    {
                                        if (auto ax = axisFromKey(p.name.toString()))
                                        {
                                            variant.center[*ax] = (float) (double) p.value;
                                            variant.hasCenter[(size_t) *ax] = true;
                                        }
                                    }
                                }
                                slot.variants.push_back(std::move(variant));
                            }
                        }

                        if (! slot.variants.empty())
                            slots.push_back(std::move(slot));
                    }
                }
            }

            if (auto* chains = root->getProperty("vibeChains").getDynamicObject())
            {
                for (auto& trackProp : chains->getProperties())
                {
                    auto& byVibe = d.vibeChains[trackProp.name.toString()];
                    if (auto* vibesObj = trackProp.value.getDynamicObject())
                    {
                        for (auto& vibeProp : vibesObj->getProperties())
                        {
                            auto& stages = byVibe[vibeProp.name.toString()];
                            if (auto* arr = vibeProp.value.getArray())
                                for (auto& s : *arr)
                                    if (auto* sObj = s.getDynamicObject())
                                        stages.push_back(parseStage(*sObj));
                        }
                    }
                }
            }

            return d;
        }();
        return data;
    }

    // Same as the web app's axisDistance with a partial center: an axis the
    // variant doesn't specify adds no distance.
    float distance(const AxisScores& a, const Variant& v, const std::vector<Axis>& axes)
    {
        float sumSq = 0.0f;
        for (auto axis : axes)
        {
            if (! v.hasCenter[(size_t) axis])
                continue;
            const float diff = a[axis] - v.center[axis];
            sumSq += diff * diff;
        }
        return std::sqrt(sumSq);
    }
}

juce::String GHSChainVariants::trackTypeKey(TrackType t)
{
    switch (t)
    {
        case TrackType::Drums:      return "drums";
        case TrackType::Bass:       return "bass";
        case TrackType::Guitar:     return "guitar";
        case TrackType::Keys:       return "keys";
        case TrackType::Atmosphere: return "atmosphere";
        case TrackType::Vocals:     return "vocals";
    }
    return "drums";
}

std::optional<GHSChainVariants::TrackType> GHSChainVariants::trackTypeFromKey(const juce::String& key)
{
    for (auto t : { TrackType::Drums, TrackType::Bass, TrackType::Guitar,
                    TrackType::Keys, TrackType::Atmosphere, TrackType::Vocals })
        if (trackTypeKey(t) == key)
            return t;
    return std::nullopt;
}

juce::String GHSChainVariants::vibeLabel(const juce::String& vibeId)
{
    auto& labels = getData().vibeLabels;
    auto it = labels.find(vibeId);
    return it != labels.end() ? it->second : vibeId;
}

std::vector<GHSChainVariants::BuiltStage> GHSChainVariants::buildChain(TrackType type, const AxisScores& axes)
{
    auto& data = getData();
    const auto key = trackTypeKey(type);

    if (auto it = data.slotChains.find(key); it != data.slotChains.end())
    {
        std::vector<BuiltStage> result;
        int number = 1;
        for (auto& slot : it->second)
        {
            if (! slot.include.evaluate(axes))
                continue;

            const Variant* best = &slot.variants.front();
            float bestDist = std::numeric_limits<float>::infinity();
            for (auto& v : slot.variants)
            {
                const float d = distance(axes, v, slot.axes);
                if (d < bestDist)
                {
                    bestDist = d;
                    best = &v;
                }
            }

            BuiltStage stage = best->stage;
            stage.name = juce::String(number++) + ". " + stage.name;
            result.push_back(std::move(stage));
        }
        return result;
    }

    if (auto it = data.vibeChains.find(key); it != data.vibeChains.end())
    {
        if (auto vit = it->second.find(GHSChainAxes::nearestVibe(axes)); vit != it->second.end())
            return vit->second;
    }

    return {};
}
