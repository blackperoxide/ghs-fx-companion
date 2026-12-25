#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>

/**
 * SlicePlayer: plays the slices of the current flip from MIDI (keyboard, MIDI
 * guitar, drum pads) or a click in the UI. Owned by Flip::Engine.
 *
 *   keys  - C1 (MIDI 36) is slice 1, each key up is the next slice
 *   order - any note at all plays the next slice in line, so a drum pad or one
 *           string is enough: you bring the rhythm, the chops come in order
 *
 * One slice at a time: a new hit cuts the last one off (with a short fade),
 * the way a chopped sample is normally played. Harder hits are louder.
 *
 * process() is audio thread only and never allocates or blocks. Everything
 * else may be called from any thread.
 */
class SlicePlayer
{
public:
    enum Map { keys = 0, order = 1 };
    static constexpr int firstKey = 36;

    void setEnabled(bool on) noexcept        { enabled = on; }
    bool isEnabled() const noexcept          { return enabled.load(); }
    void setMap(int m) noexcept              { map = m == order ? order : keys; }
    int getMap() const noexcept              { return map.load(); }
    /** true = a slice stops when the note is let go. Drum pads want false. */
    void setHoldToPlay(bool h) noexcept      { holdToPlay = h; }
    bool getHoldToPlay() const noexcept      { return holdToPlay.load(); }

    /** From the UI. Works even when MIDI playing is off. */
    void trigger(int slice) noexcept;
    /** Next "order" hit starts from slice 1 again. */
    void restartOrder() noexcept             { restart = true; }
    int getLastSlice() const noexcept        { return lastSlice.load(); }

    void prepare(double sampleRate) noexcept { sr = sampleRate; }

    /** Would this message be played (and so not belong to the Rack as well)? */
    bool takes(const juce::MidiMessage& m, int numSlices) const noexcept;

    /** Adds the sound of any playing slices to `out`. `generation` changes when
        `source` is a different buffer, which stops whatever was playing. */
    void process(const juce::MidiBuffer& midi, juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& source,
                 int numSlices, juce::uint32 generation, float gain) noexcept;

private:
    struct Voice
    {
        bool active = false;
        int note = -1;          // -1 = started by a click
        int pos = 0, end = 0;   // in source samples
        int age = 0;            // samples since the start, for the fade in
        int releaseLeft = -1;   // >= 0 while fading out
        float level = 0.0f;
    };

    void start(int slice, int note, float velocity, int numSlices, int sourceLength) noexcept;
    void release(Voice&) const noexcept;
    void renderVoices(juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& source, int from, int to, float gain) noexcept;
    int fadeSamples(double seconds) const noexcept { return juce::jmax(1, (int) (seconds * sr)); }

    double sr = 44100.0;
    std::array<Voice, 8> voices;
    juce::uint32 seenGeneration = 0;
    int nextInOrder = 0;

    std::atomic<bool> enabled { false }, holdToPlay { false }, restart { false };
    std::atomic<int> map { keys };
    std::atomic<int> clicked { -1 };
    std::atomic<int> lastSlice { -1 };
};
