#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_data_structures/juce_data_structures.h>
#include <juce_events/juce_events.h>
#include "BeatGrid.h"
#include "SlicePlayer.h"
#include <atomic>
#include <vector>

/**
 * Flip: rule-based sample flipping on a user's own loaded audio - load a
 * file, press FLIP for a chopped/reordered/reversed/pitched variation, keep
 * favorites in a tray, export a keeper. No generative AI, no ML - four fixed
 * profiles (Bounce/Roll/Drift/Space) driving one deterministic (seeded)
 * chop/resequence routine, inspired by Looplair's Flip / oneplugin.ai's
 * FLIPSHIT. "Beat lock" (on by default) puts every cut on the file's own
 * tempo grid (BeatGrid.h); off = the original free-time chopping.
 *
 * Message-thread only except renderPreview() - unlike RiffHouse/Visuals/
 * Voice, Flip never analyses live input, so there is no background analysis
 * thread. Mutating operations (load/flip/turn/reverse/pitch/filter) run on a
 * single-thread job pool so a long file never freezes the UI; they all touch
 * `original`/`current`/`history`/`tray` only from that one background
 * thread, so those need no locking among themselves - only `current` is
 * shared with the audio thread (renderPreview), guarded the same way
 * RiffHouse::Engine::renderBacking guards its own playback buffer.
 */
namespace Flip
{
    struct Profile
    {
        juce::String id, name;
        float minChopMs, maxChopMs;   // chop length range
        float reverseProb;            // 0..1, chance a given chop is reversed
        float pitchJitterSemis;       // +/- range a chop's pitch is jittered within
        float gapProb;                // 0..1, chance a short silence is inserted before a chop
    };

    const std::vector<Profile>& profiles();

    class Engine : private juce::Timer
    {
    public:
        Engine();
        ~Engine() override;

        void prepare(double hostSampleRate) noexcept;

        void loadFile(const juce::File& file, std::function<void(bool ok, double lengthSeconds)> onDone);

        /** All of these run on the background job pool; onDone (optional) is
            called back on the message thread once the new `current` is ready. */
        void flip(const juce::String& profileId, std::function<void()> onDone = nullptr);
        void turn(const juce::String& rerollPoint, std::function<void()> onDone = nullptr); // "half" | "end" | "lastBar"
        void reverse(std::function<void()> onDone = nullptr);
        void setPitchSemitones(float semitones, std::function<void()> onDone = nullptr); // -7..7, tempo fixed
        void setFilter(const juce::String& type, float cutoffHz, std::function<void()> onDone = nullptr); // "none" | "lowpass" | "highpass"
        void back(std::function<void()> onDone = nullptr);

        /** Beat lock. These change how the NEXT flip is cut; a flip you already have
            stays as it is. Changing the tempo clears the locked bars. */
        void setBeatLock(bool shouldLock, std::function<void()> onDone = nullptr);
        void setTempo(double bpm, std::function<void()> onDone = nullptr);       // <= 0 = back to the detected tempo
        void setStepsPerBeat(int stepsPerBeat, std::function<void()> onDone = nullptr); // 1, 2 or 4
        void setBarLocked(int bar, bool shouldLock, std::function<void()> onDone = nullptr);

        /** Follow song tempo: an on-grid flip is stretched (pitch kept) to the DAW's
            tempo, and Play runs in time with the DAW's own playback. */
        void setFollowSong(bool shouldFollow, std::function<void()> onDone = nullptr);

        /** Playing the slices of the current flip. Settings save with the song. */
        SlicePlayer& getSlices() noexcept { return slices; }

        void heartCurrent();
        void unheart(int trayIndex);
        void loadFromTray(int trayIndex, std::function<void()> onDone = nullptr);

        /** Audio thread, once per block, before the two below. bpm 0 = the host has none. */
        void setTransport(bool hostPlaying, double bpm, double ppq) noexcept;

        /** Audio thread, before the Rack: plays slices from `midi` into `buffer`, and
            takes the notes it used out of `midi` so an instrument doesn't double them. */
        void processSlices(juce::MidiBuffer& midi, juce::AudioBuffer<float>& buffer) noexcept;

        /** Audio thread. Call where RiffHouse::Engine::renderBacking is
            called, after the rack. Additive mix, never blocks (try-lock). */
        void renderPreview(juce::AudioBuffer<float>& buffer) noexcept;
        void setPlaying(bool shouldPlay) noexcept;

        void exportCurrent(std::function<void(juce::File)> onDone);

        /** Finds the key and chord changes in the loaded file (the original, not the
            flipped result) with ChordDetect - local, rule-based. onDone gets
            ChordDetect::toVar(...) plus "fileName", on the message thread; a void var
            if nothing is loaded. The last result is also kept for getLiveState(). */
        void findChords(std::function<void(juce::var)> onDone);

        /** Message thread, ~30 Hz. */
        juce::var getLiveState();

        /** What a song needs to get this flip back: the file's location and the steps
            that made the result - no audio. If the file has moved, the state is kept
            as it was (and getLiveState has "missingFile"), so re-saving loses nothing. */
        juce::String fetchingFile; // being downloaded from iCloud right now
        juce::ValueTree toState() const;
        void fromState(const juce::ValueTree& state, std::function<void()> onDone = nullptr);

    private:
        /** One step from the loaded file to the result. Replaying them gives the same audio. */
        struct Op
        {
            enum Type { flip = 0, turn = 1, reverse = 2 };
            int type = flip;
            juce::String profile { "bounce" }, point;
            juce::int64 seed = 0;
            bool beatLock = true;
            double bpm = 0.0, firstBeat = 0.0;
            int stepsPerBeat = 2;
            std::vector<int> lockedBars;
        };
        using Recipe = std::vector<Op>;
        struct Snapshot
        {
            juce::AudioBuffer<float> base;
            Recipe recipe;
            float pitch = 0.0f;
            juce::String filterType { "none" };
            float filterCutoff = 2000.0f;
        };

        void timerCallback() override;
        Op makeOp(int type, const juce::String& profileId);
        /** Runs one step on `base`. Pure apart from reading `original`. */
        void apply(const Op& op, juce::AudioBuffer<float>& base) const;
        /** makeOp + apply + remember it, then re-render. */
        void perform(Op op);
        bool readOriginal(const juce::File& file);
        BeatGrid::Grid gridFor(const Op& op) const;
        static juce::ValueTree recipeToTree(const juce::Identifier& name, const Recipe&);
        static Recipe recipeFromTree(const juce::ValueTree&);

        /** Builds a new currentBase by chopping/reordering `original`. */
        juce::AudioBuffer<float> buildFlip(const Profile& profile, juce::int64 seed) const;
        /** Pitch-shift (RiffHouse::timeStretch + resample) and filter, in place. */
        void applyFilterAndPitch(juce::AudioBuffer<float>& inOut) const;
        /** A flip of `op`: on the grid when beat lock is on and there is a tempo. */
        juce::AudioBuffer<float> buildNext(const Op& op, const juce::AudioBuffer<float>& previous) const;
        BeatGrid::Grid currentGrid() const;
        void pushBaseToHistory();
        /** Re-renders `current` (the audible, audio-thread-shared buffer) from
            currentBase + the current pitch/filter settings. Call after any
            change to currentBase, pitchSemitones, filterType, or filterCutoffHz. */
        void recomputeCurrentFromBase();

        juce::AudioFormatManager formats;
        juce::ThreadPool pool { 1 };

        std::atomic<double> hostSampleRate { 44100.0 };

        // Background-thread-owned (see class comment) except where noted.
        juce::AudioBuffer<float> original;
        std::atomic<double> originalSampleRate { 44100.0 }; // written once per loadFile; read from getLiveState too
        std::atomic<int> originalLength { 0 };                 // ditto
        juce::AudioBuffer<float> currentBase; // the chopped/reordered result, before pitch/filter
        juce::String loadedFileName;
        juce::String currentProfileId { "bounce" };
        float pitchSemitones = 0.0f;
        juce::String filterType { "none" };
        float filterCutoffHz = 2000.0f;
        juce::int64 pressCount = 0;
        bool beatLock = true;
        BeatGrid::Tempo detected;     // from the loaded file
        double bpm = 0.0;             // in use: detected, or what the user typed
        double firstBeatSeconds = 0.0;
        int stepsPerBeat = 2;
        std::vector<int> lockedBars;
        juce::var lastChords; // ChordDetect result for the loaded file, guarded by metaLock

        Recipe recipe;                 // how currentBase was made from original
        std::vector<Snapshot> history; // most recent last, capped at 8
        std::vector<Snapshot> tray;    // hearted flips, capped at 8
        juce::String loadedPath, missingFile;
        juce::ValueTree pendingState;  // a saved state not (or not yet) restored
        bool followSong = true;

        // Guards loadedFileName/currentProfileId/pitchSemitones/filterType/
        // filterCutoffHz/tray/history - written only from the single
        // background pool thread, read from the message thread by
        // getLiveState(). Not audio-thread-critical, so a plain blocking
        // lock (not the SpinLock below) is fine on both sides.
        juce::CriticalSection metaLock;

        // Shared with the audio thread.
        juce::SpinLock currentLock;
        juce::AudioBuffer<float> current;
        std::atomic<bool> playing { false };
        std::atomic<juce::int64> playPos { 0 };
        std::atomic<float> gain { 0.9f };
        double currentBeats = 0.0;     // song beats in `current`; 0 = not on a grid
        int currentSlices = 0;
        juce::uint32 currentGeneration = 0;
        bool renderedToSong = false;   // stretched to the song, so Play can run with it

        SlicePlayer slices;
        juce::MidiBuffer keptMidi;     // audio thread, preallocated

        // Transport: written by the audio thread, tempo also read by the timer.
        std::atomic<double> hostBpm { 0.0 };
        bool hostPlaying = false;
        double hostPpq = 0.0;
        std::atomic<bool> ranWithSong { false };
        double renderedForBpm = 0.0;   // pool thread
        bool tempoHandled = false;     // message thread
        double timerBpm = 0.0;         // message thread: last tempo seen, to wait for it to settle

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Engine)
    };
}
