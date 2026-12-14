#pragma once

#include <juce_core/juce_core.h>
#include <vector>

/**
 * ChordDetect: finds the key and the chord changes in a piece of the user's
 * own audio, entirely on this machine. Rule-based signal processing, no ML,
 * nothing uploaded:
 *   1. a chromagram - how much of each of the 12 pitch classes is sounding,
 *      every ~93 ms (FFT, bins folded onto the nearest semitone, upper
 *      harmonics weighted down);
 *   2. each frame scored against 36 chord templates (12 roots x major,
 *      minor and power/"5") plus "no chord" for near-silence;
 *   3. a Viterbi pass that charges a fixed cost for every chord change, so
 *      a passing note doesn't split a chord in two;
 *   4. the key from the whole file's chroma against the Krumhansl-Kessler
 *      major/minor profiles.
 * Power chords are their own quality because heavy guitar riffs are mostly
 * root + fifth: calling every E5 "E major" or "E minor" would be a guess.
 *
 * Pure and thread-agnostic: call it from a background thread (Flip runs it
 * on its job pool). A 5-minute stereo file takes well under a second.
 */
namespace ChordDetect
{
    enum Quality { major = 0, minor = 1, power = 2, numQualities = 3 };

    struct Segment
    {
        double startSeconds = 0.0, endSeconds = 0.0;
        int root = 0;            // pitch class 0 = C .. 11 = B
        int quality = major;     // Quality
        float confidence = 0.0f; // 0..1, mean template match over the segment
    };

    struct Key
    {
        int root = 0;
        bool minor = false;
        float confidence = 0.0f; // 0..1, how far the best key beats the runner-up
    };

    struct Result
    {
        Key key;
        std::vector<Segment> segments; // in time order, gaps = no chord (silence/noise)
        double lengthSeconds = 0.0;
    };

    struct Options
    {
        double minSegmentSeconds = 0.35; // shorter chords are merged into a neighbour
        float changePenalty = 0.12f;     // Viterbi cost of one chord change
        float silenceDb = -40.0f;        // frames this far below the loudest frame are "no chord"
        float bassWeight = 0.08f;        // nudge towards the chord whose root the bass (< 200 Hz) plays
    };

    /** mono: one channel of samples (mix down first). */
    Result analyse(const float* mono, int numSamples, double sampleRate, const Options& = {});

    /** "C", "Am", "E5" - spelled with flats for Db/Eb/Ab/Bb, sharp for F#. */
    juce::String chordName(int root, int quality);
    juce::String keyName(const Key&);   // "E minor"
    /** The chord's notes as MIDI numbers, root position, root in octave 3 (C3 = 48). Power = root, 5th, octave. */
    std::vector<int> chordNotes(int root, int quality);

    /** For the UI: {key:{root,minor,name,confidence}, length, segments:[{start,end,root,quality,name,confidence}]}. */
    juce::var toVar(const Result&);
}
