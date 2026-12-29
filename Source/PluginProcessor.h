#pragma once

#include <array>
#include <juce_audio_processors/juce_audio_processors.h>
#include "ToneAnalyzer.h"
#include "ToneRecommendation.h"
#include "RiffHouseEngine.h"
#include "VisualsEngine.h"
#include "Console1Engine.h"
#include "VoiceEngine.h"
#include "FlipEngine.h"
#include "ChordEngine.h"
#include "MidiLink.h"
#include "RemoteServer.h"

/**
 * Milestone 2: this processor hosts a bounded rack of third-party plugins in
 * series (a real "chain," not just one plugin) - the mechanism every
 * "plugin chain builder" (Snap Heap, StudioRack, Blockchain Ultra) is built
 * on. The rack size is fixed at construction (maxChainSlots) rather than
 * growing/shrinking at runtime: AU/VST3 hosts cache the parameter list at
 * load time, so a parameter count that changes later is asking for trouble.
 * Empty slots are just pass-through - that's how every real competitor in
 * this category handles an unfilled rack slot too.
 */
class GHSFXCompanionProcessor : public juce::AudioProcessor,
                                private juce::Timer
{
public:
    /** Fixed rack size. A slot with no plugin loaded is a no-op pass-through. */
    static constexpr int maxChainSlots = 8;

    GHSFXCompanionProcessor();
    ~GHSFXCompanionProcessor() override;

    // --- juce::AudioProcessor ---
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    using AudioProcessor::processBlock;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "GHS FX Companion"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // --- Named chain presets (separate from the host save/restore above -
    // see ChainPresets.h) ---

    /** Alphabetically sorted list of saved preset names. */
    juce::StringArray getChainPresetNames();

    /** Writes the current chain to a named preset file. Returns false on I/O failure. */
    bool saveChainPreset(const juce::String& name);

    /** Async, like setStateInformation - onComplete fires once every matched slot has finished loading. */
    void loadChainPreset(const juce::String& name, std::function<void()> onComplete = nullptr);

    bool deleteChainPreset(const juce::String& name);

    // --- Hosting ---
    juce::AudioPluginFormatManager& getFormatManager() { return formatManager; }

    /**
     * Reads the plugin list cache written by the standalone GHSFXScanner app.
     * Never scans/instantiates anything itself - see PluginScanning.h for why.
     * Returns empty if the scanner hasn't been run yet.
     */
    juce::Array<juce::PluginDescription> loadKnownPlugins();

    /**
     * Async - loads the chosen plugin into the given rack slot (replacing
     * whatever was there) and swaps it in once ready, on the message thread.
     */
    void loadPluginIntoSlot(int slotIndex,
                             const juce::PluginDescription& description,
                             std::function<void(const juce::String& errorMessage)> onComplete,
                             bool notifyController = true);

    void unloadSlot(int slotIndex);

    /** Moves the plugin at fromIndex to toIndex, shifting the slots in between by
        one - the reorder operation. Each slot's settings (bypass, MIDI, M/S, lane),
        Console 1 mappings and Voice's target follow their plugin. */
    void moveSlot(int fromIndex, int toIndex);

    juce::AudioPluginInstance* getPluginInSlot(int slotIndex) const;

    /**
     * One bypass parameter per slot, all declared at construction (see the class
     * comment on why the count can't be dynamic). Skips just that slot's
     * processBlock - separate from Logic's own insert-level bypass.
     */
    juce::AudioParameterBool* getSlotBypassParameter(int slotIndex) const;

    /**
     * One per slot, also declared at construction, default on. Whether this
     * slot receives the host's incoming MIDI (a MIDI keyboard, a MIDI guitar
     * controller, anything the DAW routes to this track) in processBlock.
     * Independent of Voice's own generated notes - see processBlock. Lets
     * several slots play together off one external MIDI controller, or just
     * one, without the rest reacting to notes meant for someone else.
     */
    juce::AudioParameterBool* getSlotMidiEnabledParameter(int slotIndex) const;

    /**
     * One per slot, also declared at construction, default off. When on,
     * processBlock encodes the shared stereo buffer to Mid/Side immediately
     * before this slot's processBlock call and decodes back to L/R
     * immediately after - brackets exactly this one slot. No-op on mono.
     */
    juce::AudioParameterBool* getSlotMidSideParameter(int slotIndex) const;

    /**
     * Parallel lanes. Each slot is tagged "Series" (default) or one of up to
     * maxParallelLanes lanes. All lane-tagged slots run side by side starting
     * at the first lane-tagged slot's position: each lane gets its own copy of
     * the signal arriving there, runs its slots in index order, and the lanes
     * (plus an optional dry copy) are mixed back. Series slots after that
     * position run after the mix. Lanes are latency-aligned against each other
     * so a lookahead plugin in one lane doesn't comb-filter the others. With no
     * lane-tagged slot loaded, processing is exactly the plain series chain.
     */
    static constexpr int maxParallelLanes = 3;
    juce::AudioParameterChoice* getSlotLaneParameter(int slotIndex) const;
    juce::AudioParameterFloat* getLaneGainParameter(int lane) const;
    juce::AudioParameterFloat* getParallelDryParameter() const { return parallelDryParam; }

    /**
     * Sidechain (v1: the source is always the dry input - the raw signal arriving
     * at this plugin, before any slot touched it). Only offered for a hosted
     * plugin that has a second input bus and accepts a mono/stereo layout on it,
     * decided at load time. Not an AudioParameter: whether it's possible depends
     * on which plugin is loaded, and the parameter list is fixed at construction.
     * Message thread only; briefly re-prepares that one plugin (an audible blip).
     */
    bool slotHasSidechainInput(int slotIndex) const;
    bool isSlotSidechainEnabled(int slotIndex) const;
    bool setSlotSidechainEnabled(int slotIndex, bool enabled);

    // --- Tone capture + axis-based recommendation (record what's coming in,
    // then suggest a chain the same way the web app's prompt matcher would -
    // see ToneAnalyzer.h / ToneRecommendation.h) ---

    /** Message-thread only. Starts a fresh capture of this plugin's raw input. */
    void startToneCapture();

    bool isCapturingTone() const { return toneRecorder.isRecording(); }
    double getToneCaptureSeconds() const { return toneRecorder.getCapturedSeconds(); }

    /**
     * Message-thread only. Stops capturing and runs analysis + recommendation
     * on a background thread (FFTs and plugin-list matching are not real-time
     * safe and are too slow for the message thread too). onComplete is always
     * called back on the message thread. trackType picks which chain is built
     * (drums, guitar, vocals...). nearestVibeLabel is the closest vibe's display
     * label, e.g. "Nu-Metal" - a "closest preset" label, same as the web app
     * shows for a free-text prompt match (bass and keys use that vibe's chain).
     */
    void stopToneCaptureAndAnalyze(
        GHSChainVariants::TrackType trackType,
        std::function<void(std::vector<GHSToneRecommendation::SuggestedStage> stages,
                            juce::String nearestVibeLabel)> onComplete);

public:
    /** Riff House practice engine (live pitch/MIDI, capture, charts, backing). */
    RiffHouse::Engine& getRiffHouse() { return riffHouse; }

    /** Visuals engine (band energy, onset/beat, MIDI scene-switch learn). */
    Visuals::Engine& getVisuals() { return visuals; }
    juce::AudioParameterFloat* getVisualIntensityParameter() const { return visualIntensityParam; }
    juce::AudioParameterChoice* getVisualPaletteParameter() const { return visualPaletteParam; }
    juce::AudioParameterChoice* getVisualSceneParameter() const { return visualSceneParam; }

    /** Console 1 / hardware controller mapping onto hosted plugins (see Console1Engine.h). */
    Console1::Engine& getConsole1() { return *console1; }

    /** Voice-to-MIDI (see VoiceEngine.h): sings/hums drive one chosen Rack slot's instrument. */
    Voice::Engine& getVoice() { return voice; }
    juce::AudioParameterBool* getVoiceEnabledParameter() const { return voiceEnabledParam; }
    juce::AudioParameterFloat* getVoiceSensitivityParameter() const { return voiceSensitivityParam; }

    /** Flip: rule-based sample flipping (see FlipEngine.h). No host parameters - a scratch/export tool. */
    Flip::Engine& getFlip() { return flip; }

    /** Chords: rule-based chord pads / one-finger chords into one Rack slot (see ChordEngine.h). */
    Chords::Engine& getChords() { return chords; }

    /** MIDI Link (see MidiLink.h): pedals in, Katana channel changes out. One hub per process. */
    MidiLink::Hub& getMidiLink() { return *midiLink; }

    /** Phone remote over Wi-Fi (see RemoteServer.h). One server per process. */
    Remote::Server& getRemote() { return *remote; }

private:
    /** Total delay the Rack adds (series slots + the slowest parallel lane), so the
        host can compensate. Message thread; re-checked twice a second because a
        hosted plugin can change its own latency at any time. */
    int computeChainLatency() const;
    void timerCallback() override;

    /** A learned pedal/controller action, on the message thread (MidiLink::Hub calls it). */
    void performMidiLinkAction(MidiLink::Action, int arg, bool pressed);
    juce::SharedResourcePointer<MidiLink::Hub> midiLink;
    juce::SharedResourcePointer<Remote::Server> remote;
    /** The phone remote's fixed list of calls. Message thread. Unknown names do nothing. */
    juce::var handleRemoteCall(const juce::String& name, const juce::var& args);
    juce::String currentPresetName; // for pedal next/previous preset

    Chords::Engine chords;
    std::array<juce::MidiBuffer, maxChainSlots> chordMidi; // this block's chord notes, per slot
    juce::MidiBuffer slotMidiScratch; // a slot's merged MIDI when it gets more than one source
    RiffHouse::Engine riffHouse;
    Visuals::Engine visuals;
    juce::AudioParameterFloat* visualIntensityParam = nullptr;
    juce::AudioParameterChoice* visualPaletteParam = nullptr;
    juce::AudioParameterChoice* visualSceneParam = nullptr;

    Voice::Engine voice;
    juce::AudioParameterBool* voiceEnabledParam = nullptr;
    juce::AudioParameterFloat* voiceSensitivityParam = nullptr;

    Flip::Engine flip;

    /** Same shape used by getStateInformation and by named presets - built once, serialized two ways. */
    juce::ValueTree chainStateToValueTree();

    /** Applies a chain ValueTree (as produced by chainStateToValueTree); async since it loads plugins. */
    void applyChainStateValueTree(const juce::ValueTree& state, std::function<void()> onAllSlotsLoaded = nullptr);

    struct ChainSlot
    {
        std::unique_ptr<juce::AudioPluginInstance> plugin;
        juce::AudioParameterBool* bypassParam = nullptr; // owned by the AudioProcessor parameter list
        juce::AudioParameterBool* midiEnabledParam = nullptr; // likewise
        juce::AudioParameterBool* midSideParam = nullptr; // likewise
        juce::AudioParameterChoice* laneParam = nullptr; // likewise; 0 = Series, 1.. = lane
        juce::MemoryBlock pendingState;

        // Belong to the loaded plugin (move with it). Written only under the
        // callback lock, so the audio thread always sees them consistent.
        juce::AudioChannelSet sidechainSet = juce::AudioChannelSet::disabled(); // layout its bus 1 accepts; disabled = none
        bool sidechainOn = false;
    };

    /** One slot's processBlock: bypass check, optional M/S bracket, MIDI routing. */
    void processSlot(int index, juce::AudioBuffer<float>& audio, juce::MidiBuffer& hostMidi,
                     juce::MidiBuffer& voiceMidi, int voiceTarget);
    void processParallelLanes(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& hostMidi,
                              juce::MidiBuffer& voiceMidi, int voiceTarget);

    /** Fixed-capacity delay used to line lanes up by latency. Audio thread only. */
    struct LaneDelay
    {
        juce::AudioBuffer<float> ring;
        int writePos = 0;
        bool active = false; // false = ran no audio last block; cleared before reuse so stale audio never leaks out
        void prepare(int channels, int capacity);
        void process(juce::AudioBuffer<float>& audio, int delaySamples) noexcept;
    };

    std::array<juce::AudioParameterFloat*, maxParallelLanes> laneGainParams {};
    juce::AudioParameterFloat* parallelDryParam = nullptr;
    juce::AudioBuffer<float> parallelInput, laneWork, laneMix; // sized in prepareToPlay
    std::array<LaneDelay, maxParallelLanes + 1> laneDelays;     // last one is the dry path

    juce::AudioBuffer<float> dryInput;      // this block's raw input, the sidechain source
    juce::AudioBuffer<float> sidechainWide; // main + extra-bus channels for a multi-bus plugin
    static constexpr int maxHostedChannels = 16;

    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList knownPlugins;

    std::array<ChainSlot, maxChainSlots> chain;

    GHSToneAnalyzer::Recorder toneRecorder;

    // Declared after `chain` so it's destroyed first (its timer reads the slots).
    std::unique_ptr<Console1::Engine> console1;

    double currentSampleRate = 44100.0;
    int currentBlockSize = 512;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GHSFXCompanionProcessor)
};
