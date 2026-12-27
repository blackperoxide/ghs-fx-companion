#include "PluginEditor.h"
#include "CloudFile.h"
#include "PluginScanning.h"
#include "PluginDatabase.h"
#include "StudioEngine.h"
#include "BinaryData.h"
#include <algorithm>
#include <cstring>

namespace
{
    std::optional<juce::WebBrowserComponent::Resource> makeResource(const char* data, int size, const char* mime)
    {
        std::vector<std::byte> bytes((size_t) size);
        std::memcpy(bytes.data(), data, (size_t) size);
        return juce::WebBrowserComponent::Resource { std::move(bytes), juce::String(mime) };
    }

    // The whole file goes to the page in one piece (the page scheme can't seek), so keep it reasonable.
    constexpr juce::int64 maxVideoBytes = 400LL * 1024 * 1024;

    juce::var videoInfo(const juce::String& id)
    {
        const auto f = RiffHouse::videoFor(id);
        if (f == juce::File()) return {};
        auto* o = new juce::DynamicObject();
        o->setProperty("name", f.getFileName());
        o->setProperty("found", f.existsAsFile());
        o->setProperty("tooBig", f.getSize() > maxVideoBytes);
        return juce::var(o);
    }

    juce::var toVarArray(const juce::StringArray& strings)
    {
        juce::Array<juce::var> result;
        for (auto& s : strings)
            result.add(s);
        return result;
    }
}

// ============================================================================

GHSFXCompanionEditor::GHSFXCompanionEditor(GHSFXCompanionProcessor& p)
    : juce::AudioProcessorEditor(&p), ghsProcessor(p)
{
    allScannedPlugins = ghsProcessor.loadKnownPlugins();
    std::sort(allScannedPlugins.begin(), allScannedPlugins.end(),
              [](const juce::PluginDescription& a, const juce::PluginDescription& b)
              {
                  return a.name.compareIgnoreCase(b.name) < 0;
              });

    auto options = juce::WebBrowserComponent::Options{}
        .withNativeIntegrationEnabled()
        .withResourceProvider([this](const juce::String& url) { return getResource(url); })
        .withNativeFunction("getState",
            [this](const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleGetState());
            })
        .withNativeFunction("searchPlugins",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleSearchPlugins(args));
            })
        .withNativeFunction("loadPluginIntoSlot",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                handleLoadPluginIntoSlot(args, completion);
            })
        .withNativeFunction("unloadSlot",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleUnloadSlot(args));
            })
        .withNativeFunction("moveSlot",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleMoveSlot(args));
            })
        .withNativeFunction("toggleBypass",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleToggleBypass(args));
            })
        .withNativeFunction("toggleSlotMidi",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleToggleSlotMidi(args));
            })
        .withNativeFunction("toggleSlotMidSide",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleToggleSlotMidSide(args));
            })
        .withNativeFunction("setSlotLane",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                if (args.size() >= 2 && juce::isPositiveAndBelow((int) args[0], GHSFXCompanionProcessor::maxChainSlots))
                    *ghsProcessor.getSlotLaneParameter((int) args[0])
                        = juce::jlimit(0, GHSFXCompanionProcessor::maxParallelLanes, (int) args[1]);
                completion({});
            })
        .withNativeFunction("setLaneGain",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                if (args.size() >= 2 && juce::isPositiveAndBelow((int) args[0], GHSFXCompanionProcessor::maxParallelLanes))
                    *ghsProcessor.getLaneGainParameter((int) args[0]) = (float) (double) args[1];
                completion({});
            })
        .withNativeFunction("setParallelDry",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                if (args.size() >= 1)
                    *ghsProcessor.getParallelDryParameter() = (float) (double) args[0];
                completion({});
            })
        .withNativeFunction("setSlotSidechainEnabled",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                if (args.size() < 2 || !juce::isPositiveAndBelow((int) args[0], GHSFXCompanionProcessor::maxChainSlots))
                {
                    completion(false);
                    return;
                }
                const bool ok = ghsProcessor.setSlotSidechainEnabled((int) args[0], (bool) args[1]);
                if (!ok)
                    emitToast("That plugin wouldn't accept a sidechain input here.", "error");
                completion(ok);
            })
        .withNativeFunction("refreshPluginScan",
            [this](const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleRefreshPluginScan());
            })
        .withNativeFunction("savePreset",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                handleSavePreset(args, completion);
            })
        .withNativeFunction("loadPreset",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                handleLoadPreset(args, completion);
            })
        .withNativeFunction("deletePreset",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                completion(handleDeletePreset(args));
            })
        .withNativeFunction("importRecipe",
            [this](const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                handleImportRecipe();
                completion({});
            })
        .withNativeFunction("vcImportReference",
            [this](const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                handleImportVocalChainReference(completion);
            })
        .withNativeFunction("startToneCapture",
            [this](const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                handleStartToneCapture();
                completion({});
            })
        .withNativeFunction("stopToneCaptureAndAnalyze",
            [this](const juce::Array<juce::var>&, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                handleStopToneCaptureAndAnalyze(completion);
            })
        .withNativeFunction("openHostedEditor",
            [this](const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
            {
                handleOpenHostedEditor(args);
                completion({});
            });
    addRiffHouseFunctions(options);
    addStudioFunctions(options);
    addVisualsFunctions(options);
    addConsole1Functions(options);
    addVoiceFunctions(options);
    addFlipFunctions(options);
    addChordFunctions(options);
    addMidiLinkFunctions(options);

    webView = std::make_unique<SinglePageBrowser>(options);
    addAndMakeVisible(*webView);
    webView->goToURL(juce::WebBrowserComponent::getResourceProviderRoot());

    setResizable(true, true);
    setSize(1100, 720);
    startTimerHz(30);

    // Opening a GHS window is the natural "I'm working on this track now" signal:
    // this instance takes over the Console 1 (device input + ring/LED feedback).
    ghsProcessor.getConsole1().takeControl();
    ghsProcessor.getMidiLink().claim(&ghsProcessor); // pedals drive this instance now
    ghsProcessor.getRemote().claim(&ghsProcessor);   // so does the phone (and it starts, if it was on)
}

GHSFXCompanionEditor::~GHSFXCompanionEditor()
{
    hostedEditorWindow.reset();
    if (visualsWindow != nullptr)
        visualsWindow->clearContentComponent(); // non-owned - don't let its destructor touch webView
    visualsWindow.reset();
}

void GHSFXCompanionEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colours::black);
}

void GHSFXCompanionEditor::resized()
{
    // Fullscreen owns the webview's bounds while active - don't fight it.
    if (webView != nullptr && !visualsFullscreen)
        webView->setBounds(getLocalBounds());
}

void GHSFXCompanionEditor::timerCallback()
{
    webView->emitEventIfBrowserIsVisible("rhLive", ghsProcessor.getRiffHouse().getLiveState());

    // A MIDI-learned scene trigger lands here (never written from the audio thread).
    if (const int pending = ghsProcessor.getVisuals().consumePendingSceneIndex(); pending >= 0)
        *ghsProcessor.getVisualSceneParameter() = pending;
    webView->emitEventIfBrowserIsVisible("vzLive", ghsProcessor.getVisuals().getLiveState());
    webView->emitEventIfBrowserIsVisible("c1Live", ghsProcessor.getConsole1().getLiveState());
    webView->emitEventIfBrowserIsVisible("voiceLive", ghsProcessor.getVoice().getLiveState());
    webView->emitEventIfBrowserIsVisible("flipLive", ghsProcessor.getFlip().getLiveState());
    webView->emitEventIfBrowserIsVisible("chordsLive", ghsProcessor.getChords().getLiveState());
    if (++midiLinkTickDivider % 6 == 0) // 5 Hz is plenty for "heard: CC 20"
        webView->emitEventIfBrowserIsVisible("mlLive", ghsProcessor.getMidiLink().getLiveState());

    if (!ghsProcessor.isCapturingTone() || ++toneTickDivider % 6 != 0)
        return;

    juce::DynamicObject::Ptr payload = new juce::DynamicObject();
    payload->setProperty("seconds", ghsProcessor.getToneCaptureSeconds());
    webView->emitEventIfBrowserIsVisible("toneCaptureTick", juce::var(payload.get()));
}

// ============================== Resources ===================================

std::optional<juce::WebBrowserComponent::Resource> GHSFXCompanionEditor::getResource(const juce::String& url)
{
    auto path = url == "/" ? juce::String("index.html") : url.fromFirstOccurrenceOf("/", false, false);

    if (path == "index.html")
        return makeResource(BinaryData::index_html, BinaryData::index_htmlSize, "text/html");
    if (path == "style.css")
        return makeResource(BinaryData::style_css, BinaryData::style_cssSize, "text/css");
    if (path == "app.js")
        return makeResource(BinaryData::app_js, BinaryData::app_jsSize, "text/javascript");
    // Only the video the user chose for a chart: the page sends the chart's id, never a path.
    if (path.startsWith("rhvideo/"))
    {
        const auto f = RiffHouse::videoFor(juce::URL::removeEscapeChars(path.fromFirstOccurrenceOf("/", false, false)));
        juce::FileInputStream in(f);
        if (!f.existsAsFile() || !in.openedOk() || in.getTotalLength() > maxVideoBytes) return std::nullopt;
        std::vector<std::byte> bytes((size_t) in.getTotalLength());
        if (in.read(bytes.data(), (int) bytes.size()) != (int) bytes.size()) return std::nullopt;
        return juce::WebBrowserComponent::Resource { std::move(bytes), f.hasFileExtension("mov") ? "video/quicktime" : "video/mp4" };
    }
    if (path == "rh-lesson.js")
        return makeResource(BinaryData::rhlesson_js, BinaryData::rhlesson_jsSize, "text/javascript");
    if (path == "rh-coach.js")
        return makeResource(BinaryData::rhcoach_js, BinaryData::rhcoach_jsSize, "text/javascript");
    if (path == "rh-stage.js")
        return makeResource(BinaryData::rhstage_js, BinaryData::rhstage_jsSize, "text/javascript");
    if (path == "rh-3d.js")
        return makeResource(BinaryData::rh3d_js, BinaryData::rh3d_jsSize, "text/javascript");
    if (path == "three.module.min.js")
        return makeResource(BinaryData::three_module_min_js, BinaryData::three_module_min_jsSize, "text/javascript");
    if (path == "riffhouse.js")
        return makeResource(BinaryData::riffhouse_js, BinaryData::riffhouse_jsSize, "text/javascript");
    if (path == "rh-timing.js")
        return makeResource(BinaryData::rhtiming_js, BinaryData::rhtiming_jsSize, "text/javascript");
    if (path == "riffhouse.css")
        return makeResource(BinaryData::riffhouse_css, BinaryData::riffhouse_cssSize, "text/css");
    if (path == "routine.js")
        return makeResource(BinaryData::routine_js, BinaryData::routine_jsSize, "text/javascript");
    if (path == "routine.css")
        return makeResource(BinaryData::routine_css, BinaryData::routine_cssSize, "text/css");
    if (path == "studio.js")
        return makeResource(BinaryData::studio_js, BinaryData::studio_jsSize, "text/javascript");
    if (path == "studio-lattice.js")
        return makeResource(BinaryData::studiolattice_js, BinaryData::studiolattice_jsSize, "text/javascript");
    if (path == "studio.css")
        return makeResource(BinaryData::studio_css, BinaryData::studio_cssSize, "text/css");
    if (path == "visuals.js")
        return makeResource(BinaryData::visuals_js, BinaryData::visuals_jsSize, "text/javascript");
    if (path == "visuals.css")
        return makeResource(BinaryData::visuals_css, BinaryData::visuals_cssSize, "text/css");
    if (path == "console1.js")
        return makeResource(BinaryData::console1_js, BinaryData::console1_jsSize, "text/javascript");
    if (path == "console1-automap.js")
        return makeResource(BinaryData::console1automap_js, BinaryData::console1automap_jsSize, "text/javascript");
    if (path == "console1.css")
        return makeResource(BinaryData::console1_css, BinaryData::console1_cssSize, "text/css");
    if (path == "voice.js")
        return makeResource(BinaryData::voice_js, BinaryData::voice_jsSize, "text/javascript");
    if (path == "voice.css")
        return makeResource(BinaryData::voice_css, BinaryData::voice_cssSize, "text/css");
    if (path == "launchpad.js")
        return makeResource(BinaryData::launchpad_js, BinaryData::launchpad_jsSize, "text/javascript");
    if (path == "launchpad.css")
        return makeResource(BinaryData::launchpad_css, BinaryData::launchpad_cssSize, "text/css");

    return std::nullopt;
}

// ============================== Native functions ============================

const juce::PluginDescription* GHSFXCompanionEditor::findKnownPluginByIdentifier(const juce::String& identifier)
{
    for (auto& desc : allScannedPlugins)
        if (desc.createIdentifierString() == identifier)
            return &desc;
    return nullptr;
}

void GHSFXCompanionEditor::emitToast(const juce::String& text, const juce::String& tone)
{
    juce::DynamicObject::Ptr payload = new juce::DynamicObject();
    payload->setProperty("text", text);
    payload->setProperty("tone", tone);
    webView->emitEventIfBrowserIsVisible("toast", juce::var(payload.get()));
}

juce::var GHSFXCompanionEditor::handleGetState()
{
    juce::DynamicObject::Ptr obj = new juce::DynamicObject();

    juce::Array<juce::var> slots;
    for (int i = 0; i < GHSFXCompanionProcessor::maxChainSlots; ++i)
    {
        juce::DynamicObject::Ptr slot = new juce::DynamicObject();
        slot->setProperty("index", i);

        auto* plugin = ghsProcessor.getPluginInSlot(i);
        slot->setProperty("name", plugin != nullptr ? juce::var(plugin->getName()) : juce::var());
        slot->setProperty("format", plugin != nullptr
                                         ? juce::var(plugin->getPluginDescription().pluginFormatName)
                                         : juce::var());
        slot->setProperty("bypassed", ghsProcessor.getSlotBypassParameter(i)->get());
        slot->setProperty("midiEnabled", ghsProcessor.getSlotMidiEnabledParameter(i)->get());
        slot->setProperty("midSide", ghsProcessor.getSlotMidSideParameter(i)->get());
        slot->setProperty("lane", ghsProcessor.getSlotLaneParameter(i)->getIndex());
        slot->setProperty("hasSidechainBus", ghsProcessor.slotHasSidechainInput(i));
        slot->setProperty("sidechain", ghsProcessor.isSlotSidechainEnabled(i));

        slots.add(juce::var(slot.get()));
    }
    obj->setProperty("slots", slots);

    juce::DynamicObject::Ptr parallel = new juce::DynamicObject();
    juce::Array<juce::var> laneGains;
    for (int lane = 0; lane < GHSFXCompanionProcessor::maxParallelLanes; ++lane)
        laneGains.add(ghsProcessor.getLaneGainParameter(lane)->get());
    parallel->setProperty("laneGains", laneGains);
    parallel->setProperty("dry", ghsProcessor.getParallelDryParameter()->get());
    obj->setProperty("parallel", juce::var(parallel.get()));

    obj->setProperty("presets", toVarArray(ghsProcessor.getChainPresetNames()));

    obj->setProperty("scanCount", allScannedPlugins.size());
    auto lastScan = GHSPluginScanning::getLastScanTime();
    obj->setProperty("scanAgo", lastScan != juce::Time()
                                     ? juce::var((juce::Time::getCurrentTime() - lastScan).getApproximateDescription())
                                     : juce::var(juce::String()));

    obj->setProperty("capturing", ghsProcessor.isCapturingTone());
    obj->setProperty("captureSeconds", ghsProcessor.getToneCaptureSeconds());

    return juce::var(obj.get());
}

juce::var GHSFXCompanionEditor::handleSearchPlugins(const juce::Array<juce::var>& args)
{
    const juce::String query = args.size() > 0 ? args[0].toString() : juce::String();

    juce::Array<juce::var> results;
    for (auto& desc : allScannedPlugins)
    {
        bool matches = query.isEmpty()
                       || desc.name.containsIgnoreCase(query)
                       || desc.manufacturerName.containsIgnoreCase(query);

        auto* dbEntry = GHSPluginDatabase::lookupPlugin(desc.name);
        if (!matches && dbEntry != nullptr)
        {
            matches = dbEntry->category.containsIgnoreCase(query)
                      || dbEntry->subcategory.containsIgnoreCase(query)
                      || dbEntry->tags.containsIgnoreCase(query);
        }

        if (!matches)
            continue;

        juce::DynamicObject::Ptr obj = new juce::DynamicObject();
        obj->setProperty("identifier", desc.createIdentifierString());
        obj->setProperty("name", desc.name);
        obj->setProperty("manufacturer", desc.manufacturerName);
        obj->setProperty("format", desc.pluginFormatName);
        obj->setProperty("category", dbEntry != nullptr ? juce::var(dbEntry->category) : juce::var(juce::String()));
        results.add(juce::var(obj.get()));

        if (results.size() >= 200) // bound the payload for a very large scanned library
            break;
    }

    return juce::var(results);
}

void GHSFXCompanionEditor::handleLoadPluginIntoSlot(const juce::Array<juce::var>& args,
                                                      juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    if (args.size() < 2)
    {
        completion(false);
        return;
    }

    const int slotIndex = (int) args[0];
    const auto identifier = args[1].toString();

    auto* desc = findKnownPluginByIdentifier(identifier);
    if (desc == nullptr)
    {
        juce::DynamicObject::Ptr result = new juce::DynamicObject();
        result->setProperty("success", false);
        result->setProperty("error", "Plugin not found in the scanned list.");
        completion(juce::var(result.get()));
        return;
    }

    ghsProcessor.loadPluginIntoSlot(slotIndex, *desc, [completion](const juce::String& error)
    {
        juce::DynamicObject::Ptr result = new juce::DynamicObject();
        result->setProperty("success", error.isEmpty());
        result->setProperty("error", error);
        completion(juce::var(result.get()));
    });
}

juce::var GHSFXCompanionEditor::handleUnloadSlot(const juce::Array<juce::var>& args)
{
    if (args.size() < 1)
        return {};

    ghsProcessor.unloadSlot((int) args[0]);
    return {};
}

juce::var GHSFXCompanionEditor::handleMoveSlot(const juce::Array<juce::var>& args)
{
    if (args.size() < 2)
        return {};

    ghsProcessor.moveSlot((int) args[0], (int) args[1]);
    return {};
}

juce::var GHSFXCompanionEditor::handleToggleBypass(const juce::Array<juce::var>& args)
{
    if (args.size() < 1)
        return {};

    auto* param = ghsProcessor.getSlotBypassParameter((int) args[0]);
    *param = !param->get();
    return {};
}

juce::var GHSFXCompanionEditor::handleToggleSlotMidi(const juce::Array<juce::var>& args)
{
    if (args.size() < 1)
        return {};

    auto* param = ghsProcessor.getSlotMidiEnabledParameter((int) args[0]);
    *param = !param->get();
    return {};
}

juce::var GHSFXCompanionEditor::handleToggleSlotMidSide(const juce::Array<juce::var>& args)
{
    if (args.size() < 1)
        return {};

    auto* param = ghsProcessor.getSlotMidSideParameter((int) args[0]);
    *param = !param->get();
    return {};
}

juce::var GHSFXCompanionEditor::handleRefreshPluginScan()
{
    allScannedPlugins = ghsProcessor.loadKnownPlugins();
    std::sort(allScannedPlugins.begin(), allScannedPlugins.end(),
              [](const juce::PluginDescription& a, const juce::PluginDescription& b)
              {
                  return a.name.compareIgnoreCase(b.name) < 0;
              });

    juce::DynamicObject::Ptr result = new juce::DynamicObject();
    result->setProperty("count", allScannedPlugins.size());
    return juce::var(result.get());
}

void GHSFXCompanionEditor::handleSavePreset(const juce::Array<juce::var>& args,
                                             juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    const bool success = args.size() > 0 && ghsProcessor.saveChainPreset(args[0].toString());

    juce::DynamicObject::Ptr result = new juce::DynamicObject();
    result->setProperty("success", success);
    completion(juce::var(result.get()));
}

void GHSFXCompanionEditor::handleLoadPreset(const juce::Array<juce::var>& args,
                                             juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    if (args.size() < 1)
    {
        completion(false);
        return;
    }

    ghsProcessor.loadChainPreset(args[0].toString(), [completion]
    {
        juce::DynamicObject::Ptr result = new juce::DynamicObject();
        result->setProperty("success", true);
        completion(juce::var(result.get()));
    });
}

juce::var GHSFXCompanionEditor::handleDeletePreset(const juce::Array<juce::var>& args)
{
    const bool success = args.size() > 0 && ghsProcessor.deleteChainPreset(args[0].toString());

    juce::DynamicObject::Ptr result = new juce::DynamicObject();
    result->setProperty("success", success);
    return juce::var(result.get());
}

void GHSFXCompanionEditor::handleImportRecipe()
{
    recipeFileChooser = std::make_unique<juce::FileChooser>(
        "Import Chain Recipe (.ghsrecipe.json, from the GHS FX Chain Builder website)",
        juce::File(), "*.json");

    recipeFileChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this](const juce::FileChooser& fc)
        {
            auto file = fc.getResult();
            if (!file.existsAsFile())
                return;

            auto matches = GHSRecipeImport::loadAndMatch(file, allScannedPlugins, GHSFXCompanionProcessor::maxChainSlots);

            if (matches.isEmpty())
            {
                emitToast("Couldn't read a recipe from \"" + file.getFileName() + "\".", "error");
                return;
            }

            auto unmatchedNames = std::make_shared<juce::StringArray>();
            int matchedCount = 0;
            for (auto& m : matches)
            {
                if (m.matched)
                    ++matchedCount;
                else
                    unmatchedNames->add(m.stageName);
            }

            if (matchedCount == 0)
            {
                emitToast("None of that recipe's plugins were found in your library.", "error");
                return;
            }

            auto remaining = std::make_shared<int>(matchedCount);
            for (int slotIndex = 0; slotIndex < matches.size(); ++slotIndex)
            {
                auto& m = matches.getReference(slotIndex);
                if (!m.matched)
                    continue;

                ghsProcessor.loadPluginIntoSlot(slotIndex, m.description,
                    [this, remaining, unmatchedNames, matchedCount](const juce::String&)
                    {
                        if (--(*remaining) <= 0)
                        {
                            juce::DynamicObject::Ptr payload = new juce::DynamicObject();
                            payload->setProperty("matchedCount", matchedCount);
                            payload->setProperty("unmatchedNames", toVarArray(*unmatchedNames));
                            webView->emitEventIfBrowserIsVisible("recipeImported", juce::var(payload.get()));
                        }
                    });
            }
        });
}

void GHSFXCompanionEditor::handleStartToneCapture()
{
    ghsProcessor.startToneCapture();
}

void GHSFXCompanionEditor::handleStopToneCaptureAndAnalyze(juce::WebBrowserComponent::NativeFunctionCompletion completion)
{

    ghsProcessor.stopToneCaptureAndAnalyze(
        [this, completion](std::vector<GHSToneRecommendation::SuggestedStage> stages, juce::String nearestVibeLabel)
        {
            // Same "next empty slot in order" assignment the old auto-load used -
            // computed here so the frontend's Load/Load All buttons can just pass
            // the target slot straight back into loadPluginIntoSlot.
            juce::Array<int> emptySlots;
            for (int i = 0; i < GHSFXCompanionProcessor::maxChainSlots; ++i)
                if (ghsProcessor.getPluginInSlot(i) == nullptr)
                    emptySlots.add(i);

            int slotCursor = 0;
            juce::Array<juce::var> stagesVar;

            for (auto& stage : stages)
            {
                juce::DynamicObject::Ptr stageObj = new juce::DynamicObject();
                stageObj->setProperty("name", stage.name);
                stageObj->setProperty("role", stage.role);
                stageObj->setProperty("note", stage.note);

                juce::Array<juce::var> optionsVar;
                bool hasOwned = false;
                for (auto& opt : stage.options)
                {
                    juce::DynamicObject::Ptr optObj = new juce::DynamicObject();
                    optObj->setProperty("brand", opt.brand);
                    optObj->setProperty("plugin", opt.plugin);
                    optObj->setProperty("tip", opt.tip);
                    optObj->setProperty("owned", opt.owned);
                    if (opt.owned)
                    {
                        optObj->setProperty("identifier", opt.description.createIdentifierString());
                        hasOwned = true;
                    }
                    optionsVar.add(juce::var(optObj.get()));
                }
                stageObj->setProperty("options", optionsVar);
                stageObj->setProperty("targetSlotIndex", (hasOwned && slotCursor < emptySlots.size())
                                                              ? juce::var(emptySlots[slotCursor++])
                                                              : juce::var());

                stagesVar.add(juce::var(stageObj.get()));
            }

            juce::DynamicObject::Ptr payload = new juce::DynamicObject();
            payload->setProperty("nearestVibe", nearestVibeLabel);
            payload->setProperty("stages", stagesVar);
            completion(juce::var(payload.get()));
        });
}

void GHSFXCompanionEditor::handleImportVocalChainReference(juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    vocalChainFileChooser = std::make_unique<juce::FileChooser>(
        "Import Vocal Chain (.json, from tools/vocal_chain_suggest.py)",
        juce::File(), "*.json");

    vocalChainFileChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this, completion](const juce::FileChooser& fc)
        {
            auto file = fc.getResult();
            if (!file.existsAsFile())
            {
                completion({});
                return;
            }

            auto stages = GHSVocalChainImport::loadAndConvert(file, allScannedPlugins);
            if (stages.empty())
            {
                emitToast("Couldn't read a vocal chain suggestion from \"" + file.getFileName() + "\".", "error");
                completion({});
                return;
            }

            // Same "next empty slot in order" assignment stopToneCaptureAndAnalyze
            // uses, so the frontend's Load/Load All buttons work identically.
            juce::Array<int> emptySlots;
            for (int i = 0; i < GHSFXCompanionProcessor::maxChainSlots; ++i)
                if (ghsProcessor.getPluginInSlot(i) == nullptr)
                    emptySlots.add(i);

            int slotCursor = 0;
            juce::Array<juce::var> stagesVar;

            for (auto& stage : stages)
            {
                juce::DynamicObject::Ptr stageObj = new juce::DynamicObject();
                stageObj->setProperty("name", stage.name);
                stageObj->setProperty("role", stage.role);
                stageObj->setProperty("note", stage.note);

                juce::Array<juce::var> optionsVar;
                bool hasOwned = false;
                for (auto& opt : stage.options)
                {
                    juce::DynamicObject::Ptr optObj = new juce::DynamicObject();
                    optObj->setProperty("brand", opt.brand);
                    optObj->setProperty("plugin", opt.plugin);
                    optObj->setProperty("tip", opt.tip);
                    optObj->setProperty("owned", opt.owned);
                    if (opt.owned)
                    {
                        optObj->setProperty("identifier", opt.description.createIdentifierString());
                        hasOwned = true;
                    }
                    optionsVar.add(juce::var(optObj.get()));
                }
                stageObj->setProperty("options", optionsVar);
                stageObj->setProperty("targetSlotIndex", (hasOwned && slotCursor < emptySlots.size())
                                                              ? juce::var(emptySlots[slotCursor++])
                                                              : juce::var());

                stagesVar.add(juce::var(stageObj.get()));
            }

            juce::DynamicObject::Ptr payload = new juce::DynamicObject();
            payload->setProperty("sourceLabel", "Reference match (DiffVox)");
            payload->setProperty("stages", stagesVar);
            completion(juce::var(payload.get()));
        });
}

void GHSFXCompanionEditor::handleOpenHostedEditor(const juce::Array<juce::var>& args)
{
    if (args.size() < 1)
        return;

    const int slotIndex = (int) args[0];
    auto* hosted = ghsProcessor.getPluginInSlot(slotIndex);
    if (hosted == nullptr)
        return;

    auto* editorComponent = hosted->createEditorIfNeeded();
    if (editorComponent == nullptr)
        return;

    hostedEditorWindow = std::make_unique<HostedEditorWindow>(hosted->getName(), [this] { hostedEditorWindow.reset(); });
    hostedEditorWindow->setUsingNativeTitleBar(true);
    hostedEditorWindow->setContentOwned(editorComponent, true);
    hostedEditorWindow->setResizable(false, false);
    hostedEditorWindow->setVisible(true);
    hostedEditorWindow->centreAroundComponent(this, editorComponent->getWidth(), editorComponent->getHeight());
}

// ============================== Riff House ==================================

juce::WebBrowserComponent::Options& GHSFXCompanionEditor::addRiffHouseFunctions(juce::WebBrowserComponent::Options& options)
{
    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;
    auto& rh = ghsProcessor.getRiffHouse();
    auto arg = [](Args a, int i, juce::var fallback) { return i < a.size() ? a[i] : fallback; };

    options = options
        .withNativeFunction("rhRigInfo", [this, &rh](Args, Done done)
        {
            auto* info = new juce::DynamicObject();
            info->setProperty("rate", ghsProcessor.getSampleRate());
            info->setProperty("frames", ghsProcessor.getBlockSize());
            info->setProperty("external", rh.isMonitoringExternally());
            done(juce::var(info));
        })
        .withNativeFunction("rhLaunchRocksmith", [](Args args, Done done)
        {
            // Never accept a URL, path or command from the web view.
            const auto choice = args.isEmpty() ? juce::String() : args[0].toString();
            if (choice == "steam")
            {
                done(juce::URL("steam://run/221680").launchInDefaultBrowser()
                     ? "Sent launch request to Steam." : "Could not open Steam.");
                return;
            }
           #if JUCE_MAC
            if (choice == "mac" || choice == "learn")
            {
                const auto name = choice == "mac" ? "RS Re-ARMed.app" : "RS Re-ARMed Learn & Play.app";
                const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
                for (const auto& folder : { home.getChildFile("Applications"), juce::File("/Applications") })
                {
                    const auto app = folder.getChildFile(name);
                    if (! app.getChildFile("Contents/Info.plist").existsAsFile()) continue;
                    done(app.startAsProcess() ? "Requested app launch." : "Launch failed. Try opening the app in Finder.");
                    return;
                }
                done("App not found in Applications. Build your edition first or open it manually.");
                return;
            }
           #endif
            done("Unavailable on this platform.");
        })
        .withNativeFunction("rhSaveThat", [&rh, arg](Args a, Done done) { done(rh.saveThat((double) arg(a, 0, 60.0), (double) arg(a, 1, 90.0))); })
        .withNativeFunction("rhCaptureWave", [&rh, arg](Args a, Done done) { done(rh.getCaptureWave((int) arg(a, 0, 800))); })
        .withNativeFunction("rhExportLoop", [&rh, arg](Args a, Done done) { done(rh.exportLoop(arg(a, 0, 0.0), arg(a, 1, 0.0), arg(a, 2, 90.0))); })
        .withNativeFunction("rhExportSlices", [&rh, arg](Args a, Done done) { done(rh.exportSlices(arg(a, 0, 0.0), arg(a, 1, 0.0), arg(a, 2, 5.0), arg(a, 3, 90.0))); })
        .withNativeFunction("rhListCharts", [&rh](Args, Done done) { done(rh.listCharts()); })
        .withNativeFunction("rhLoadChart", [&rh, arg](Args a, Done done) { rh.loadChartAsync(arg(a, 0, "").toString(), (bool) arg(a, 1, false), (double) arg(a, 2, 1.0), done); })
        .withNativeFunction("rhTransport", [&rh, arg](Args a, Done done) { rh.setTransport((bool) arg(a, 0, false), (double) arg(a, 1, 0.0), (float) (double) arg(a, 2, 0.8)); done({}); })
        .withNativeFunction("rhSetRate", [&rh, arg](Args a, Done done) { rh.setRateAsync((double) arg(a, 0, 1.0), [done] { done({}); }); })
        .withNativeFunction("rhMix", [&rh, arg](Args a, Done done) { rh.setMix((float) (double) arg(a, 0, 1.0), (float) (double) arg(a, 1, 1.0), (float) (double) arg(a, 2, 0.0)); done({}); })
        .withNativeFunction("rhGuideTone", [&rh, arg](Args a, Done done) { rh.setGuideTone((float) (double) arg(a, 0, 0.35), (float) (double) arg(a, 1, 0.5), (float) (double) arg(a, 2, 0.2)); done({}); })
        .withNativeFunction("rhGuideNotes", [&rh, arg](Args a, Done done) { rh.setGuideNotes(arg(a, 0, {})); done({}); })
        .withNativeFunction("rhPluck", [&rh, arg](Args a, Done done) { rh.pluck((int) arg(a, 0, 0), (float) (double) arg(a, 1, 60.0), (int) arg(a, 2, 0)); done({}); })
        .withNativeFunction("rhLessonLoad", [arg](Args a, Done done) { done(RiffHouse::loadLesson(arg(a, 0, "").toString())); })
        .withNativeFunction("rhLessonSave", [arg](Args a, Done done) { done(RiffHouse::saveLesson(arg(a, 0, "").toString(), arg(a, 1, "").toString())); })
        .withNativeFunction("rhVideoInfo", [arg](Args a, Done done) { done(videoInfo(arg(a, 0, "").toString())); })
        .withNativeFunction("rhVideoClear", [arg](Args a, Done done) { done(RiffHouse::setVideoFor(arg(a, 0, "").toString(), {})); })
        .withNativeFunction("rhVideoPick", [this, arg](Args a, Done done)
        {
            const auto id = arg(a, 0, "").toString();
            riffFileChooser = std::make_unique<juce::FileChooser>("Choose the video for this song",
                juce::File::getSpecialLocation(juce::File::userMoviesDirectory), "*.mp4;*.mov;*.m4v");
            riffFileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [id, done](const juce::FileChooser& fc)
                {
                    if (fc.getResult() == juce::File()) { done({}); return; }
                    RiffHouse::setVideoFor(id, fc.getResult());
                    done(videoInfo(id));
                });
        })
        .withNativeFunction("rhMonitorExternally", [&rh, arg](Args a, Done done) { rh.setMonitorExternally((bool) arg(a, 0, false)); done({}); })
        .withNativeFunction("rhSetParam", [this, arg](Args a, Done done)
        {
            // hardware knob -> hosted plugin parameter (MIDI learn lives in the UI)
            if (auto* p = ghsProcessor.getPluginInSlot((int) arg(a, 0, 0)))
            {
                auto params = p->getParameters();
                const int idx = (int) arg(a, 1, 0);
                if (juce::isPositiveAndBelow(idx, params.size()))
                    params[idx]->setValueNotifyingHost((float) (double) arg(a, 2, 0.0));
            }
            done({});
        })
        .withNativeFunction("rhParamList", [this, arg](Args a, Done done)
        {
            juce::Array<juce::var> names;
            if (auto* p = ghsProcessor.getPluginInSlot((int) arg(a, 0, 0)))
                for (auto* prm : p->getParameters()) names.add(prm->getName(40));
            done(names);
        })
        // ---- Routine tab: practice log + journal, stored as plain files in ~/Music/GHS/RiffHouse/Journal ----
        .withNativeFunction("rhJournalLoad", [](Args, Done done)
        {
            const auto f = RiffHouse::journalFolder().getChildFile("journal.json");
            done(f.existsAsFile() ? f.loadFileAsString() : juce::String());
        })
        .withNativeFunction("rhJournalSave", [arg](Args a, Done done)
        {
            // Atomic write (temp file + rename) and a rolling backup, so a crash or a closed DAW never costs an entry.
            const auto text = arg(a, 0, "").toString();
            auto* o = new juce::DynamicObject();
            const auto f = RiffHouse::journalFolder().getChildFile("journal.json");
            if (text.isEmpty()) { o->setProperty("ok", false); done(juce::var(o)); return; }
            if (f.existsAsFile()) f.copyFileTo(RiffHouse::journalFolder().getChildFile("journal.backup.json"));
            juce::TemporaryFile tf(f);
            const bool ok = tf.getFile().replaceWithText(text) && tf.overwriteTargetFileWithTemporary();
            o->setProperty("ok", ok);
            o->setProperty("path", f.getFullPathName());
            done(juce::var(o));
        })
        .withNativeFunction("rhJournalExport", [arg](Args a, Done done)
        {
            // Human-readable copies (Markdown) for the "what the program was like" record.
            const auto name = juce::File::createLegalFileName(arg(a, 0, "Program-Log.md").toString());
            const auto f = RiffHouse::journalFolder().getChildFile(name.isEmpty() ? juce::String("Program-Log.md") : name);
            auto* o = new juce::DynamicObject();
            o->setProperty("ok", f.replaceWithText(arg(a, 1, "").toString()));
            o->setProperty("path", f.getFullPathName());
            done(juce::var(o));
        })
        // Riff House bests (stars, sections): ~/Music/GHS/RiffHouse/stats.json, same safe write as the journal.
        .withNativeFunction("rhStatsLoad", [](Args, Done done)
        {
            const auto f = RiffHouse::rootFolder().getChildFile("stats.json");
            done(f.existsAsFile() ? f.loadFileAsString() : juce::String());
        })
        .withNativeFunction("rhStatsSave", [arg](Args a, Done done)
        {
            const auto text = arg(a, 0, "").toString();
            const auto f = RiffHouse::rootFolder().getChildFile("stats.json");
            bool ok = text.isNotEmpty();
            if (ok)
            {
                if (f.existsAsFile()) f.copyFileTo(f.getSiblingFile("stats.backup.json"));
                juce::TemporaryFile tf(f);
                ok = tf.getFile().replaceWithText(text) && tf.overwriteTargetFileWithTemporary();
            }
            auto* o = new juce::DynamicObject();
            o->setProperty("ok", ok);
            done(juce::var(o));
        })
        .withNativeFunction("rhJournalReveal", [](Args, Done done) { RiffHouse::journalFolder().startAsProcess(); done({}); })
        .withNativeFunction("rhRevealInbox", [](Args, Done done) { RiffHouse::inboxFolder().startAsProcess(); done({}); })
        .withNativeFunction("rhImport", [this](Args a, Done done)
        {
            // kind: "file" (audio or MIDI), "folder" (song folder from tools/riffhouse_import.py),
            // or "arrangement" (Rocksmith-style arrangement XML - a file or a folder of them)
            const auto kind = a.size() > 0 ? a[0].toString() : juce::String("file");
            const auto instrument = a.size() > 1 ? a[1].toString() : juce::String("guitar");
            if (kind == "arrangement")
            {
                riffFileChooser = std::make_unique<juce::FileChooser>(
                    "Choose an arrangement XML (or the folder holding a song's XML files)",
                    juce::File::getSpecialLocation(juce::File::userMusicDirectory), "*.xml");
                riffFileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                                 | juce::FileBrowserComponent::canSelectDirectories,
                    [this, done](const juce::FileChooser& fc)
                    {
                        const auto f = fc.getResult();
                        if (f == juce::File()) { done({}); return; }
                        ghsProcessor.getRiffHouse().importArrangementAsync(f, done);
                    });
                return;
            }
            const bool folder = kind == "folder";
            riffFileChooser = std::make_unique<juce::FileChooser>(
                folder ? "Choose a Riff House song folder" : "Choose a song, stem, video or MIDI file",
                juce::File::getSpecialLocation(juce::File::userMusicDirectory),
                folder ? juce::String() : juce::String("*.wav;*.aif;*.aiff;*.flac;*.mp3;*.m4a;*.ogg;*.mid;*.midi;*.mp4;*.mov;*.m4v"));
            const int flags = juce::FileBrowserComponent::openMode
                              | (folder ? juce::FileBrowserComponent::canSelectDirectories : juce::FileBrowserComponent::canSelectFiles);
            riffFileChooser->launchAsync(flags, [this, done, folder, instrument](const juce::FileChooser& fc)
            {
                auto f = fc.getResult();
                auto& engine = ghsProcessor.getRiffHouse();
                if (f == juce::File()) { done({}); return; }
                if (folder) engine.importSongFolderAsync(f, done);
                else if (f.hasFileExtension("mid;midi")) done(engine.importMidi(f, instrument));
                else engine.importAudioAsync(f, instrument, done);
            });
        });
    return options;
}

// ============================== Studio launchpad =============================
// File work lives in Source/StudioEngine.*; these are thin wrappers for the webview.

juce::WebBrowserComponent::Options& GHSFXCompanionEditor::addStudioFunctions(juce::WebBrowserComponent::Options& options)
{
    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;
    auto arg = [](Args a, int i, juce::var fallback) { return i < a.size() ? a[i] : fallback; };

    options = options
        .withNativeFunction("stLoadConfig", [](Args, Done done) { done(Studio::loadConfig()); })
        .withNativeFunction("stSaveConfig", [arg](Args a, Done done) { done(Studio::saveConfig(arg(a, 0, "").toString())); })
        .withNativeFunction("stListSongs", [](Args, Done done) { done(Studio::listSongs()); })
        .withNativeFunction("stCreateSong", [arg](Args a, Done done)
            { done(Studio::createSong(arg(a, 0, "").toString(), (double) arg(a, 1, 0.0), arg(a, 2, "").toString())); })
        .withNativeFunction("stUpdateSong", [arg](Args a, Done done)
            { done(Studio::updateSong(arg(a, 0, "").toString(), arg(a, 1, "{}").toString())); })
        .withNativeFunction("stScanDrop", [](Args, Done done) { done(Studio::scanDrop()); })
        .withNativeFunction("stStartSession", [arg](Args a, Done done)
            { done(Studio::startSession(arg(a, 0, "").toString(), arg(a, 1, "").toString(), arg(a, 2, "").toString())); })
        .withNativeFunction("stOpen", [arg](Args a, Done done) { done(Studio::openPath(arg(a, 0, "").toString())); })
        .withNativeFunction("stReveal", [arg](Args a, Done done) { done(Studio::revealPath(arg(a, 0, "").toString())); })
        .withNativeFunction("stOpenUrl", [arg](Args a, Done done) { done(Studio::openUrl(arg(a, 0, "").toString())); })
        .withNativeFunction("stExists", [arg](Args a, Done done) { done(Studio::pathExists(arg(a, 0, "").toString())); })
        .withNativeFunction("stPickTemplate", [this, arg](Args a, Done done)
        {
            // kind: "file" (also picks packages like .logicx / .als) or "folder"
            const bool folder = arg(a, 0, "file").toString() == "folder";
            studioFileChooser = std::make_unique<juce::FileChooser>(
                folder ? "Choose a template folder" : "Choose a DAW template (Logic, Ableton, Luna ...)",
                juce::File::getSpecialLocation(juce::File::userDocumentsDirectory));
            const int flags = juce::FileBrowserComponent::openMode
                              | (folder ? juce::FileBrowserComponent::canSelectDirectories : juce::FileBrowserComponent::canSelectFiles);
            studioFileChooser->launchAsync(flags, [done](const juce::FileChooser& fc)
            {
                const auto f = fc.getResult();
                done(f == juce::File() ? juce::String() : f.getFullPathName());
            });
        });
    return options;
}

// ============================== Visuals ======================================

juce::WebBrowserComponent::Options& GHSFXCompanionEditor::addVisualsFunctions(juce::WebBrowserComponent::Options& options)
{
    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;

    options = options
        .withNativeFunction("vzGetParams", [this](Args, Done done) { done(handleVzGetParams()); })
        .withNativeFunction("vzSetParam", [this](Args a, Done done) { handleVzSetParam(a); done({}); })
        .withNativeFunction("vzMidiLearn", [this](Args a, Done done) { handleVzMidiLearn(a); done({}); })
        .withNativeFunction("vzClearBinding", [this](Args a, Done done) { handleVzClearBinding(a); done({}); })
        .withNativeFunction("vzEnterFullscreen", [this](Args, Done done) { handleVzEnterFullscreen(); done({}); })
        .withNativeFunction("vzExitFullscreen", [this](Args, Done done) { handleVzExitFullscreen(); done({}); });
    return options;
}

juce::var GHSFXCompanionEditor::handleVzGetParams()
{
    auto* o = new juce::DynamicObject();
    o->setProperty("intensity", (double) ghsProcessor.getVisualIntensityParameter()->get());
    o->setProperty("palette", ghsProcessor.getVisualPaletteParameter()->getIndex());
    o->setProperty("scene", ghsProcessor.getVisualSceneParameter()->getIndex());

    juce::Array<juce::var> paletteNames, sceneNames;
    for (auto& s : ghsProcessor.getVisualPaletteParameter()->choices) paletteNames.add(s);
    for (auto& s : ghsProcessor.getVisualSceneParameter()->choices) sceneNames.add(s);
    o->setProperty("paletteNames", paletteNames);
    o->setProperty("sceneNames", sceneNames);
    return juce::var(o);
}

void GHSFXCompanionEditor::handleVzSetParam(const juce::Array<juce::var>& args)
{
    if (args.size() < 2) return;
    const auto name = args[0].toString();
    if (name == "intensity") *ghsProcessor.getVisualIntensityParameter() = (float) (double) args[1];
    else if (name == "palette") *ghsProcessor.getVisualPaletteParameter() = (int) args[1];
    else if (name == "scene") *ghsProcessor.getVisualSceneParameter() = (int) args[1];
}

void GHSFXCompanionEditor::handleVzMidiLearn(const juce::Array<juce::var>& args)
{
    ghsProcessor.getVisuals().armMidiLearn(args.size() > 0 ? (int) args[0] : -1);
}

void GHSFXCompanionEditor::handleVzClearBinding(const juce::Array<juce::var>& args)
{
    if (args.size() > 0)
        ghsProcessor.getVisuals().clearBinding((int) args[0]);
}

void GHSFXCompanionEditor::handleVzEnterFullscreen()
{
    if (visualsFullscreen || webView == nullptr) return;
    visualsFullscreen = true;

    visualsWindow = std::make_unique<VisualsWindow>([this] { handleVzExitFullscreen(); });
    removeChildComponent(webView.get());
    visualsWindow->setContentNonOwned(webView.get(), false);
    visualsWindow->setUsingNativeTitleBar(false);
    visualsWindow->setResizable(false, false);

    // Prefer a non-primary display (the projector/second-monitor use case).
    const auto& displays = juce::Desktop::getInstance().getDisplays();
    const auto* primary = displays.getPrimaryDisplay();
    const auto* target = primary;
    for (auto& d : displays.displays)
    {
        if (&d != primary) { target = &d; break; }
    }

    if (target != nullptr)
        visualsWindow->setBounds(target->totalArea);
    visualsWindow->setVisible(true);
    visualsWindow->setFullScreen(true);
}

void GHSFXCompanionEditor::handleVzExitFullscreen()
{
    if (!visualsFullscreen) return;
    visualsFullscreen = false;

    if (visualsWindow != nullptr)
        visualsWindow->clearContentComponent(); // non-owned - webView survives
    visualsWindow.reset();

    addAndMakeVisible(*webView);
    resized();
}

// ============================== Console 1 ====================================

juce::WebBrowserComponent::Options& GHSFXCompanionEditor::addConsole1Functions(juce::WebBrowserComponent::Options& options)
{
    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;
    auto arg = [](Args a, int i, juce::var fallback) { return i < a.size() ? a[i] : fallback; };
    auto& c1 = ghsProcessor.getConsole1();

    // Everything the engine can answer by itself goes through one dispatcher
    // (Console1::Engine::invoke), shared with the headless UI test server.
    for (const auto& fnName : Console1::Engine::bridgeFunctionNames())
        options = options.withNativeFunction(fnName, [&c1, fnName](Args a, Done done) { done(c1.invoke(fnName, a)); });

    options = options
        .withNativeFunction("c1RevealProfiles", [](Args, Done done)
            {
                auto folder = Console1::Engine::profilesFolder();
                folder.createDirectory();
                folder.revealToUser();
                done({});
            })
        .withNativeFunction("c1OpenEditor", [this, arg](Args a, Done done)
            {
                handleOpenHostedEditor(juce::Array<juce::var> { arg(a, 0, 0) });
                done({});
            });
    return options;
}

// ============================== Voice ======================================

juce::WebBrowserComponent::Options& GHSFXCompanionEditor::addVoiceFunctions(juce::WebBrowserComponent::Options& options)
{
    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;

    options = options
        .withNativeFunction("vcGetParams", [this](Args, Done done) { done(handleVcGetParams()); })
        .withNativeFunction("vcSetParam", [this](Args a, Done done) { handleVcSetParam(a); done({}); })
        .withNativeFunction("vcSetTargetSlot", [this](Args a, Done done) { handleVcSetTargetSlot(a); done({}); });
    return options;
}

juce::var GHSFXCompanionEditor::handleVcGetParams()
{
    auto* o = new juce::DynamicObject();
    o->setProperty("enabled", ghsProcessor.getVoiceEnabledParameter()->get());
    o->setProperty("sensitivity", (double) ghsProcessor.getVoiceSensitivityParameter()->get());
    o->setProperty("targetSlot", ghsProcessor.getVoice().getTargetSlot());
    o->setProperty("midiChannel", ghsProcessor.getVoice().getMidiChannel());

    juce::Array<juce::var> slots;
    for (int i = 0; i < GHSFXCompanionProcessor::maxChainSlots; ++i)
    {
        auto* s = new juce::DynamicObject();
        s->setProperty("index", i);
        if (auto* p = ghsProcessor.getPluginInSlot(i))
            s->setProperty("name", p->getName());
        else
            s->setProperty("name", juce::var());
        slots.add(juce::var(s));
    }
    o->setProperty("slots", slots);
    return juce::var(o);
}

void GHSFXCompanionEditor::handleVcSetParam(const juce::Array<juce::var>& args)
{
    if (args.size() < 2) return;
    const auto name = args[0].toString();
    if (name == "enabled") *ghsProcessor.getVoiceEnabledParameter() = (bool) args[1];
    else if (name == "sensitivity") *ghsProcessor.getVoiceSensitivityParameter() = (float) (double) args[1];
    else if (name == "midiChannel") ghsProcessor.getVoice().setMidiChannel((int) args[1]);
}

void GHSFXCompanionEditor::handleVcSetTargetSlot(const juce::Array<juce::var>& args)
{
    if (args.size() < 1) return;
    ghsProcessor.getVoice().setTargetSlot((int) args[0]);
}

// ============================== Chords ======================================

namespace
{
    juce::Array<int> toIntArray(const juce::var& v)
    {
        juce::Array<int> out;
        if (auto* arr = v.getArray())
            for (const auto& item : *arr)
                out.add((int) item);
        return out;
    }
}

juce::WebBrowserComponent::Options& GHSFXCompanionEditor::addChordFunctions(juce::WebBrowserComponent::Options& options)
{
    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;

    options = options
        .withNativeFunction("chGetState", [this](Args, Done done) { done(handleChGetState()); })
        .withNativeFunction("chSetSettings", [this, &chords = ghsProcessor.getChords()](Args a, Done done)
        {
            if (a.size() >= 1)
                chords.setSettings(Chords::withChanges(chords.getSettings(), a[0]));
            done(handleChGetState());
        })
        .withNativeFunction("chSetTargetSlot", [&chords = ghsProcessor.getChords()](Args a, Done done)
        {
            if (a.size() >= 1) chords.setTargetSlot((int) a[0]);
            done({});
        })
        .withNativeFunction("chSetOneFinger", [&chords = ghsProcessor.getChords()](Args a, Done done)
        {
            if (a.size() >= 1) chords.setOneFinger((bool) a[0]);
            done({});
        })
        .withNativeFunction("chPadDown", [&chords = ghsProcessor.getChords()](Args a, Done done) { if (a.size() >= 1) chords.padDown((int) a[0]); done({}); })
        .withNativeFunction("chPadUp", [&chords = ghsProcessor.getChords()](Args a, Done done) { if (a.size() >= 1) chords.padUp((int) a[0]); done({}); })
        .withNativeFunction("chAllOff", [&chords = ghsProcessor.getChords()](Args, Done done) { chords.allOff(); done({}); })
        .withNativeFunction("chPlayProgression", [&chords = ghsProcessor.getChords()](Args a, Done done)
        {
            if (a.size() >= 1)
                chords.playProgression(toIntArray(a[0]), a.size() >= 2 ? (int) a[1] : 1);
            done({});
        })
        .withNativeFunction("chStopProgression", [&chords = ghsProcessor.getChords()](Args, Done done) { chords.stopProgression(); done({}); })
        .withNativeFunction("chImportLibrary", [this](Args, Done done) { handleChImportLibrary(std::move(done)); })
        .withNativeFunction("chApplyDetected", [this, &chords = ghsProcessor.getChords()](Args a, Done done)
        {
            // Chords found by Flip > Find chords: set the key, map them onto pads.
            auto result = chords.applyDetectedChords(a.size() > 0 ? a[0] : juce::var());
            if (auto* o = result.getDynamicObject())
                o->setProperty("state", handleChGetState());
            done(result);
        })
        .withNativeFunction("chClearLibrary", [this, &chords = ghsProcessor.getChords()](Args, Done done) { chords.clearLibrary(); done(handleChGetState()); })
        .withNativeFunction("chRemoveLibraryPad", [this, &chords = ghsProcessor.getChords()](Args a, Done done)
        {
            if (a.size() >= 1) chords.removeLibraryPad((int) a[0]);
            done(handleChGetState());
        })
        .withNativeFunction("chExportMidi", [this, &chords = ghsProcessor.getChords()](Args a, Done done)
        {
            juce::File file;
            if (a.size() >= 1)
                file = chords.exportMidi(toIntArray(a[0]), a.size() >= 2 ? (int) a[1] : 1,
                                         a.size() >= 3 ? a[2].toString() : juce::String());
            if (file == juce::File())
                emitToast("Couldn't write the MIDI file.", "error");
            else
                emitToast("Saved " + file.getFileName() + " - drag it into your DAW.");
            done(file == juce::File() ? juce::var() : juce::var(file.getFullPathName()));
        });
    return options;
}

void GHSFXCompanionEditor::handleChImportLibrary(juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    // Point it at a chord pack's MIDI files (several at once is fine).
    chordFileChooser = std::make_unique<juce::FileChooser>(
        "Import chords from MIDI files",
        juce::File::getSpecialLocation(juce::File::userMusicDirectory),
        "*.mid;*.midi");

    chordFileChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
            | juce::FileBrowserComponent::canSelectMultipleItems,
        [this, completion](const juce::FileChooser& chooser)
        {
            const auto files = chooser.getResults();
            if (!files.isEmpty())
            {
                const int added = ghsProcessor.getChords().importLibrary(files);
                if (added > 0)
                    emitToast("Added " + juce::String(added) + (added == 1 ? " chord" : " chords") + " to your Library pads.");
                else
                    emitToast("No new chords found there (or the 16 Library pads are full).", "error");
            }
            completion(handleChGetState());
        });
}

juce::var GHSFXCompanionEditor::handleChGetState()
{
    auto state = ghsProcessor.getChords().getState();
    juce::Array<juce::var> slots;
    for (int i = 0; i < GHSFXCompanionProcessor::maxChainSlots; ++i)
    {
        auto* s = new juce::DynamicObject();
        s->setProperty("index", i);
        if (auto* p = ghsProcessor.getPluginInSlot(i))
            s->setProperty("name", p->getName());
        else
            s->setProperty("name", juce::var());
        slots.add(juce::var(s));
    }
    if (auto* obj = state.getDynamicObject())
        obj->setProperty("slots", slots);
    return state;
}

// ============================== MIDI Link ===================================

juce::WebBrowserComponent::Options& GHSFXCompanionEditor::addMidiLinkFunctions(juce::WebBrowserComponent::Options& options)
{
    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;

    options = options
        .withNativeFunction("mlGetState", [this](Args, Done done) { done(handleMlGetState()); })
        .withNativeFunction("mlSetDevices", [this](Args a, Done done)
        {
            ghsProcessor.getMidiLink().setDevices(a.size() > 0 ? a[0].toString() : juce::String(),
                                                  a.size() > 1 ? a[1].toString() : juce::String());
            done(handleMlGetState());
        })
        .withNativeFunction("rmGetStatus", [this](Args, Done done) { done(ghsProcessor.getRemote().getStatus()); })
        .withNativeFunction("rmSetEnabled", [this](Args a, Done done)
        {
            auto& remote = ghsProcessor.getRemote();
            if (a.size() > 0 && (bool) a[0])
            {
                remote.claim(&ghsProcessor);
                remote.setEnabled(true);
            }
            else
            {
                remote.setEnabled(false);
            }
            done(remote.getStatus());
        })
        .withNativeFunction("rmNewCode", [this](Args, Done done) { ghsProcessor.getRemote().newPairingCode(); done(ghsProcessor.getRemote().getStatus()); })
        .withNativeFunction("rmForget", [this](Args, Done done) { ghsProcessor.getRemote().forgetPhones(); done(ghsProcessor.getRemote().getStatus()); })
        .withNativeFunction("mlSetPlayInput", [this](Args a, Done done)
        {
            ghsProcessor.getMidiLink().setPlayInput(a.size() > 0 ? a[0].toString() : juce::String());
            done(handleMlGetState());
        })
        .withNativeFunction("mlLearn", [this](Args a, Done done)
        {
            const auto action = MidiLink::actionFromId(a.size() > 0 ? a[0].toString() : juce::String());
            if (action != MidiLink::Action::numActions)
                ghsProcessor.getMidiLink().startLearn(action, a.size() > 1 ? (int) a[1] : 0);
            done(handleMlGetState());
        })
        .withNativeFunction("mlCancelLearn", [this](Args, Done done) { ghsProcessor.getMidiLink().cancelLearn(); done(handleMlGetState()); })
        .withNativeFunction("mlRemoveMapping", [this](Args a, Done done)
        {
            if (a.size() > 0) ghsProcessor.getMidiLink().removeMapping((int) a[0]);
            done(handleMlGetState());
        })
        .withNativeFunction("mlSetKatana", [this](Args a, Done done)
        {
            std::array<int, MidiLink::numKatanaChannels> programs {};
            for (int i = 0; i < MidiLink::numKatanaChannels; ++i)
                programs[(size_t) i] = i;
            if (a.size() > 1)
                if (const auto* arr = a[1].getArray())
                    for (int i = 0; i < MidiLink::numKatanaChannels && i < arr->size(); ++i)
                        programs[(size_t) i] = (int) (*arr)[i];
            ghsProcessor.getMidiLink().setKatanaConfig(a.size() > 0 ? (int) a[0] : 1, programs);
            done(handleMlGetState());
        })
        .withNativeFunction("mlSendKatana", [this](Args a, Done done)
        {
            const bool sent = a.size() > 0 && ghsProcessor.getMidiLink().sendKatanaChannel((int) a[0]);
            if (!sent)
                emitToast("No MIDI output open - pick your amp's port under MIDI Link first.", "error");
            done(sent);
        })
        .withNativeFunction("mlLinkPreset", [this](Args a, Done done)
        {
            if (a.size() > 1) ghsProcessor.getMidiLink().linkPreset(a[0].toString(), (int) a[1]);
            done(handleMlGetState());
        });
    return options;
}

juce::var GHSFXCompanionEditor::handleMlGetState()
{
    auto state = ghsProcessor.getMidiLink().getState();
    if (auto* obj = state.getDynamicObject())
    {
        juce::Array<juce::var> presets;
        for (const auto& name : ghsProcessor.getChainPresetNames())
            presets.add(name);
        obj->setProperty("presets", presets);

        juce::Array<juce::var> slots;
        for (int i = 0; i < GHSFXCompanionProcessor::maxChainSlots; ++i)
        {
            auto* p = ghsProcessor.getPluginInSlot(i);
            slots.add(p != nullptr ? juce::var(p->getName()) : juce::var());
        }
        obj->setProperty("slots", slots);

        juce::Array<juce::var> pads;
        for (const auto& pad : *ghsProcessor.getChords().getState().getProperty("pads", juce::var()).getArray())
            pads.add(pad.getProperty("numeral", "").toString() + " " + pad.getProperty("name", "").toString());
        obj->setProperty("chordPads", pads);
    }
    return state;
}

// ============================== Flip ========================================

juce::WebBrowserComponent::Options& GHSFXCompanionEditor::addFlipFunctions(juce::WebBrowserComponent::Options& options)
{
    using Args = const juce::Array<juce::var>&;
    using Done = juce::WebBrowserComponent::NativeFunctionCompletion;

    options = options
        .withNativeFunction("flGetState", [this](Args, Done done) { done(ghsProcessor.getFlip().getLiveState()); })
        .withNativeFunction("flLoadFile", [this](Args, Done done) { handleFlLoadFile(done); })
        .withNativeFunction("flPress", [this](Args a, Done done) { handleFlPress(a, done); })
        .withNativeFunction("flTurn", [this](Args a, Done done) { handleFlTurn(a, done); })
        .withNativeFunction("flReverse", [this](Args, Done done) { handleFlReverse(done); })
        .withNativeFunction("flSetPitch", [this](Args a, Done done) { handleFlSetPitch(a, done); })
        .withNativeFunction("flSetFilter", [this](Args a, Done done) { handleFlSetFilter(a, done); })
        // Beat lock: these shape the next flip, so nothing you hear changes until you press.
        .withNativeFunction("flSetBeatLock", [this](Args a, Done done)
        {
            auto& flip = ghsProcessor.getFlip();
            flip.setBeatLock(a.size() > 0 && (bool) a[0], [&flip, done] { done(flip.getLiveState()); });
        })
        .withNativeFunction("flSetTempo", [this](Args a, Done done)
        {
            auto& flip = ghsProcessor.getFlip();
            flip.setTempo(a.size() > 0 ? (double) a[0] : 0.0, [&flip, done] { done(flip.getLiveState()); });
        })
        .withNativeFunction("flSetGrid", [this](Args a, Done done)
        {
            auto& flip = ghsProcessor.getFlip();
            flip.setStepsPerBeat(a.size() > 0 ? (int) a[0] : 2, [&flip, done] { done(flip.getLiveState()); });
        })
        .withNativeFunction("flSetFollow", [this](Args a, Done done)
        {
            auto& flip = ghsProcessor.getFlip();
            flip.setFollowSong(a.size() > 0 && (bool) a[0], [&flip, done] { done(flip.getLiveState()); });
        })
        .withNativeFunction("flSlice", [this](Args a, Done done)
        {
            ghsProcessor.getFlip().getSlices().trigger(a.size() > 0 ? (int) a[0] : -1);
            done({});
        })
        .withNativeFunction("flSetSlices", [this](Args a, Done done)
        {
            auto& flip = ghsProcessor.getFlip();
            if (a.size() > 0)
            {
                auto& s = flip.getSlices();
                s.setEnabled(a[0].getProperty("keys", s.isEnabled()));
                s.setMap(a[0].getProperty("map", s.getMap() == SlicePlayer::order ? "order" : "keys").toString() == "order"
                             ? SlicePlayer::order : SlicePlayer::keys);
                s.setHoldToPlay(a[0].getProperty("hold", s.getHoldToPlay()));
                s.restartOrder();
            }
            done(flip.getLiveState());
        })
        .withNativeFunction("flLockBar", [this](Args a, Done done)
        {
            auto& flip = ghsProcessor.getFlip();
            flip.setBarLocked(a.size() > 0 ? (int) a[0] : -1, a.size() > 1 && (bool) a[1], [&flip, done] { done(flip.getLiveState()); });
        })
        .withNativeFunction("flBack", [this](Args, Done done) { handleFlBack(done); })
        .withNativeFunction("flHeart", [this](Args, Done done) { handleFlHeart(done); })
        .withNativeFunction("flUnheart", [this](Args a, Done done) { handleFlUnheart(a); done({}); })
        .withNativeFunction("flLoadFromTray", [this](Args a, Done done) { handleFlLoadFromTray(a, done); })
        .withNativeFunction("flPlay", [this](Args, Done done) { ghsProcessor.getFlip().setPlaying(true); done({}); })
        .withNativeFunction("flStop", [this](Args, Done done) { ghsProcessor.getFlip().setPlaying(false); done({}); })
        .withNativeFunction("flExport", [this](Args, Done done) { handleFlExport(done); })
        .withNativeFunction("flFindChords", [this](Args, Done done)
        {
            ghsProcessor.getFlip().findChords([done](juce::var result) { done(result); });
        });
    return options;
}

void GHSFXCompanionEditor::handleFlLoadFile(juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    flipFileChooser = std::make_unique<juce::FileChooser>(
        "Load audio to flip", juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.m4a;*.ogg");

    flipFileChooser->launchAsync(
        juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this, completion](const juce::FileChooser& fc)
        {
            auto file = fc.getResult();
            if (!file.existsAsFile())
            {
                completion({});
                return;
            }

            ghsProcessor.getFlip().loadFile(file, [this, completion, file, fileName = file.getFileName()](bool ok, double lengthSeconds)
            {
                if (!ok)
                {
                    const bool stillInCloud = CloudFile::isPlaceholder(file);
                    emitToast(stillInCloud ? "\"" + fileName + "\" is only in iCloud and didn't download. Check the internet, then try again."
                                           : "Couldn't read \"" + fileName + "\" as audio.", "error");
                    completion({});
                    return;
                }
                juce::ignoreUnused(lengthSeconds);
                completion(ghsProcessor.getFlip().getLiveState());
            });
        });
}

void GHSFXCompanionEditor::handleFlPress(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    const auto profileId = args.size() > 0 ? args[0].toString() : juce::String("bounce");
    ghsProcessor.getFlip().flip(profileId, [this, completion] { completion(ghsProcessor.getFlip().getLiveState()); });
}

void GHSFXCompanionEditor::handleFlTurn(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    const auto point = args.size() > 0 ? args[0].toString() : juce::String("half");
    ghsProcessor.getFlip().turn(point, [this, completion] { completion(ghsProcessor.getFlip().getLiveState()); });
}

void GHSFXCompanionEditor::handleFlReverse(juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    ghsProcessor.getFlip().reverse([this, completion] { completion(ghsProcessor.getFlip().getLiveState()); });
}

void GHSFXCompanionEditor::handleFlSetPitch(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    const float semis = args.size() > 0 ? (float) (double) args[0] : 0.0f;
    ghsProcessor.getFlip().setPitchSemitones(semis, [this, completion] { completion(ghsProcessor.getFlip().getLiveState()); });
}

void GHSFXCompanionEditor::handleFlSetFilter(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    const auto type = args.size() > 0 ? args[0].toString() : juce::String("none");
    const float cutoff = args.size() > 1 ? (float) (double) args[1] : 2000.0f;
    ghsProcessor.getFlip().setFilter(type, cutoff, [this, completion] { completion(ghsProcessor.getFlip().getLiveState()); });
}

void GHSFXCompanionEditor::handleFlBack(juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    ghsProcessor.getFlip().back([this, completion] { completion(ghsProcessor.getFlip().getLiveState()); });
}

void GHSFXCompanionEditor::handleFlHeart(juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    ghsProcessor.getFlip().heartCurrent();
    completion({});
}

void GHSFXCompanionEditor::handleFlUnheart(const juce::Array<juce::var>& args)
{
    if (args.size() < 1) return;
    ghsProcessor.getFlip().unheart((int) args[0]);
}

void GHSFXCompanionEditor::handleFlLoadFromTray(const juce::Array<juce::var>& args, juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    const int index = args.size() > 0 ? (int) args[0] : -1;
    ghsProcessor.getFlip().loadFromTray(index, [this, completion] { completion(ghsProcessor.getFlip().getLiveState()); });
}

void GHSFXCompanionEditor::handleFlExport(juce::WebBrowserComponent::NativeFunctionCompletion completion)
{
    ghsProcessor.getFlip().exportCurrent([this, completion](juce::File file)
    {
        if (file == juce::File())
        {
            emitToast("Nothing to export yet.", "error");
            completion({});
            return;
        }
        emitToast("Exported \"" + file.getFileName() + "\".", "info");
        completion(juce::var(file.getFullPathName()));
    });
}
