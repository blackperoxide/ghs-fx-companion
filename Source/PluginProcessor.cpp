#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "PluginScanning.h"
#include "ChainPresets.h"
#include "ChainAxes.h"

namespace
{
    bool isValidSlot(int slotIndex)
    {
        return juce::isPositiveAndBelow(slotIndex, GHSFXCompanionProcessor::maxChainSlots);
    }

    constexpr float kMidSideNorm = 0.70710678f; // 1/sqrt(2), equal-power M/S matrix

    // In place on channels 0/1 only - callers guard on getNumChannels() == 2.
    void encodeMidSide(juce::AudioBuffer<float>& b) noexcept
    {
        auto* l = b.getWritePointer(0);
        auto* r = b.getWritePointer(1);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float mid = (l[i] + r[i]) * kMidSideNorm;
            const float side = (l[i] - r[i]) * kMidSideNorm;
            l[i] = mid;
            r[i] = side;
        }
    }

    void decodeMidSide(juce::AudioBuffer<float>& b) noexcept
    {
        auto* m = b.getWritePointer(0);
        auto* s = b.getWritePointer(1);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const float left = (m[i] + s[i]) * kMidSideNorm;
            const float right = (m[i] - s[i]) * kMidSideNorm;
            m[i] = left;
            s[i] = right;
        }
    }
}

GHSFXCompanionProcessor::GHSFXCompanionProcessor()
    : AudioProcessor(BusesProperties()
                          .withInput("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput("Output", juce::AudioChannelSet::stereo(), true))
{
    formatManager.addDefaultFormats();

    for (int i = 0; i < maxChainSlots; ++i)
    {
        auto* param = new juce::AudioParameterBool(
            { "slotBypass" + juce::String(i), 1 },
            "Slot " + juce::String(i + 1) + " Bypass",
            false);
        addParameter(param);
        chain[(size_t) i].bypassParam = param;

        // Default on, so a slot with no saved state behaves exactly like before
        // this parameter existed - every loaded slot sees the host's MIDI.
        auto* midiParam = new juce::AudioParameterBool(
            { "slotMidiEnabled" + juce::String(i), 1 },
            "Slot " + juce::String(i + 1) + " MIDI",
            true);
        addParameter(midiParam);
        chain[(size_t) i].midiEnabledParam = midiParam;

        auto* midSideParam = new juce::AudioParameterBool(
            { "slotMidSide" + juce::String(i), 1 },
            "Slot " + juce::String(i + 1) + " M/S",
            false);
        addParameter(midSideParam);
        chain[(size_t) i].midSideParam = midSideParam;
    }

    addParameter(visualIntensityParam = new juce::AudioParameterFloat(
        { "visualIntensity", 1 }, "Visual Intensity", 0.0f, 1.0f, 0.8f));
    addParameter(visualPaletteParam = new juce::AudioParameterChoice(
        { "visualPalette", 1 }, "Visual Palette",
        juce::StringArray { "Mono", "Neon", "Sunset", "Ice", "Fire" }, 0));
    addParameter(visualSceneParam = new juce::AudioParameterChoice(
        { "visualScene", 1 }, "Visual Scene",
        juce::StringArray { "Bars", "Radial", "Scope" }, 0));

    addParameter(voiceEnabledParam = new juce::AudioParameterBool(
        { "voiceEnabled", 1 }, "Voice Enabled", false));
    addParameter(voiceSensitivityParam = new juce::AudioParameterFloat(
        { "voiceSensitivity", 1 }, "Voice Sensitivity", 0.0f, 1.0f, 0.5f));

    Console1::Engine::Host c1Host;
    c1Host.numSlots = maxChainSlots;
    c1Host.pluginInSlot = [this](int s) { return isValidSlot(s) ? chain[(size_t) s].plugin.get() : nullptr; };
    c1Host.bypassForSlot = [this](int s) { return isValidSlot(s) ? chain[(size_t) s].bypassParam : nullptr; };
    console1 = std::make_unique<Console1::Engine>(std::move(c1Host));
}

GHSFXCompanionProcessor::~GHSFXCompanionProcessor()
{
    for (int i = 0; i < maxChainSlots; ++i)
        unloadSlot(i);
}

void GHSFXCompanionProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    currentBlockSize = samplesPerBlock;

    toneRecorder.prepare(sampleRate, juce::jmax(1, getMainBusNumInputChannels()));
    riffHouse.prepare(sampleRate, samplesPerBlock);
    visuals.prepare(sampleRate, samplesPerBlock);
    voice.prepare(sampleRate, samplesPerBlock, maxChainSlots);
    flip.prepare(sampleRate);

    for (auto& slot : chain)
    {
        if (slot.plugin != nullptr)
        {
            slot.plugin->setRateAndBufferSizeDetails(sampleRate, samplesPerBlock);
            slot.plugin->prepareToPlay(sampleRate, samplesPerBlock);
        }
    }
}

void GHSFXCompanionProcessor::releaseResources()
{
    for (auto& slot : chain)
        if (slot.plugin != nullptr)
            slot.plugin->releaseResources();
}

bool GHSFXCompanionProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto mainIn = layouts.getMainInputChannelSet();
    const auto mainOut = layouts.getMainOutputChannelSet();

    // Milestone 1: mono or stereo, input matching output. Covers DI/vocal/mono
    // tracks as well as stereo busses. Hosted plugins that change channel count
    // (e.g. mono-in/stereo-out widening) are a later problem.
    const bool isMonoToMono = mainIn == juce::AudioChannelSet::mono() && mainOut == juce::AudioChannelSet::mono();
    const bool isStereoToStereo = mainIn == juce::AudioChannelSet::stereo() && mainOut == juce::AudioChannelSet::stereo();

    return isMonoToMono || isStereoToStereo;
}

void GHSFXCompanionProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;

    // Captured before the chain touches it - the point is to characterize the
    // raw tone arriving on this track, not whatever the rack already does to it.
    toneRecorder.pushBlock(buffer);

    // Console 1 CCs routed by the DAW to this track (device input is handled off the
    // audio thread). Strips bound CCs so a hosted plugin's own MIDI learn can't double-react.
    console1->processHostMidi(midiMessages);

    riffHouse.processInput(buffer, midiMessages);

    // Voice-to-MIDI: tracks pitch pre-rack, same point RiffHouse analyses input,
    // and hands back whatever notes it decided on since the last block.
    voice.processInput(buffer, voiceEnabledParam->get(), voiceSensitivityParam->get());
    juce::MidiBuffer voiceMidi;
    voice.drainPendingMidiInto(voiceMidi);
    const int voiceTarget = voice.getTargetSlot();

    // Same audio buffer threaded through every non-empty, non-bypassed slot in
    // order - that's the whole chain. Empty slots and bypassed slots are
    // transparent. Each slot's own "MIDI" toggle decides whether it sees the
    // host's incoming MIDI (a MIDI keyboard, a MIDI guitar controller, anything
    // the DAW routes to this track) - on by default, so several slots can play
    // together off one external controller, or just one if the rest are
    // turned off. The slot Voice targets also gets Voice's own generated notes
    // merged in, regardless of that toggle - Voice's notes aren't host MIDI.
    for (int i = 0; i < maxChainSlots; ++i)
    {
        auto& slot = chain[(size_t) i];
        if (slot.plugin == nullptr || slot.bypassParam->get())
            continue;

        const bool wantsHostMidi = slot.midiEnabledParam->get();
        const bool isVoiceTarget = (i == voiceTarget && voiceMidi.getNumEvents() > 0);
        const bool wantsMidSide = slot.midSideParam->get() && buffer.getNumChannels() == 2;

        if (wantsMidSide)
            encodeMidSide(buffer);

        if (wantsHostMidi && isVoiceTarget)
        {
            juce::MidiBuffer merged;
            merged.addEvents(midiMessages, 0, buffer.getNumSamples(), 0);
            merged.addEvents(voiceMidi, 0, buffer.getNumSamples(), 0);
            slot.plugin->processBlock(buffer, merged);
        }
        else if (wantsHostMidi)
        {
            slot.plugin->processBlock(buffer, midiMessages);
        }
        else if (isVoiceTarget)
        {
            slot.plugin->processBlock(buffer, voiceMidi);
        }
        else
        {
            juce::MidiBuffer none;
            slot.plugin->processBlock(buffer, none);
        }

        if (wantsMidSide)
            decodeMidSide(buffer);
    }

    // Monitoring through Apollo Console (Unison / zero latency)? Then the DAW must not
    // hear the input again - output only the backing so nothing doubles or flams.
    if (riffHouse.isMonitoringExternally())
        buffer.clear();

    // Backing track for Riff House goes in after the rack, so it never colours the tone.
    riffHouse.renderBacking(buffer);

    // Flip's preview playback, same additive spot as the Riff House backing track.
    flip.renderPreview(buffer);

    // Visuals reacts to the final signal actually heard (post-rack, post-backing),
    // not the dry input toneRecorder/riffHouse characterize above.
    if (auto* playHead = getPlayHead())
    {
        if (const auto pos = playHead->getPosition())
            visuals.setTransportInfo(pos->getIsPlaying(), pos->getBpm().orFallback(120.0), pos->getPpqPosition().orFallback(0.0));
    }
    visuals.processInput(buffer, midiMessages);
}

juce::AudioProcessorEditor* GHSFXCompanionProcessor::createEditor()
{
    return new GHSFXCompanionEditor(*this);
}

juce::Array<juce::PluginDescription> GHSFXCompanionProcessor::loadKnownPlugins()
{
    juce::Array<juce::PluginDescription> found;

    knownPlugins.clear();
    if (GHSPluginScanning::loadCachedList(knownPlugins))
        found = knownPlugins.getTypes();

    return found;
}

void GHSFXCompanionProcessor::loadPluginIntoSlot(int slotIndex,
                                                  const juce::PluginDescription& description,
                                                  std::function<void(const juce::String&)> onComplete,
                                                  bool notifyController)
{
    // Must run on the message thread - createPluginInstanceAsync requires it,
    // and the callback below is guaranteed to also land back on it.
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    jassert(isValidSlot(slotIndex));

    formatManager.createPluginInstanceAsync(
        description,
        currentSampleRate,
        currentBlockSize,
        [this, slotIndex, onComplete, notifyController, pluginName = description.name](std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& error)
        {
            if (instance == nullptr)
            {
                if (onComplete)
                    onComplete(error.isNotEmpty() ? error : "Failed to load plugin");
                return;
            }

            auto& slot = chain[(size_t) slotIndex];

            // Release the old plugin directly rather than via unloadSlot(): that would
            // also tell Console 1 the slot emptied and drop mappings a session restore
            // just put back. slotLoaded() below handles the "different plugin" case.
            if (slot.plugin != nullptr)
            {
                slot.plugin->releaseResources();
                slot.plugin.reset();
            }
            slot.plugin = std::move(instance);

            const auto requiredIns = getMainBusNumInputChannels();
            const auto requiredOuts = getMainBusNumOutputChannels();

            // setPlayConfigDetails() only jassert()s on failure - a no-op in release
            // builds - so a plugin that can't actually match our bus layout (e.g. a
            // stereo-only plugin hosted on a mono track) would otherwise be left half
            // negotiated and silently used anyway, feeding it a buffer with fewer
            // channels than it thinks it has. Confirmed this is what let a stereo-only
            // plugin get "loaded" onto a mono track and then crash creating its editor.
            slot.plugin->setPlayConfigDetails(requiredIns, requiredOuts, currentSampleRate, currentBlockSize);

            if (slot.plugin->getTotalNumInputChannels() != requiredIns
                || slot.plugin->getTotalNumOutputChannels() != requiredOuts)
            {
                slot.plugin.reset();
                if (notifyController)
                    console1->slotUnloaded(slotIndex);

                if (onComplete)
                    onComplete(pluginName + " doesn't support "
                               + (requiredIns == 1 ? juce::String("mono") : juce::String("stereo"))
                               + " tracks.");
                return;
            }

            slot.plugin->prepareToPlay(currentSampleRate, currentBlockSize);

            // New plugin in this slot: old knob mappings no longer mean anything here.
            // Pulls in this plugin's saved Console 1 profile if there is one.
            if (notifyController)
                console1->slotLoaded(slotIndex);

            if (onComplete)
                onComplete({});
        });
}

void GHSFXCompanionProcessor::unloadSlot(int slotIndex)
{
    jassert(isValidSlot(slotIndex));
    auto& slot = chain[(size_t) slotIndex];

    if (slot.plugin != nullptr)
    {
        slot.plugin->releaseResources();
        slot.plugin.reset();
        if (console1 != nullptr)
            console1->slotUnloaded(slotIndex);
    }
}

void GHSFXCompanionProcessor::moveSlot(int fromIndex, int toIndex)
{
    jassert(isValidSlot(fromIndex) && isValidSlot(toIndex));
    if (fromIndex == toIndex)
        return;

    auto& from = chain[(size_t) fromIndex];
    auto& to = chain[(size_t) toIndex];

    std::swap(from.plugin, to.plugin);

    // The bypass parameters themselves keep a fixed identity per slot index (hosts
    // rely on that), so swap the values they hold rather than the parameter objects.
    const bool fromBypassed = from.bypassParam->get();
    *from.bypassParam = to.bypassParam->get();
    *to.bypassParam = fromBypassed;

    console1->slotsSwapped(fromIndex, toIndex); // mappings follow their plugin
}

juce::AudioPluginInstance* GHSFXCompanionProcessor::getPluginInSlot(int slotIndex) const
{
    jassert(isValidSlot(slotIndex));
    return chain[(size_t) slotIndex].plugin.get();
}

juce::AudioParameterBool* GHSFXCompanionProcessor::getSlotBypassParameter(int slotIndex) const
{
    jassert(isValidSlot(slotIndex));
    return chain[(size_t) slotIndex].bypassParam;
}

juce::AudioParameterBool* GHSFXCompanionProcessor::getSlotMidiEnabledParameter(int slotIndex) const
{
    jassert(isValidSlot(slotIndex));
    return chain[(size_t) slotIndex].midiEnabledParam;
}

juce::AudioParameterBool* GHSFXCompanionProcessor::getSlotMidSideParameter(int slotIndex) const
{
    jassert(isValidSlot(slotIndex));
    return chain[(size_t) slotIndex].midSideParam;
}

juce::ValueTree GHSFXCompanionProcessor::chainStateToValueTree()
{
    juce::ValueTree state("GHSFXCompanionState");

    for (int i = 0; i < maxChainSlots; ++i)
    {
        auto& slot = chain[(size_t) i];
        if (slot.plugin == nullptr)
            continue;

        juce::ValueTree slotState("Slot");
        slotState.setProperty("index", i, nullptr);
        slotState.setProperty("identifier", slot.plugin->getPluginDescription().createIdentifierString(), nullptr);
        slotState.setProperty("bypass", slot.bypassParam->get(), nullptr);
        slotState.setProperty("midiEnabled", slot.midiEnabledParam->get(), nullptr);
        slotState.setProperty("midSide", slot.midSideParam->get(), nullptr);

        juce::MemoryBlock hostedState;
        slot.plugin->getStateInformation(hostedState);
        slotState.setProperty("pluginState", hostedState.toBase64Encoding(), nullptr);

        state.addChild(slotState, -1, nullptr);
    }

    juce::ValueTree visualsState("VisualsState");
    visualsState.setProperty("intensity", visualIntensityParam->get(), nullptr);
    visualsState.setProperty("palette", visualPaletteParam->getIndex(), nullptr);
    visualsState.setProperty("scene", visualSceneParam->getIndex(), nullptr);
    visualsState.setProperty("midiLearn", juce::JSON::toString(visuals.getMidiLearnState()), nullptr);
    state.addChild(visualsState, -1, nullptr);

    juce::ValueTree console1State("Console1State");
    console1State.setProperty("json", juce::JSON::toString(console1->toVar()), nullptr);
    state.addChild(console1State, -1, nullptr);

    juce::ValueTree voiceState("VoiceState");
    voiceState.setProperty("json", juce::JSON::toString(voice.toVar()), nullptr);
    state.addChild(voiceState, -1, nullptr);

    return state;
}

void GHSFXCompanionProcessor::applyChainStateValueTree(const juce::ValueTree& state, std::function<void()> onAllSlotsLoaded)
{
    if (!state.isValid() || state.getNumChildren() == 0)
    {
        if (onAllSlotsLoaded)
            onAllSlotsLoaded();
        return;
    }

    if (const auto visualsState = state.getChildWithName("VisualsState"); visualsState.isValid())
    {
        *visualIntensityParam = (float) visualsState.getProperty("intensity", 0.8);
        *visualPaletteParam = (int) visualsState.getProperty("palette", 0);
        *visualSceneParam = (int) visualsState.getProperty("scene", 0);
        visuals.setMidiLearnState(juce::JSON::parse(visualsState.getProperty("midiLearn", "{}").toString()));
    }

    // Console 1 mappings reference slots + parameter ids, resolved lazily, so they can be
    // restored before the plugins finish loading. Without saved mappings (older sessions
    // and presets), each loaded slot pulls its plugin's profile like a fresh load would.
    const auto console1State = state.getChildWithName("Console1State");
    const bool hasConsole1State = console1State.isValid();
    if (hasConsole1State)
        console1->fromVar(juce::JSON::parse(console1State.getProperty("json", "{}").toString()));

    if (const auto voiceState = state.getChildWithName("VoiceState"); voiceState.isValid())
        voice.fromVar(juce::JSON::parse(voiceState.getProperty("json", "{}").toString()));

    auto known = loadKnownPlugins();

    // Loads for every slot in this state run concurrently (each is its own async
    // createPluginInstanceAsync call); onAllSlotsLoaded fires once every one of
    // them has called back, whether matched, failed, or skipped.
    auto remaining = std::make_shared<int>(state.getNumChildren());
    auto finishOne = [remaining, onAllSlotsLoaded]
    {
        if (--(*remaining) <= 0 && onAllSlotsLoaded)
            onAllSlotsLoaded();
    };

    for (const auto& slotState : state)
    {
        // VisualsState (handled above) is a sibling child of the Slot entries this
        // loop expects - skip it, but still count it down, or onAllSlotsLoaded would
        // never fire (remaining was seeded from the *total* child count above).
        if (slotState.getType() != juce::Identifier("Slot"))
        {
            finishOne();
            continue;
        }

        const int slotIndex = slotState.getProperty("index", -1);
        const auto identifier = slotState.getProperty("identifier").toString();

        if (!isValidSlot(slotIndex) || identifier.isEmpty())
        {
            finishOne();
            continue;
        }

        const bool bypass = slotState.getProperty("bypass", false);
        const bool midiEnabled = slotState.getProperty("midiEnabled", true);
        const bool midSide = slotState.getProperty("midSide", false);
        auto& slot = chain[(size_t) slotIndex];
        slot.pendingState.fromBase64Encoding(slotState.getProperty("pluginState").toString());

        // Match by identifier string against the cached list, then reload with the saved state.
        // (Reopening a saved Logic session, or loading a named preset, needs this to bring
        // every hosted plugin back.)
        const juce::PluginDescription* match = nullptr;
        for (auto& description : known)
        {
            if (description.createIdentifierString() == identifier)
            {
                match = &description;
                break;
            }
        }

        if (match == nullptr)
        {
            finishOne();
            continue;
        }

        loadPluginIntoSlot(slotIndex, *match, [this, slotIndex, bypass, midiEnabled, midSide, finishOne](const juce::String& error)
        {
            auto& s = chain[(size_t) slotIndex];
            if (error.isEmpty() && s.plugin != nullptr && s.pendingState.getSize() > 0)
                s.plugin->setStateInformation(s.pendingState.getData(), (int) s.pendingState.getSize());

            *s.bypassParam = bypass;
            *s.midiEnabledParam = midiEnabled;
            *s.midSideParam = midSide;
            console1->slotStateRestored(slotIndex);
            finishOne();
        }, !hasConsole1State);
    }
}

void GHSFXCompanionProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = chainStateToValueTree();
    juce::MemoryOutputStream stream(destData, true);
    state.writeToStream(stream);
}

void GHSFXCompanionProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    applyChainStateValueTree(juce::ValueTree::readFromData(data, (size_t) sizeInBytes));
}

juce::StringArray GHSFXCompanionProcessor::getChainPresetNames()
{
    return GHSChainPresets::listPresetNames();
}

bool GHSFXCompanionProcessor::saveChainPreset(const juce::String& name)
{
    return GHSChainPresets::savePreset(name, chainStateToValueTree());
}

void GHSFXCompanionProcessor::loadChainPreset(const juce::String& name, std::function<void()> onComplete)
{
    applyChainStateValueTree(GHSChainPresets::loadPreset(name), onComplete);
}

bool GHSFXCompanionProcessor::deleteChainPreset(const juce::String& name)
{
    return GHSChainPresets::deletePreset(name);
}

void GHSFXCompanionProcessor::startToneCapture()
{
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    toneRecorder.startRecording();
}

void GHSFXCompanionProcessor::stopToneCaptureAndAnalyze(
    std::function<void(std::vector<GHSToneRecommendation::SuggestedStage>, juce::String)> onComplete)
{
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    toneRecorder.stopRecording();

    auto captured = toneRecorder.getCapturedCopy();
    const double sampleRate = toneRecorder.getSampleRate();
    auto known = loadKnownPlugins();

    // FFTs and fuzzy-matching every candidate against the known-plugin list are
    // both too slow for the message thread (would freeze the UI) and not
    // real-time safe (irrelevant here since we're off the audio thread, but the
    // point stands - this genuinely needs its own thread).
    juce::Thread::launch([captured = std::move(captured), sampleRate, known = std::move(known), onComplete]
    {
        auto axes = GHSToneAnalyzer::analyze(captured, sampleRate);
        auto stages = GHSToneRecommendation::recommend(axes, known);
        auto nearestVibe = GHSChainAxes::nearestVibe(axes);

        juce::MessageManager::callAsync([stages = std::move(stages), nearestVibe, onComplete]() mutable
        {
            if (onComplete)
                onComplete(std::move(stages), nearestVibe);
        });
    });
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new GHSFXCompanionProcessor();
}
