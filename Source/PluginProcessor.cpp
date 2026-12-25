#include "PluginProcessor.h"
#include "BinaryData.h"
#include <algorithm>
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

        auto* laneParam = new juce::AudioParameterChoice(
            { "slotLane" + juce::String(i), 1 },
            "Slot " + juce::String(i + 1) + " Lane",
            juce::StringArray { "Series", "Lane A", "Lane B", "Lane C" },
            0);
        addParameter(laneParam);
        chain[(size_t) i].laneParam = laneParam;
    }

    for (int lane = 0; lane < maxParallelLanes; ++lane)
    {
        const auto letter = juce::String::charToString((juce::juce_wchar) ('A' + lane));
        addParameter(laneGainParams[(size_t) lane] = new juce::AudioParameterFloat(
            { "laneGain" + letter, 1 }, "Lane " + letter + " Level",
            juce::NormalisableRange<float>(-24.0f, 6.0f, 0.1f), 0.0f));
    }
    // -60 dB = off. Lets a parallel setup blend the untouched signal back in.
    addParameter(parallelDryParam = new juce::AudioParameterFloat(
        { "parallelDry", 1 }, "Parallel Dry Level",
        juce::NormalisableRange<float>(-60.0f, 6.0f, 0.1f), -60.0f));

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

    midiLink->registerOwner(this, [this](MidiLink::Action a, int arg, bool pressed) { performMidiLinkAction(a, arg, pressed); });

    startTimerHz(2); // latency reporting, see computeChainLatency()

    remote->registerOwner(this, [this](const juce::String& name, const juce::var& args) { return handleRemoteCall(name, args); });
    remote->setResources([](const juce::String& path) -> std::optional<Remote::Server::Resource>
    {
        if (path != "remote.html")
            return std::nullopt;
        Remote::Server::Resource r;
        r.data.append(BinaryData::remote_html, (size_t) BinaryData::remote_htmlSize);
        r.mime = "text/html; charset=utf-8";
        return r;
    });
}

juce::var GHSFXCompanionProcessor::handleRemoteCall(const juce::String& name, const juce::var& args)
{
    auto obj = [] { return new juce::DynamicObject(); };
    const auto arg0 = args.isArray() && args.size() > 0 ? args[0] : juce::var();

    if (name == "state" || name == "live")
    {
        auto* o = obj();
        o->setProperty("chordsLive", chords.getLiveState());
        auto flipState = flip.getLiveState();
        auto* f = obj();
        f->setProperty("playing", flipState.getProperty("playing", false));
        f->setProperty("profile", flipState.getProperty("profile", ""));
        f->setProperty("file", flipState.getProperty("loadedFileName", ""));
        o->setProperty("flip", juce::var(f));

        juce::Array<juce::var> rack;
        for (int i = 0; i < maxChainSlots; ++i)
        {
            auto* s = obj();
            s->setProperty("index", i);
            s->setProperty("name", chain[(size_t) i].plugin != nullptr ? juce::var(chain[(size_t) i].plugin->getName()) : juce::var());
            s->setProperty("bypassed", chain[(size_t) i].bypassParam->get());
            rack.add(juce::var(s));
        }
        o->setProperty("rack", rack);

        if (name == "state") // the heavier parts only when the page asks for them
        {
            o->setProperty("chords", chords.getState());
            juce::Array<juce::var> presets;
            for (const auto& p : getChainPresetNames())
                presets.add(p);
            o->setProperty("presets", presets);
            o->setProperty("currentPreset", currentPresetName);
        }
        return juce::var(o);
    }

    auto* ok = obj();
    ok->setProperty("ok", true);
    const juce::var done(ok);

    if (name == "chPadDown") { chords.padDown((int) arg0); return done; }
    if (name == "chPadUp") { chords.padUp((int) arg0); return done; }
    if (name == "chAllOff") { chords.allOff(); return done; }
    if (name == "chLoop") { chords.toggleProgressionLoop(); return done; }
    if (name == "chSetSettings") { chords.setSettings(Chords::withChanges(chords.getSettings(), arg0)); return done; }
    if (name == "chSetTargetSlot") { chords.setTargetSlot((int) arg0); return done; }
    if (name == "flPress")
    {
        const auto profile = arg0.toString();
        if (profile == "bounce" || profile == "roll" || profile == "drift" || profile == "space")
            flip.flip(profile);
        return done;
    }
    if (name == "flReverse") { flip.reverse(); return done; }
    if (name == "flBack") { flip.back(); return done; }
    if (name == "flHeart") { flip.heartCurrent(); return done; }
    if (name == "flPlay") { flip.setPlaying(!(bool) flip.getLiveState().getProperty("playing", false)); return done; }
    if (name == "rkBypass")
    {
        const int slot = (int) arg0;
        if (isValidSlot(slot) && chain[(size_t) slot].plugin != nullptr)
            *chain[(size_t) slot].bypassParam = !chain[(size_t) slot].bypassParam->get();
        return done;
    }
    if (name == "rkPreset")
    {
        if (getChainPresetNames().contains(arg0.toString()))
            loadChainPreset(arg0.toString());
        return done;
    }

    auto* err = obj();
    err->setProperty("error", "Unknown call.");
    return juce::var(err);
}

int GHSFXCompanionProcessor::computeChainLatency() const
{
    int splitAt = -1;
    for (int i = 0; i < maxChainSlots && splitAt < 0; ++i)
        if (chain[(size_t) i].plugin != nullptr && chain[(size_t) i].laneParam->getIndex() > 0)
            splitAt = i;

    int series = 0;
    std::array<int, maxParallelLanes> lanes {};
    for (int i = 0; i < maxChainSlots; ++i)
    {
        const auto& slot = chain[(size_t) i];
        if (slot.plugin == nullptr || slot.bypassParam->get())
            continue;
        const int lane = slot.laneParam->getIndex();
        if (splitAt >= 0 && lane > 0)
            lanes[(size_t) (lane - 1)] += slot.plugin->getLatencySamples();
        else
            series += slot.plugin->getLatencySamples();
    }
    // processParallelLanes delays every lane (and the dry path) to the slowest one.
    return series + *std::max_element(lanes.begin(), lanes.end());
}

void GHSFXCompanionProcessor::timerCallback()
{
    const int latency = computeChainLatency();
    if (latency != getLatencySamples())
        setLatencySamples(latency); // the host re-aligns this track (plugin delay compensation)
}

GHSFXCompanionProcessor::~GHSFXCompanionProcessor()
{
    stopTimer();
    midiLink->unregisterOwner(this);
    remote->unregisterOwner(this);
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
    chords.prepare(sampleRate, samplesPerBlock);
    for (auto& m : chordMidi)
        m.ensureSize(1024);
    slotMidiScratch.ensureSize(4096);

    // Parallel-lane scratch buffers and alignment delays, allocated here so the
    // audio thread never has to (up to 1 s of per-lane latency difference).
    const int laneChannels = juce::jmax(2, getTotalNumInputChannels(), getTotalNumOutputChannels());
    parallelInput.setSize(laneChannels, samplesPerBlock);
    laneWork.setSize(laneChannels, samplesPerBlock);
    laneMix.setSize(laneChannels, samplesPerBlock);
    for (auto& d : laneDelays)
        d.prepare(laneChannels, juce::jmax(1, (int) sampleRate));

    dryInput.setSize(laneChannels, samplesPerBlock);
    sidechainWide.setSize(maxHostedChannels, samplesPerBlock);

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

    // Same untouched signal, kept for this block as the sidechain source.
    dryInput.setSize(buffer.getNumChannels(), buffer.getNumSamples(), false, false, true);
    for (int c = 0; c < buffer.getNumChannels(); ++c)
        dryInput.copyFrom(c, 0, buffer, c, 0, buffer.getNumSamples());

    // Console 1 CCs routed by the DAW to this track (device input is handled off the
    // audio thread). Strips bound CCs so a hosted plugin's own MIDI learn can't double-react.
    console1->processHostMidi(midiMessages);

    // A MIDI guitar/keyboard GHS opened itself (Rig tab), for when the host
    // doesn't route MIDI to this plugin - Logic doesn't, for an audio effect.
    midiLink->drainPlayMidi(this, midiMessages);

    riffHouse.processInput(buffer, midiMessages);

    // Voice-to-MIDI: tracks pitch pre-rack, same point RiffHouse analyses input,
    // and hands back whatever notes it decided on since the last block.
    voice.processInput(buffer, voiceEnabledParam->get(), voiceSensitivityParam->get());
    juce::MidiBuffer voiceMidi;
    voice.drainPendingMidiInto(voiceMidi);
    const int voiceTarget = voice.getTargetSlot();

    // Chords: pad presses, one-finger chords from the host MIDI, the loop audition.
    double bpm = 0.0, ppq = 0.0;
    bool songPlaying = false;
    if (auto* playHead = getPlayHead())
        if (const auto position = playHead->getPosition())
        {
            if (const auto hostBpm = position->getBpm())
                bpm = *hostBpm;
            // Without a position in the song there is nothing to line up with.
            if (const auto hostPpq = position->getPpqPosition())
            {
                ppq = *hostPpq;
                songPlaying = position->getIsPlaying();
            }
        }
    flip.setTransport(songPlaying, bpm, ppq);
    // Played slices go in ahead of the Rack, so your own plugins shape them.
    flip.processSlices(midiMessages, buffer);
    for (auto& m : chordMidi)
        m.clear();
    chords.process(midiMessages, chordMidi.data(), maxChainSlots, buffer.getNumSamples(), bpm);

    // The chain. With no lane-tagged slot loaded it's the plain series rack:
    // one buffer threaded through every slot in order. Otherwise the parallel
    // block starts where the first lane-tagged slot sits (see processParallelLanes),
    // and Series slots after that point run once the lanes are mixed back.
    int splitAt = -1;
    for (int i = 0; i < maxChainSlots && splitAt < 0; ++i)
        if (chain[(size_t) i].plugin != nullptr && chain[(size_t) i].laneParam->getIndex() > 0)
            splitAt = i;

    if (splitAt < 0)
    {
        for (auto& d : laneDelays)
            d.active = false;
        for (int i = 0; i < maxChainSlots; ++i)
            processSlot(i, buffer, midiMessages, voiceMidi, voiceTarget);
    }
    else
    {
        for (int i = 0; i < splitAt; ++i)
            processSlot(i, buffer, midiMessages, voiceMidi, voiceTarget);

        processParallelLanes(buffer, midiMessages, voiceMidi, voiceTarget);

        for (int i = splitAt; i < maxChainSlots; ++i)
            if (chain[(size_t) i].laneParam->getIndex() == 0)
                processSlot(i, buffer, midiMessages, voiceMidi, voiceTarget);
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

// Empty and bypassed slots are transparent. Each slot's own "MIDI" toggle
// decides whether it sees the host's incoming MIDI (a MIDI keyboard, a MIDI
// guitar controller, anything the DAW routes to this track) - on by default,
// so several slots can play together off one external controller. The slot
// Voice targets also gets Voice's own generated notes merged in, regardless of
// that toggle - Voice's notes aren't host MIDI.
void GHSFXCompanionProcessor::processSlot(int index, juce::AudioBuffer<float>& audio, juce::MidiBuffer& hostMidi,
                                          juce::MidiBuffer& voiceMidi, int voiceTarget)
{
    auto& slot = chain[(size_t) index];
    if (slot.plugin == nullptr || slot.bypassParam->get())
        return;

    const bool wantsHostMidi = slot.midiEnabledParam->get();
    const bool isVoiceTarget = (index == voiceTarget && voiceMidi.getNumEvents() > 0);
    const bool wantsMidSide = slot.midSideParam->get() && audio.getNumChannels() == 2;

    // A plugin with an enabled extra bus (our sidechain, or one it refused to
    // disable) expects a buffer with all its channels. Give it a wider one:
    // the chain signal in the main channels, the dry input in the sidechain
    // channels if that's on, silence anywhere else - then copy back only main.
    const int numSamples = audio.getNumSamples();
    const int mainChannels = audio.getNumChannels();
    const int width = juce::jmax(slot.plugin->getTotalNumInputChannels(), slot.plugin->getTotalNumOutputChannels());
    if (width > maxHostedChannels)
        return; // never hand a plugin fewer channels than it reads - pass through instead
    const bool useWide = slot.sidechainOn || width > mainChannels;
    const int sharedChannels = juce::jmin(mainChannels, width);

    if (wantsMidSide)
        encodeMidSide(audio);

    auto& target = useWide ? sidechainWide : audio;

    if (useWide)
    {
        sidechainWide.setSize(width, numSamples, false, false, true);
        sidechainWide.clear();
        for (int c = 0; c < sharedChannels; ++c)
            sidechainWide.copyFrom(c, 0, audio, c, 0, numSamples);

        auto* scBus = slot.sidechainOn ? slot.plugin->getBus(true, 1) : nullptr;
        if (scBus != nullptr && scBus->isEnabled())
        {
            const int first = slot.plugin->getChannelIndexInProcessBlockBuffer(true, 1, 0);
            const int dryChannels = dryInput.getNumChannels();
            for (int c = 0; c < scBus->getNumberOfChannels() && first + c < width; ++c)
                sidechainWide.copyFrom(first + c, 0, dryInput, juce::jmin(c, dryChannels - 1), 0, numSamples);
        }
    }

    // Host MIDI alone goes in as the shared buffer, exactly as before (so a MIDI
    // effect's output still reaches later slots). Anything else - Voice's notes,
    // Chords' notes, host MIDI with its notes stripped for one-finger chords - is
    // assembled in a preallocated scratch buffer.
    const auto& chordsHere = chordMidi[(size_t) index];
    const bool stripHostNotes = wantsHostMidi && chords.stripsHostNotesFor(index);
    if (wantsHostMidi && !stripHostNotes && !isVoiceTarget && chordsHere.isEmpty())
    {
        slot.plugin->processBlock(target, hostMidi);
    }
    else
    {
        slotMidiScratch.clear();
        if (stripHostNotes)
        {
            for (const auto metadata : hostMidi)
                if (const auto msg = metadata.getMessage(); !msg.isNoteOnOrOff())
                    slotMidiScratch.addEvent(msg, metadata.samplePosition);
        }
        else if (wantsHostMidi)
        {
            slotMidiScratch.addEvents(hostMidi, 0, numSamples, 0);
        }
        if (isVoiceTarget)
            slotMidiScratch.addEvents(voiceMidi, 0, numSamples, 0);
        if (!chordsHere.isEmpty())
            slotMidiScratch.addEvents(chordsHere, 0, numSamples, 0);
        slot.plugin->processBlock(target, slotMidiScratch);
    }

    if (useWide)
        for (int c = 0; c < sharedChannels; ++c)
            audio.copyFrom(c, 0, sidechainWide, c, 0, numSamples);

    if (wantsMidSide)
        decodeMidSide(audio);
}

void GHSFXCompanionProcessor::processParallelLanes(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& hostMidi,
                                                   juce::MidiBuffer& voiceMidi, int voiceTarget)
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    // avoidReallocating: only allocates if a host sends a bigger block than prepareToPlay promised.
    parallelInput.setSize(numChannels, numSamples, false, false, true);
    laneWork.setSize(numChannels, numSamples, false, false, true);
    laneMix.setSize(numChannels, numSamples, false, false, true);

    for (int c = 0; c < numChannels; ++c)
        parallelInput.copyFrom(c, 0, buffer, c, 0, numSamples);
    laneMix.clear();

    // Which lanes have something loaded, and how much latency each one adds,
    // so the shorter lanes (and the dry path) can be delayed to line up.
    std::array<bool, maxParallelLanes> laneUsed {};
    std::array<int, maxParallelLanes> laneLatency {};
    for (auto& slot : chain)
    {
        const int lane = slot.laneParam->getIndex() - 1;
        if (slot.plugin == nullptr || lane < 0)
            continue;
        laneUsed[(size_t) lane] = true;
        if (!slot.bypassParam->get())
            laneLatency[(size_t) lane] += slot.plugin->getLatencySamples();
    }
    int maxLatency = 0;
    for (int lane = 0; lane < maxParallelLanes; ++lane)
        if (laneUsed[(size_t) lane])
            maxLatency = juce::jmax(maxLatency, laneLatency[(size_t) lane]);

    for (int lane = 0; lane < maxParallelLanes; ++lane)
    {
        if (!laneUsed[(size_t) lane])
        {
            laneDelays[(size_t) lane].active = false;
            continue;
        }

        for (int c = 0; c < numChannels; ++c)
            laneWork.copyFrom(c, 0, parallelInput, c, 0, numSamples);

        for (int i = 0; i < maxChainSlots; ++i)
            if (chain[(size_t) i].laneParam->getIndex() == lane + 1)
                processSlot(i, laneWork, hostMidi, voiceMidi, voiceTarget);

        laneDelays[(size_t) lane].process(laneWork, maxLatency - laneLatency[(size_t) lane]);

        const float gain = juce::Decibels::decibelsToGain(laneGainParams[(size_t) lane]->get());
        for (int c = 0; c < numChannels; ++c)
            laneMix.addFrom(c, 0, laneWork, c, 0, numSamples, gain);
    }

    // Dry path: always run through its delay so it stays continuous when turned up.
    for (int c = 0; c < numChannels; ++c)
        laneWork.copyFrom(c, 0, parallelInput, c, 0, numSamples);
    laneDelays[maxParallelLanes].process(laneWork, maxLatency);
    const float dryGain = juce::Decibels::decibelsToGain(parallelDryParam->get(), -60.0f);
    if (dryGain > 0.0f)
        for (int c = 0; c < numChannels; ++c)
            laneMix.addFrom(c, 0, laneWork, c, 0, numSamples, dryGain);

    for (int c = 0; c < numChannels; ++c)
        buffer.copyFrom(c, 0, laneMix, c, 0, numSamples);
}

void GHSFXCompanionProcessor::LaneDelay::prepare(int channels, int capacity)
{
    ring.setSize(channels, capacity);
    ring.clear();
    writePos = 0;
}

void GHSFXCompanionProcessor::LaneDelay::process(juce::AudioBuffer<float>& audio, int delaySamples) noexcept
{
    const int capacity = ring.getNumSamples();
    if (capacity == 0)
        return;

    if (!active)
    {
        ring.clear(); // no allocation - just zeroes what prepare() sized
        writePos = 0;
        active = true;
    }

    delaySamples = juce::jlimit(0, capacity - 1, delaySamples);
    const int numChannels = juce::jmin(audio.getNumChannels(), ring.getNumChannels());
    const int numSamples = audio.getNumSamples();

    for (int c = 0; c < numChannels; ++c)
    {
        auto* data = audio.getWritePointer(c);
        auto* r = ring.getWritePointer(c);
        int w = writePos;
        for (int i = 0; i < numSamples; ++i)
        {
            r[w] = data[i];
            int readPos = w - delaySamples;
            if (readPos < 0)
                readPos += capacity;
            data[i] = r[readPos];
            if (++w == capacity)
                w = 0;
        }
    }
    writePos = (writePos + numSamples) % capacity;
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

            const auto requiredIns = getMainBusNumInputChannels();
            const auto requiredOuts = getMainBusNumOutputChannels();

            // Negotiated and prepared *before* it goes into the slot, so the audio
            // thread never sees a half-configured plugin.
            //
            // setPlayConfigDetails() only jassert()s on failure - a no-op in release
            // builds - so a plugin that can't actually match our bus layout (e.g. a
            // stereo-only plugin hosted on a mono track) would otherwise be left half
            // negotiated and silently used anyway, feeding it a buffer with fewer
            // channels than it thinks it has. Confirmed this is what let a stereo-only
            // plugin get "loaded" onto a mono track and then crash creating its editor.
            // It also tries to disable every non-main bus (sidechain, aux outs).
            // Only the *main* buses have to match: if a plugin refuses to disable an
            // extra bus, processSlot hands it a correspondingly wider buffer.
            instance->setPlayConfigDetails(requiredIns, requiredOuts, currentSampleRate, currentBlockSize);

            if (instance->getMainBusNumInputChannels() != requiredIns
                || instance->getMainBusNumOutputChannels() != requiredOuts)
            {
                // The slot's previous plugin (if any) is left exactly as it was.
                if (onComplete)
                    onComplete(pluginName + " doesn't support "
                               + (requiredIns == 1 ? juce::String("mono") : juce::String("stereo"))
                               + " tracks.");
                return;
            }

            // Sidechain-capable? Remember which layout its second input bus would
            // take (same width as the track first, then mono, then stereo) - only
            // switched on when the user asks for it.
            auto sidechainSet = juce::AudioChannelSet::disabled();
            if (instance->getBusCount(true) > 1)
            {
                for (const auto& candidate : { juce::AudioChannelSet::canonicalChannelSet(requiredIns),
                                               juce::AudioChannelSet::mono(),
                                               juce::AudioChannelSet::stereo() })
                {
                    auto layout = instance->getBusesLayout();
                    layout.inputBuses.getReference(1) = candidate;
                    if (instance->checkBusesLayoutSupported(layout))
                    {
                        sidechainSet = candidate;
                        break;
                    }
                }
            }

            instance->prepareToPlay(currentSampleRate, currentBlockSize);

            // Release the old plugin directly rather than via unloadSlot(): that would
            // also tell Console 1 the slot emptied and drop mappings a session restore
            // just put back. slotLoaded() below handles the "different plugin" case.
            std::unique_ptr<juce::AudioPluginInstance> old;
            {
                const juce::ScopedLock lock(getCallbackLock());
                old = std::move(slot.plugin);
                slot.plugin = std::move(instance);
                slot.sidechainSet = sidechainSet;
                slot.sidechainOn = false;
            }
            if (old != nullptr)
                old->releaseResources();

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
        std::unique_ptr<juce::AudioPluginInstance> old;
        {
            const juce::ScopedLock lock(getCallbackLock()); // out of the audio thread's reach first
            old = std::move(slot.plugin);
            slot.sidechainSet = juce::AudioChannelSet::disabled();
            slot.sidechainOn = false;
        }
        old->releaseResources();
        old.reset();
        if (console1 != nullptr)
            console1->slotUnloaded(slotIndex);
    }
}

bool GHSFXCompanionProcessor::slotHasSidechainInput(int slotIndex) const
{
    jassert(isValidSlot(slotIndex));
    const auto& slot = chain[(size_t) slotIndex];
    return slot.plugin != nullptr && !slot.sidechainSet.isDisabled();
}

bool GHSFXCompanionProcessor::isSlotSidechainEnabled(int slotIndex) const
{
    jassert(isValidSlot(slotIndex));
    return chain[(size_t) slotIndex].sidechainOn;
}

bool GHSFXCompanionProcessor::setSlotSidechainEnabled(int slotIndex, bool enabled)
{
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    if (!isValidSlot(slotIndex))
        return false;

    auto& slot = chain[(size_t) slotIndex];
    if (slot.sidechainOn == enabled)
        return true;
    if (slot.plugin == nullptr || slot.sidechainSet.isDisabled())
        return !enabled;

    auto layout = slot.plugin->getBusesLayout();
    layout.inputBuses.getReference(1) = enabled ? slot.sidechainSet : juce::AudioChannelSet::disabled();

    // Reconfiguring a plugin's buses needs it un-prepared, so this one plugin is
    // stopped for the duration - holding the callback lock keeps the audio thread
    // out of it meanwhile. A user-initiated toggle, so a short blip is acceptable.
    const juce::ScopedLock lock(getCallbackLock());
    slot.plugin->releaseResources();
    const bool ok = slot.plugin->setBusesLayout(layout)
                    && slot.plugin->getMainBusNumInputChannels() == getMainBusNumInputChannels()
                    && slot.plugin->getMainBusNumOutputChannels() == getMainBusNumOutputChannels();
    if (!ok)
    {
        // Put it back to plain main-bus-only and stop offering sidechain on it.
        slot.plugin->setPlayConfigDetails(getMainBusNumInputChannels(), getMainBusNumOutputChannels(),
                                          currentSampleRate, currentBlockSize);
        slot.sidechainSet = juce::AudioChannelSet::disabled();
    }
    slot.plugin->setRateAndBufferSizeDetails(currentSampleRate, currentBlockSize);
    slot.plugin->prepareToPlay(currentSampleRate, currentBlockSize);

    auto* scBus = slot.plugin->getBus(true, 1);
    slot.sidechainOn = ok && enabled && scBus != nullptr && scBus->isEnabled();
    return ok;
}

void GHSFXCompanionProcessor::moveSlot(int fromIndex, int toIndex)
{
    jassert(isValidSlot(fromIndex) && isValidSlot(toIndex));
    if (fromIndex == toIndex)
        return;

    // Done as a run of neighbour swaps, so the net effect is "take the plugin out,
    // shift everything in between by one, put it back in" - and Console 1's
    // existing pairwise slotsSwapped() reproduces the same move for its mappings.
    const int step = fromIndex < toIndex ? 1 : -1;

    // The per-slot parameters keep a fixed identity per slot index (hosts rely on
    // that), so their *values* move with the plugin, not the parameter objects.
    struct SlotValues { bool bypass, midi, midSide; int lane; };
    std::array<SlotValues, maxChainSlots> values;
    for (int i = 0; i < maxChainSlots; ++i)
    {
        auto& s = chain[(size_t) i];
        values[(size_t) i] = { s.bypassParam->get(), s.midiEnabledParam->get(), s.midSideParam->get(), s.laneParam->getIndex() };
    }

    {
        // Held only for the pointer moves: the audio thread never sees a half-moved rack.
        const juce::ScopedLock lock(getCallbackLock());
        for (int i = fromIndex; i != toIndex; i += step)
        {
            std::swap(chain[(size_t) i].plugin, chain[(size_t) (i + step)].plugin);
            std::swap(chain[(size_t) i].pendingState, chain[(size_t) (i + step)].pendingState);
            std::swap(chain[(size_t) i].sidechainSet, chain[(size_t) (i + step)].sidechainSet);
            std::swap(chain[(size_t) i].sidechainOn, chain[(size_t) (i + step)].sidechainOn);
        }
    }

    for (int i = fromIndex; i != toIndex; i += step)
    {
        std::swap(values[(size_t) i], values[(size_t) (i + step)]);
        console1->slotsSwapped(i, i + step); // mappings follow their plugin
    }

    for (int i = 0; i < maxChainSlots; ++i)
    {
        auto& s = chain[(size_t) i];
        const auto& v = values[(size_t) i];
        *s.bypassParam = v.bypass;
        *s.midiEnabledParam = v.midi;
        *s.midSideParam = v.midSide;
        *s.laneParam = v.lane;
    }

    // Voice's and Chords' targets follow their plugin too.
    const auto followMove = [fromIndex, toIndex, step](int target)
    {
        if (target == fromIndex)
            return toIndex;
        if (step > 0 && target > fromIndex && target <= toIndex)
            return target - 1;
        if (step < 0 && target >= toIndex && target < fromIndex)
            return target + 1;
        return target;
    };
    if (const int t = followMove(voice.getTargetSlot()); t != voice.getTargetSlot())
        voice.setTargetSlot(t);
    if (const int t = followMove(chords.getTargetSlot()); t != chords.getTargetSlot())
        chords.setTargetSlot(t);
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

juce::AudioParameterChoice* GHSFXCompanionProcessor::getSlotLaneParameter(int slotIndex) const
{
    jassert(isValidSlot(slotIndex));
    return chain[(size_t) slotIndex].laneParam;
}

juce::AudioParameterFloat* GHSFXCompanionProcessor::getLaneGainParameter(int lane) const
{
    jassert(juce::isPositiveAndBelow(lane, maxParallelLanes));
    return laneGainParams[(size_t) lane];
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
        slotState.setProperty("lane", slot.laneParam->getIndex(), nullptr);
        slotState.setProperty("sidechain", slot.sidechainOn, nullptr);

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

    juce::ValueTree chordsState("ChordsState");
    chordsState.setProperty("json", juce::JSON::toString(chords.toVar()), nullptr);
    state.addChild(chordsState, -1, nullptr);

    juce::ValueTree parallelState("ParallelState");
    for (int lane = 0; lane < maxParallelLanes; ++lane)
        parallelState.setProperty("laneGain" + juce::String(lane), laneGainParams[(size_t) lane]->get(), nullptr);
    parallelState.setProperty("dry", parallelDryParam->get(), nullptr);
    state.addChild(parallelState, -1, nullptr);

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

    if (const auto chordsState = state.getChildWithName("ChordsState"); chordsState.isValid())
        chords.fromVar(juce::JSON::parse(chordsState.getProperty("json", "{}").toString()));

    if (const auto parallelState = state.getChildWithName("ParallelState"); parallelState.isValid())
    {
        for (int lane = 0; lane < maxParallelLanes; ++lane)
            *laneGainParams[(size_t) lane] = (float) parallelState.getProperty("laneGain" + juce::String(lane), 0.0);
        *parallelDryParam = (float) parallelState.getProperty("dry", -60.0);
    }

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
        const int lane = juce::jlimit(0, maxParallelLanes, (int) slotState.getProperty("lane", 0));
        const bool sidechain = slotState.getProperty("sidechain", false);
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

        loadPluginIntoSlot(slotIndex, *match, [this, slotIndex, bypass, midiEnabled, midSide, lane, sidechain, finishOne](const juce::String& error)
        {
            // A failed load now leaves the slot's previous plugin in place (right for a
            // manual load); a restore should leave the slot empty instead, as before.
            if (error.isNotEmpty())
                unloadSlot(slotIndex);

            auto& s = chain[(size_t) slotIndex];
            if (error.isEmpty() && s.plugin != nullptr && s.pendingState.getSize() > 0)
                s.plugin->setStateInformation(s.pendingState.getData(), (int) s.pendingState.getSize());

            *s.bypassParam = bypass;
            *s.midiEnabledParam = midiEnabled;
            *s.midSideParam = midSide;
            *s.laneParam = lane;
            if (error.isEmpty() && sidechain)
                setSlotSidechainEnabled(slotIndex, true); // after its state is restored, like the rest
            console1->slotStateRestored(slotIndex);
            finishOne();
        }, !hasConsole1State);
    }
}

void GHSFXCompanionProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = chainStateToValueTree();
    // Saved with the song only, not in Rack presets: switching a chain mustn't swap your sample.
    state.appendChild(flip.toState(), nullptr);
    juce::MemoryOutputStream stream(destData, true);
    state.writeToStream(stream);
}

void GHSFXCompanionProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    const auto state = juce::ValueTree::readFromData(data, (size_t) sizeInBytes);
    applyChainStateValueTree(state);
    flip.fromState(state.getChildWithName("FlipState"));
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
    currentPresetName = name;
    midiLink->presetLoaded(name); // switch the amp's channel along with the Rack, if linked
    applyChainStateValueTree(GHSChainPresets::loadPreset(name), onComplete);
}

void GHSFXCompanionProcessor::performMidiLinkAction(MidiLink::Action action, int arg, bool pressed)
{
    using A = MidiLink::Action;
    switch (action)
    {
        case A::chordPad:    pressed ? chords.padDown(arg) : chords.padUp(arg); break;
        case A::chordLoop:   chords.toggleProgressionLoop(); break;
        case A::chordAllOff: chords.allOff(); break;
        case A::flip:
        {
            const auto profile = flip.getLiveState().getProperty("profile", "").toString();
            flip.flip(profile.isNotEmpty() ? profile : juce::String("bounce"));
            break;
        }
        case A::flipReverse: flip.reverse(); break;
        case A::flipBack:    flip.back(); break;
        case A::flipHeart:   flip.heartCurrent(); break;
        case A::flipPlay:    flip.setPlaying(!(bool) flip.getLiveState().getProperty("playing", false)); break;
        case A::rackBypass:
            if (isValidSlot(arg) && chain[(size_t) arg].plugin != nullptr)
                *chain[(size_t) arg].bypassParam = !chain[(size_t) arg].bypassParam->get();
            break;
        case A::presetNext:
        case A::presetPrev:
        {
            const auto names = getChainPresetNames();
            if (names.isEmpty())
                break;
            const int current = names.indexOf(currentPresetName);
            const int step = action == A::presetNext ? 1 : -1;
            const int next = current < 0 ? (step > 0 ? 0 : names.size() - 1)
                                         : (current + step + names.size()) % names.size();
            loadChainPreset(names[next]);
            break;
        }
        case A::katanaChannel: // handled by the hub itself
        case A::numActions:
            break;
    }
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
