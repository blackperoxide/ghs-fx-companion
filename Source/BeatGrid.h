#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>

/**
 * BeatGrid: the tempo side of Flip. Finds a loop's tempo and first beat, and
 * builds flips whose every cut lands on the beat. Rule-based, local, no ML.
 *
 * Tempo comes from the file name when it says so ("break 92bpm.wav"), else
 * from an onset envelope's autocorrelation. It is a suggestion - the user can
 * type the real tempo, halve it or double it.
 *
 * Pure and thread-agnostic (Flip runs it on its job pool).
 */
namespace BeatGrid
{
    struct Tempo
    {
        double bpm = 0.0;            // 0 = none found
        double firstBeatSeconds = 0.0;
        float confidence = 0.0f;     // 0..1
        bool fromName = false;
    };

    /** "loop_92bpm", "92 BPM loop", "bpm92" -> 92. 0 if the name doesn't say. */
    double tempoFromName(const juce::String& fileName);

    /** knownBpm > 0 skips the tempo search and only finds the first beat. */
    Tempo detect(const juce::AudioBuffer<float>& audio, double sampleRate, double knownBpm = 0.0);

    /** Whole steps of a loop, in samples. Boundaries are computed from the
        start each time, so rounding never adds up to drift. */
    struct Grid
    {
        double samplesPerStep = 0.0;
        double firstStep = 0.0;      // sample position of step 0 in the source
        int stepsPerBeat = 4;
        int numSteps = 0;            // whole bars when there is at least one bar

        int stepsPerBar() const { return stepsPerBeat * 4; }
        int numBars() const { return numSteps / juce::jmax(1, stepsPerBar()); }
        /** Position in the flipped result (which starts on step 0). */
        int outPos(int step) const { return juce::roundToInt(step * samplesPerStep); }
        int length() const { return outPos(numSteps); }
        bool valid() const { return numSteps > 1 && samplesPerStep >= 64.0; }
    };

    Grid makeGrid(int numSamples, double sampleRate, double bpm, double firstBeatSeconds, int stepsPerBeat);

    /** How a profile behaves once it is on the beat. Chop lengths are in grid steps. */
    struct Style
    {
        int minSteps = 1, maxSteps = 2;
        float reverseProb = 0.0f;
        float restProb = 0.0f;       // chop replaced by silence
        float stutterProb = 0.0f;    // chop = its first half, played twice
        float pitchProb = 0.0f;      // chop shifted by a fourth, fifth or octave
        float keepGroove = 0.7f;     // chance a chop comes from the same place in some other bar
    };
    Style styleFor(const juce::String& profileId);

    /** The flip itself. The result is exactly grid.length() samples. `previous`
        (a result of the same grid) supplies the bars listed in lockedBars. */
    juce::AudioBuffer<float> build(const juce::AudioBuffer<float>& source, const Grid& grid, const Style& style,
                                   double sampleRate, juce::int64 seed,
                                   const juce::AudioBuffer<float>* previous = nullptr,
                                   const std::vector<int>& lockedBars = {});

    /** Plays an on-grid loop at another tempo without changing its pitch. Each beat
        is stretched on its own and placed exactly, so timing can't wander. `rate`
        is new tempo / old tempo. Returns a loop of round(length / rate) samples. */
    juce::AudioBuffer<float> retime(const juce::AudioBuffer<float>& loop, int numBeats, double rate);

    /** newBpm / oldBpm with doublings taken out (a 70 loop in a 140 song plays at its
        own speed), always within 0.71..1.42. `doublings` gets what was removed. */
    double foldedRate(double oldBpm, double newBpm, int& doublings);
}
