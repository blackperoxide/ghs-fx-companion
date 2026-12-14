#include "ChordEngine.h"
#include "ChordDetect.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace Chords
{
    namespace
    {
        constexpr int scaleCount = 6;
        constexpr int scales[scaleCount][7] = {
            { 0, 2, 4, 5, 7, 9, 11 }, // Major
            { 0, 2, 3, 5, 7, 8, 10 }, // Natural minor
            { 0, 2, 3, 5, 7, 9, 10 }, // Dorian
            { 0, 2, 4, 5, 7, 9, 10 }, // Mixolydian
            { 0, 2, 3, 5, 7, 8, 11 }, // Harmonic minor
            { 0, 1, 3, 5, 7, 8, 10 }, // Phrygian
        };

        // Borrowed / colour chords, relative to the key root. Which set is used
        // depends on whether the scale has a minor or major third.
        enum Triad { majorTriad, minorTriad, dimTriad };
        struct Colour { int offset; Triad triad; int seventh; const char* numeral; bool flatDegree; };
        constexpr Colour majorColours[numColourPads] = {
            { 5,  minorTriad, 10, "iv",   false }, // minor four, borrowed from minor
            { 8,  majorTriad, 11, "bVI",  true  },
            { 10, majorTriad, 10, "bVII", true  },
            { 2,  majorTriad, 10, "II",   false }, // V of V
            { 3,  majorTriad, 11, "bIII", true  },
            { 4,  majorTriad, 10, "III",  false }, // V of vi
        };
        constexpr Colour minorColours[numColourPads] = {
            { 5,  majorTriad, 10, "IV",   false }, // Dorian four
            { 7,  majorTriad, 10, "V",    false }, // harmonic-minor five
            { 1,  majorTriad, 11, "bII",  true  }, // Neapolitan
            { 0,  majorTriad, 11, "I",    false }, // Picardy major one
            { 2,  majorTriad, 10, "II",   false }, // V of V
            { 11, dimTriad,   9,  "vii\xc2\xb0", false }, // leading-tone diminished
        };

        const char* const sharpNames[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const char* const flatNames[12]  = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        const char* const neutralNames[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

        int clampScale(int s) noexcept { return juce::jlimit(0, scaleCount - 1, s); }
        int wrap12(int n) noexcept { return ((n % 12) + 12) % 12; }

        const Colour& colourFor(const Settings& s, int colourIndex) noexcept
        {
            return isMinorFamily(s.scale) ? minorColours[colourIndex] : majorColours[colourIndex];
        }

        bool inScale(const Settings& s, int relativePc) noexcept
        {
            for (int d = 0; d < 7; ++d)
                if (scales[clampScale(s.scale)][d] == relativePc)
                    return true;
            return false;
        }

        int rootOffset(const Settings& s, int pad) noexcept
        {
            return pad < numDiatonicPads ? scales[clampScale(s.scale)][pad]
                                         : colourFor(s, pad - numDiatonicPads).offset;
        }

        /** Chord tones above the root for a built-in pad: 3rd, 5th, 7th, 9th, 11th, 13th. */
        struct Tones { int third, fifth, seventh, ninth, eleventh, thirteenth; };

        Tones tonesFor(const Settings& s, int pad) noexcept
        {
            if (pad < numDiatonicPads)
            {
                // Stacked thirds inside the scale - the "scale-correct" extensions.
                const auto* sc = scales[clampScale(s.scale)];
                auto at = [&](int k) { const int st = pad + 2 * k; return sc[st % 7] + 12 * (st / 7) - sc[pad]; };
                return { at(1), at(2), at(3), at(4), at(5), at(6) };
            }
            const auto& col = colourFor(s, pad - numDiatonicPads);
            return { col.triad == majorTriad ? 4 : 3, col.triad == dimTriad ? 6 : 7, col.seventh, 14, 17, 21 };
        }

        /** Intervals above the chord root, ascending, for the chosen chord type. */
        ChordNotes intervalsFor(const Settings& s, int pad) noexcept
        {
            const auto t = tonesFor(s, pad);
            ChordNotes c;
            auto add = [&c](int i) { if (c.count < maxChordNotes) c.notes[(size_t) c.count++] = i; };

            switch (juce::jlimit(0, (int) numChordTypes - 1, s.chordType))
            {
                case seventh:    add(0); add(t.third); add(t.fifth); add(t.seventh); break;
                case ninth:      add(0); add(t.third); add(t.fifth); add(t.seventh); add(t.ninth); break;
                case eleventh:
                    // A natural 11 against a major 3rd is a clash: drop the 3rd (the
                    // classic "11" / sus sound). A #11 (Lydian) keeps it.
                    add(0);
                    if (!(t.third == 4 && t.eleventh == 17)) add(t.third);
                    add(t.fifth); add(t.seventh); add(t.ninth); add(t.eleventh);
                    break;
                case thirteenth:
                    // Fifth left out (it adds mud, not colour); the 11 only where it doesn't clash.
                    add(0); add(t.third); add(t.seventh); add(t.ninth);
                    if (t.third == 3 || t.eleventh == 18) add(t.eleventh);
                    add(t.thirteenth);
                    break;
                case sus2:       add(0); add(2); add(7); break;
                case sus4:       add(0); add(5); add(7); break;
                case add9:       add(0); add(t.third); add(t.fifth); add(14); break;
                case sixNine:    add(0); add(t.third); add(t.fifth); add(9); add(14); break;
                case triad:
                default:         add(0); add(t.third); add(t.fifth); break;
            }
            return c;
        }

        void sortNotes(ChordNotes& c) noexcept
        {
            std::sort(c.notes.begin(), c.notes.begin() + c.count);
        }

        double meanOf(const ChordNotes& c) noexcept
        {
            double sum = 0.0;
            for (int i = 0; i < c.count; ++i)
                sum += c.notes[(size_t) i];
            return c.count > 0 ? sum / c.count : 0.0;
        }

        // ---- naming: pitch-class masks relative to the root ----

        constexpr int mask(std::initializer_list<int> pcs)
        {
            int m = 0;
            for (int pc : pcs)
                m |= 1 << pc;
            return m;
        }

        struct Template { int bits; const char* suffix; };
        const Template templates[] = {
            { mask({ 0, 4, 7 }), "" },            { mask({ 0, 3, 7 }), "m" },
            { mask({ 0, 3, 6 }), "dim" },         { mask({ 0, 4, 8 }), "aug" },
            { mask({ 0, 2, 7 }), "sus2" },        { mask({ 0, 5, 7 }), "sus4" },
            { mask({ 0, 4, 7, 10 }), "7" },       { mask({ 0, 4, 7, 11 }), "maj7" },
            { mask({ 0, 3, 7, 10 }), "m7" },      { mask({ 0, 3, 6, 10 }), "m7b5" },
            { mask({ 0, 3, 6, 9 }), "dim7" },     { mask({ 0, 3, 7, 11 }), "m(maj7)" },
            { mask({ 0, 4, 8, 11 }), "maj7#5" },  { mask({ 0, 4, 8, 10 }), "7#5" },
            { mask({ 0, 4, 7, 9 }), "6" },        { mask({ 0, 3, 7, 9 }), "m6" },
            { mask({ 0, 2, 4, 7 }), "add9" },     { mask({ 0, 2, 3, 7 }), "madd9" },
            { mask({ 0, 2, 4, 7, 9 }), "6/9" },   { mask({ 0, 2, 3, 7, 9 }), "m6/9" },
            { mask({ 0, 2, 4, 7, 10 }), "9" },    { mask({ 0, 2, 4, 7, 11 }), "maj9" },
            { mask({ 0, 2, 3, 7, 10 }), "m9" },   { mask({ 0, 2, 3, 7, 11 }), "m(maj9)" },
            { mask({ 0, 1, 4, 7, 10 }), "7b9" },  { mask({ 0, 1, 3, 7, 10 }), "m7b9" },
            { mask({ 0, 2, 3, 6, 10 }), "m9b5" }, { mask({ 0, 1, 3, 6, 10 }), "m7b5b9" },
            { mask({ 0, 5, 7, 10 }), "7sus4" },   { mask({ 0, 2, 5, 7, 10 }), "11" },
            { mask({ 0, 2, 5, 7, 11 }), "maj9sus4" },
            { mask({ 0, 2, 3, 5, 7, 10 }), "m11" },   { mask({ 0, 1, 3, 5, 7, 10 }), "m11b9" },
            { mask({ 0, 2, 3, 5, 6, 10 }), "m11b5" }, { mask({ 0, 1, 3, 5, 6, 10 }), "m11b5b9" },
            { mask({ 0, 2, 4, 6, 7, 11 }), "maj9#11" }, { mask({ 0, 2, 4, 6, 7, 10 }), "9#11" },
            { mask({ 0, 2, 4, 7, 9, 10 }), "13" },    { mask({ 0, 2, 4, 7, 9, 11 }), "maj13" },
            { mask({ 0, 2, 3, 5, 7, 9, 10 }), "m13" }, { mask({ 0, 2, 3, 7, 9, 10 }), "m13" },
            { mask({ 0, 2, 4, 6, 7, 9, 11 }), "maj13#11" }, { mask({ 0, 2, 3, 5, 7, 8, 10 }), "m11b13" },
            { mask({ 0, 1, 4, 7, 9, 10 }), "13b9" }, { mask({ 0, 1, 3, 5, 7, 8, 10 }), "m11b9b13" },
            { mask({ 0, 1, 3, 5, 6, 8, 10 }), "m11b5b9b13" }, { mask({ 0, 2, 4, 6, 7, 9, 10 }), "13#11" },
        };

        /** Suffix for a pitch-class mask relative to a known root, allowing an omitted 5th. */
        bool suffixFor(int relMask, juce::String& out)
        {
            constexpr int fifthBit = 1 << 7;
            for (const auto& t : templates)
                if (relMask == t.bits || ((t.bits & fifthBit) != 0 && relMask == (t.bits & ~fifthBit)))
                {
                    out = t.suffix;
                    return true;
                }
            return false;
        }

        int relativeMask(const ChordNotes& c, int rootPc)
        {
            int m = 0;
            for (int i = 0; i < c.count; ++i)
                m |= 1 << wrap12(c.notes[(size_t) i] - rootPc);
            return m;
        }
    }

    Settings withChanges(Settings s, const juce::var& v)
    {
        if (!v.isObject())
            return s;
        s.root = (int) v.getProperty("root", s.root);
        s.scale = (int) v.getProperty("scale", s.scale);
        s.chordType = (int) v.getProperty("chordType", s.chordType);
        s.voicing = (int) v.getProperty("voicing", s.voicing);
        s.octave = (int) v.getProperty("octave", s.octave);
        s.smooth = (bool) v.getProperty("smooth", s.smooth);
        s.velocity = (int) v.getProperty("velocity", s.velocity);
        return s;
    }

    const juce::StringArray& scaleNames()
    {
        static const juce::StringArray names { "Major", "Minor", "Dorian", "Mixolydian", "Harmonic minor", "Phrygian" };
        return names;
    }

    const juce::StringArray& chordTypeNames()
    {
        static const juce::StringArray names { "Triad", "7th", "9th", "11th", "13th", "sus2", "sus4", "add9", "6/9" };
        return names;
    }

    bool isMinorFamily(int scale)
    {
        return scales[clampScale(scale)][2] == 3;
    }

    int padRootNote(const Settings& s, int pad) noexcept
    {
        return 12 * (juce::jlimit(1, 6, s.octave) + 1) + wrap12(s.root) + rootOffset(s, juce::jlimit(0, numBuiltInPads - 1, pad));
    }

    ChordNotes buildPadChord(const Settings& s, int pad, int rootNote) noexcept
    {
        auto c = intervalsFor(s, juce::jlimit(0, numBuiltInPads - 1, pad));
        for (int i = 0; i < c.count; ++i)
            c.notes[(size_t) i] += rootNote;
        return c;
    }

    ChordNotes voiceChord(const Settings& s, const ChordNotes& rootPosition, const ChordNotes* previousUpper,
                          ChordNotes& upperOut) noexcept
    {
        auto upper = rootPosition;

        if (s.smooth && previousUpper != nullptr && previousUpper->count > 0 && upper.count > 0)
        {
            // Every inversion, shifted an octave either way: keep the one whose
            // voices move least from the last chord, without drifting far from
            // where the chord would naturally sit.
            const double home = meanOf(rootPosition);
            const double prevMean = meanOf(*previousUpper);
            ChordNotes best = upper;
            double bestCost = 1.0e9;

            for (int inv = 0; inv < upper.count; ++inv)
            {
                ChordNotes cand = rootPosition;
                for (int i = 0; i < inv; ++i)
                    cand.notes[(size_t) i] += 12;
                sortNotes(cand);

                for (int shift = -12; shift <= 12; shift += 12)
                {
                    ChordNotes shifted = cand;
                    for (int i = 0; i < shifted.count; ++i)
                        shifted.notes[(size_t) i] += shift;

                    double cost = 0.0;
                    if (shifted.count == previousUpper->count)
                        for (int i = 0; i < shifted.count; ++i)
                            cost += std::abs(shifted.notes[(size_t) i] - previousUpper->notes[(size_t) i]);
                    else
                        cost = std::abs(meanOf(shifted) - prevMean) * shifted.count;

                    const double drift = std::abs(meanOf(shifted) - home);
                    if (drift > 7.0)
                        cost += (drift - 7.0) * 4.0;

                    if (cost < bestCost)
                    {
                        bestCost = cost;
                        best = shifted;
                    }
                }
            }
            upper = best;
        }

        upperOut = upper;
        auto out = upper;

        if (s.voicing == 1 && out.count >= 3)
        {
            // Open: lift the second-lowest voice an octave.
            out.notes[1] += 12;
            sortNotes(out);
        }
        else if (s.voicing == 2 && out.count < maxChordNotes && rootPosition.count > 0)
        {
            // Close + the chord's root an octave under the root-position chord.
            out.notes[(size_t) out.count++] = rootPosition.notes[0] - 12;
            sortNotes(out);
        }

        for (int i = 0; i < out.count; ++i)
            out.notes[(size_t) i] = juce::jlimit(0, 127, out.notes[(size_t) i]);
        return out;
    }

    int padForPitchClass(const Settings& s, int pitchClass) noexcept
    {
        const int rel = wrap12(pitchClass - s.root);
        const auto* sc = scales[clampScale(s.scale)];
        for (int d = 0; d < 7; ++d)
            if (sc[d] == rel)
                return d;
        // Notes outside the scale reach a colour chord built on that note, if there is one.
        for (int c = 0; c < numColourPads; ++c)
            if (colourFor(s, c).offset == rel && !inScale(s, rel))
                return numDiatonicPads + c;
        return -1;
    }

    bool prefersFlats(const Settings& s, int pad)
    {
        // Flat spellings for flat keys (by their relative major) and flat-degree colour chords.
        const int relMajor = isMinorFamily(s.scale) ? wrap12(s.root + 3) : wrap12(s.root);
        const bool flatKey = relMajor == 5 || relMajor == 10 || relMajor == 3 || relMajor == 8 || relMajor == 1 || relMajor == 6;
        const bool flatDegree = juce::isPositiveAndBelow(pad - numDiatonicPads, numColourPads)
                                && colourFor(s, pad - numDiatonicPads).flatDegree;
        return flatKey || flatDegree;
    }

    juce::String padNumeral(const Settings& s, int pad)
    {
        if (pad >= numBuiltInPads)
            return "L" + juce::String(pad - numBuiltInPads + 1);
        if (pad >= numDiatonicPads)
            return juce::String::fromUTF8(colourFor(s, pad - numDiatonicPads).numeral);

        static const char* const numerals[7] = { "I", "II", "III", "IV", "V", "VI", "VII" };
        const auto t = tonesFor(s, pad);
        juce::String n = numerals[pad];
        if (t.third == 3)
            n = n.toLowerCase();
        if (t.fifth == 6) n << juce::String::fromUTF8("\xc2\xb0");
        if (t.fifth == 8) n << "+";
        return n;
    }

    juce::String padName(const Settings& s, int pad)
    {
        pad = juce::jlimit(0, numBuiltInPads - 1, pad);
        const int pc = wrap12(s.root + rootOffset(s, pad));
        const auto* names = prefersFlats(s, pad) ? flatNames : sharpNames;

        const auto chord = intervalsFor(s, pad); // intervals = notes relative to a root of 0
        juce::String suffix;
        if (!suffixFor(relativeMask(chord, 0), suffix))
        {
            // Unusual stack (e.g. a Phrygian 13th): name the triad, say which extension.
            const auto t = tonesFor(s, pad);
            suffix = t.third == 3 ? (t.fifth == 6 ? "dim" : "m") : (t.fifth == 8 ? "aug" : "");
            suffix << "(" << chordTypeNames()[s.chordType] << ")";
        }
        return juce::String(names[pc]) + suffix;
    }

    juce::String noteName(int midiNote, int spelling)
    {
        const auto* names = spelling < 0 ? flatNames : spelling > 0 ? sharpNames : neutralNames;
        return juce::String(names[wrap12(midiNote)]) + juce::String(midiNote / 12 - 1);
    }

    juce::String nameForNotes(const ChordNotes& c)
    {
        if (c.count == 0)
            return {};

        ChordNotes sorted = c;
        sortNotes(sorted);
        const int bassPc = wrap12(sorted.notes[0]);

        // Try the bass note as the root first, then every other chord tone (a slash chord).
        for (int i = 0; i < sorted.count; ++i)
        {
            const int rootPc = wrap12(sorted.notes[(size_t) i]);
            juce::String suffix;
            if (suffixFor(relativeMask(sorted, rootPc), suffix))
            {
                auto name = juce::String(neutralNames[rootPc]) + suffix;
                if (rootPc != bassPc)
                    name << "/" << neutralNames[bassPc];
                return name;
            }
        }

        juce::StringArray parts;
        for (int i = 0; i < sorted.count; ++i)
            parts.add(neutralNames[wrap12(sorted.notes[(size_t) i])]);
        return parts.joinIntoString(" ");
    }

    // ============================================================ Engine

    void Engine::prepare(double newSampleRate, int)
    {
        sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
        for (auto& a : active)
            a = {};
        for (auto& slot : refCount)
            slot.fill(0);
        hasLastUpper = false;
        loopPlaying = false;
        livePadMask.store(0);
        liveLoopStep.store(-1);
        liveNoteCount.store(0);
    }

    void Engine::setSettings(const Settings& s) noexcept
    {
        sRoot.store(wrap12(s.root));
        sScale.store(clampScale(s.scale));
        sChordType.store(juce::jlimit(0, (int) numChordTypes - 1, s.chordType));
        sVoicing.store(juce::jlimit(0, 2, s.voicing));
        sOctave.store(juce::jlimit(1, 6, s.octave));
        sSmooth.store(s.smooth);
        sVelocity.store(juce::jlimit(1, 127, s.velocity));
    }

    Settings Engine::getSettings() const noexcept
    {
        Settings s;
        s.root = sRoot.load();
        s.scale = sScale.load();
        s.chordType = sChordType.load();
        s.voicing = sVoicing.load();
        s.octave = sOctave.load();
        s.smooth = sSmooth.load();
        s.velocity = sVelocity.load();
        return s;
    }

    void Engine::setTargetSlot(int slot) noexcept
    {
        targetSlot.store(juce::jlimit(-1, maxSlots - 1, slot));
    }

    void Engine::push(EventType type, int pad) noexcept
    {
        const auto scope = fifo.write(1);
        if (scope.blockSize1 > 0)
            fifoBuf[(size_t) scope.startIndex1] = { type, pad };
        else if (scope.blockSize2 > 0)
            fifoBuf[(size_t) scope.startIndex2] = { type, pad };
    }

    void Engine::padDown(int pad) noexcept { if (juce::isPositiveAndBelow(pad, numPads)) push(EventType::padDown, pad); }
    void Engine::padUp(int pad) noexcept   { if (juce::isPositiveAndBelow(pad, numPads)) push(EventType::padUp, pad); }
    void Engine::allOff() noexcept         { push(EventType::allOff, -1); }

    void Engine::playProgression(const juce::Array<int>& pads, int bars) noexcept
    {
        int n = 0;
        for (int p : pads)
            if (juce::isPositiveAndBelow(p, numPads) && n < maxProgressionLength)
                progression[(size_t) n++].store(p);
        progressionLength.store(n);
        barsPerChord.store(juce::jlimit(1, 4, bars));
        push(n > 0 ? EventType::loopStart : EventType::loopStop, -1);
    }

    void Engine::stopProgression() noexcept { push(EventType::loopStop, -1); }

    void Engine::toggleProgressionLoop() noexcept
    {
        if (liveLoopStep.load() >= 0)
            push(EventType::loopStop, -1);
        else if (progressionLength.load() > 0)
            push(EventType::loopStart, -1);
    }

    // ------------------------------------------------------------ library

    int Engine::importLibrary(const juce::Array<juce::File>& midiFiles)
    {
        std::vector<ChordNotes> found;
        int space;
        {
            const juce::SpinLock::ScopedLockType lock(libraryLock);
            space = maxLibraryPads - libraryCount;
        }

        for (const auto& file : midiFiles)
        {
            if ((int) found.size() >= space)
                break;

            juce::FileInputStream in(file);
            juce::MidiFile midi;
            if (!in.openedOk() || !midi.readFrom(in))
                continue;

            // Every note-on in the file, all tracks merged, in time order.
            struct On { double time; int note; };
            std::vector<On> ons;
            for (int t = 0; t < midi.getNumTracks(); ++t)
                if (const auto* track = midi.getTrack(t))
                    for (int i = 0; i < track->getNumEvents(); ++i)
                        if (const auto& m = track->getEventPointer(i)->message; m.isNoteOn())
                            ons.push_back({ m.getTimeStamp(), m.getNoteNumber() });
            std::sort(ons.begin(), ons.end(), [](const On& a, const On& b)
                      { return a.time != b.time ? a.time < b.time : a.note < b.note; });

            // Notes starting within a 32nd of each other are one chord (allows for
            // humanized timing in chord packs).
            const int tpq = midi.getTimeFormat() > 0 ? midi.getTimeFormat() : 960;
            const double tolerance = tpq / 8.0;

            ChordNotes group;
            double groupStart = -1.0e9;
            auto flush = [&]
            {
                if (group.count >= 2 && (int) found.size() < space)
                {
                    sortNotes(group);
                    const bool repeat = !found.empty() && found.back().count == group.count
                                        && std::equal(group.notes.begin(), group.notes.begin() + group.count, found.back().notes.begin());
                    if (!repeat)
                        found.push_back(group);
                }
                group = {};
            };
            for (const auto& on : ons)
            {
                if (on.time - groupStart > tolerance)
                {
                    flush();
                    groupStart = on.time;
                }
                bool dup = false;
                for (int i = 0; i < group.count; ++i)
                    dup = dup || group.notes[(size_t) i] == on.note;
                if (!dup && group.count < maxChordNotes)
                    group.notes[(size_t) group.count++] = on.note;
            }
            flush();
        }

        if (found.empty())
            return 0;

        {
            const juce::SpinLock::ScopedLockType lock(libraryLock);
            for (const auto& c : found)
                if (libraryCount < maxLibraryPads)
                    library[(size_t) libraryCount++] = c;
        }
        for (const auto& c : found)
            libraryNames.add(nameForNotes(c));
        return (int) found.size();
    }

    void Engine::clearLibrary()
    {
        {
            const juce::SpinLock::ScopedLockType lock(libraryLock);
            libraryCount = 0;
        }
        libraryNames.clear();
    }

    void Engine::removeLibraryPad(int index)
    {
        {
            const juce::SpinLock::ScopedLockType lock(libraryLock);
            if (!juce::isPositiveAndBelow(index, libraryCount))
                return;
            for (int i = index; i < libraryCount - 1; ++i)
                library[(size_t) i] = library[(size_t) i + 1];
            --libraryCount;
        }
        libraryNames.remove(index);
    }

    int Engine::addLibraryChord(const ChordNotes& chord, const juce::String& name)
    {
        if (chord.count < 2)
            return -1;
        ChordNotes c = chord;
        sortNotes(c);
        int index = -1;
        {
            const juce::SpinLock::ScopedLockType lock(libraryLock);
            if (libraryCount < maxLibraryPads)
            {
                index = libraryCount;
                library[(size_t) libraryCount++] = c;
            }
        }
        if (index < 0)
            return -1;
        libraryNames.add(name.isNotEmpty() ? name : nameForNotes(c));
        return numBuiltInPads + index;
    }

    juce::var Engine::applyDetectedChords(const juce::var& detected)
    {
        auto settings = getSettings();
        const auto key = detected.getProperty("key", {});
        if (key.isObject())
        {
            settings.root = juce::jlimit(0, 11, (int) key.getProperty("root", settings.root));
            settings.scale = (bool) key.getProperty("minor", false) ? 1 : 0; // "Major" / "Minor" in scaleNames()
            setSettings(settings);
        }

        // Built-in pads as plain triads, to compare root + quality whatever chord type is picked.
        auto triad = settings;
        triad.chordType = Chords::triad;
        struct PadShape { int rootPc, third; };
        std::array<PadShape, numBuiltInPads> shapes {};
        for (int p = 0; p < numBuiltInPads; ++p)
        {
            const auto c = buildPadChord(triad, p, padRootNote(triad, p));
            shapes[(size_t) p] = { c.count > 0 ? c.notes[0] % 12 : -1, c.count > 1 ? c.notes[1] - c.notes[0] : 0 };
        }

        juce::Array<juce::var> pads;
        int added = 0, skipped = 0;
        if (const auto* chords = detected.getProperty("chords", {}).getArray())
        {
            for (const auto& ch : *chords)
            {
                if (pads.size() >= maxProgressionLength)
                    break;
                const int root = (((int) ch.getProperty("root", 0)) % 12 + 12) % 12;
                const int quality = juce::jlimit(0, (int) ChordDetect::numQualities - 1, (int) ch.getProperty("quality", 0));

                int pad = -1;
                if (quality != ChordDetect::power)
                {
                    const int wantThird = quality == ChordDetect::minor ? 3 : 4;
                    for (int p = 0; p < numBuiltInPads && pad < 0; ++p)
                        if (shapes[(size_t) p].rootPc == root && shapes[(size_t) p].third == wantThird)
                            pad = p;
                }

                if (pad < 0)
                {
                    ChordNotes notes;
                    for (int n : ChordDetect::chordNotes(root, quality))
                        if (notes.count < maxChordNotes)
                            notes.notes[(size_t) notes.count++] = n;
                    sortNotes(notes);

                    int existing = -1;
                    {
                        const juce::SpinLock::ScopedLockType lock(libraryLock);
                        for (int i = 0; i < libraryCount && existing < 0; ++i)
                            if (library[(size_t) i].count == notes.count
                                && std::equal(notes.notes.begin(), notes.notes.begin() + notes.count, library[(size_t) i].notes.begin()))
                                existing = i;
                    }
                    if (existing >= 0)
                        pad = numBuiltInPads + existing;
                    else if ((pad = addLibraryChord(notes, ChordDetect::chordName(root, quality))) >= 0)
                        ++added;
                }

                if (pad < 0)
                    ++skipped;
                pads.add(pad);
            }
        }

        auto* o = new juce::DynamicObject();
        o->setProperty("pads", pads);
        o->setProperty("added", added);
        o->setProperty("skipped", skipped);
        return juce::var(o);
    }

    // ------------------------------------------------------------ audio thread

    bool Engine::chordForPad(int pad, int rootNote, const Settings& s, ChordNotes& previous, bool& hasPrevious,
                             ChordNotes& out) const noexcept
    {
        if (pad < numBuiltInPads)
        {
            ChordNotes upper;
            out = voiceChord(s, buildPadChord(s, pad, rootNote), hasPrevious ? &previous : nullptr, upper);
            previous = upper;
            hasPrevious = true;
            return out.count > 0;
        }

        const juce::SpinLock::ScopedTryLockType lock(libraryLock);
        const int index = pad - numBuiltInPads;
        if (!lock.isLocked() || index >= libraryCount)
            return false;
        out = library[(size_t) index]; // exactly as voiced in the chord pack
        previous = out;
        hasPrevious = true;
        return out.count > 0;
    }

    void Engine::trigger(int id, int pad, int rootNote, int velocity, int slot, int offset,
                         const Settings& s, juce::MidiBuffer* perSlot, int numSlots) noexcept
    {
        if (!juce::isPositiveAndBelow(slot, juce::jmin(numSlots, maxSlots)))
            return;
        if (active[(size_t) id].on)
            release(id, offset, perSlot, numSlots);

        ChordNotes voiced;
        if (!chordForPad(pad, rootNote, s, lastUpper, hasLastUpper, voiced))
            return;

        const auto vel = (juce::uint8) juce::jlimit(1, 127, velocity);
        for (int i = 0; i < voiced.count; ++i)
        {
            const int note = voiced.notes[(size_t) i];
            if (refCount[(size_t) slot][(size_t) note]++ == 0)
                perSlot[slot].addEvent(juce::MidiMessage::noteOn(1, note, vel), offset);
            liveNotes[(size_t) i].store(note);
        }
        liveNoteCount.store(voiced.count);
        active[(size_t) id] = { voiced, slot, pad, true };
    }

    void Engine::release(int id, int offset, juce::MidiBuffer* perSlot, int numSlots) noexcept
    {
        auto& a = active[(size_t) id];
        if (!a.on)
            return;
        for (int i = 0; i < a.notes.count; ++i)
        {
            const int note = a.notes.notes[(size_t) i];
            auto& count = refCount[(size_t) a.slot][(size_t) note];
            if (count > 0 && --count == 0 && a.slot < numSlots)
                perSlot[a.slot].addEvent(juce::MidiMessage::noteOff(1, note), offset);
        }
        a.on = false;
    }

    void Engine::releaseAll(int offset, juce::MidiBuffer* perSlot, int numSlots) noexcept
    {
        for (int id = 0; id < numTriggers; ++id)
            release(id, offset, perSlot, numSlots);
    }

    void Engine::process(const juce::MidiBuffer& hostMidi, juce::MidiBuffer* perSlot, int numSlots,
                         int numSamples, double bpm) noexcept
    {
        if (bpm > 20.0 && bpm < 400.0)
            hostBpm.store(bpm);
        const double tempo = hostBpm.load();

        const auto s = getSettings();
        const int target = targetSlot.load();
        const bool oneFingerNow = oneFinger.load();

        if (target != lastTarget)
        {
            // Release on the old slot, and silence the new one: a Rack reorder
            // moves the target with its plugin, which may still be holding notes.
            releaseAll(0, perSlot, numSlots);
            if (juce::isPositiveAndBelow(target, numSlots))
                perSlot[target].addEvent(juce::MidiMessage::allNotesOff(1), 0);
            loopPlaying = false;
            lastTarget = target;
        }

        if (lastOneFinger && !oneFingerNow)
            for (int id = 0; id < padTriggerBase; ++id)
                release(id, 0, perSlot, numSlots);
        lastOneFinger = oneFingerNow;

        // UI pads and loop control.
        {
            const auto scope = fifo.read(fifo.getNumReady());
            auto handle = [&](const Event& e)
            {
                switch (e.type)
                {
                    case EventType::padDown:
                        trigger(padTriggerBase + e.pad, e.pad,
                                e.pad < numBuiltInPads ? padRootNote(s, e.pad) : 0,
                                s.velocity, target, 0, s, perSlot, numSlots);
                        break;
                    case EventType::padUp:
                        release(padTriggerBase + e.pad, 0, perSlot, numSlots);
                        break;
                    case EventType::allOff:
                        releaseAll(0, perSlot, numSlots);
                        loopPlaying = false;
                        break;
                    case EventType::loopStart:
                        release(loopTrigger, 0, perSlot, numSlots);
                        loopPlaying = true;
                        loopStep = -1;
                        samplesUntilNextStep = 0.0;
                        break;
                    case EventType::loopStop:
                        release(loopTrigger, 0, perSlot, numSlots);
                        loopPlaying = false;
                        break;
                }
            };
            for (int i = 0; i < scope.blockSize1; ++i) handle(fifoBuf[(size_t) (scope.startIndex1 + i)]);
            for (int i = 0; i < scope.blockSize2; ++i) handle(fifoBuf[(size_t) (scope.startIndex2 + i)]);
        }

        // One-finger: a scale note from the user's keyboard plays that degree's
        // chord, rooted on the key they pressed (so they choose the register).
        if (oneFingerNow && target >= 0)
        {
            for (const auto metadata : hostMidi)
            {
                const auto msg = metadata.getMessage();
                const int pos = juce::jlimit(0, juce::jmax(0, numSamples - 1), metadata.samplePosition);
                if (msg.isNoteOn())
                {
                    const int pad = padForPitchClass(s, msg.getNoteNumber());
                    if (pad >= 0)
                        trigger(msg.getNoteNumber(), pad, msg.getNoteNumber(), (int) msg.getVelocity(), target, pos, s, perSlot, numSlots);
                }
                else if (msg.isNoteOff())
                {
                    release(msg.getNoteNumber(), pos, perSlot, numSlots);
                }
            }
        }

        // Loop audition: free-running at the host tempo, one chord every
        // barsPerChord bars of 4/4 - not locked to the DAW's bar lines.
        if (loopPlaying)
        {
            const int length = progressionLength.load();
            const double samplesPerStep = sampleRate * 60.0 / tempo * 4.0 * barsPerChord.load();
            double pos = samplesUntilNextStep;
            while (length > 0 && pos < numSamples)
            {
                const int offset = juce::jlimit(0, juce::jmax(0, numSamples - 1), (int) pos);
                loopStep = (loopStep + 1) % length;
                const int pad = progression[(size_t) loopStep].load();
                trigger(loopTrigger, pad, pad < numBuiltInPads ? padRootNote(s, pad) : 0,
                        s.velocity, target, offset, s, perSlot, numSlots);
                pos += samplesPerStep;
            }
            samplesUntilNextStep = pos - numSamples;
            if (length == 0)
                loopPlaying = false;
        }

        int padMask = 0;
        for (const auto& a : active)
            if (a.on && a.pad >= 0)
                padMask |= 1 << a.pad;
        livePadMask.store(padMask);
        liveLoopStep.store(loopPlaying ? loopStep : -1);
    }

    // ------------------------------------------------------------ message thread

    namespace
    {
        juce::var notesToVar(const ChordNotes& c, int spelling = 0)
        {
            juce::Array<juce::var> arr;
            for (int i = 0; i < c.count; ++i)
                arr.add(noteName(c.notes[(size_t) i], spelling));
            return arr;
        }
    }

    juce::var Engine::getState()
    {
        const auto s = getSettings();
        auto* o = new juce::DynamicObject();
        o->setProperty("root", s.root);
        o->setProperty("scale", s.scale);
        o->setProperty("chordType", s.chordType);
        o->setProperty("voicing", s.voicing);
        o->setProperty("octave", s.octave);
        o->setProperty("smooth", s.smooth);
        o->setProperty("velocity", s.velocity);
        o->setProperty("targetSlot", targetSlot.load());
        o->setProperty("oneFinger", oneFinger.load());
        o->setProperty("family", isMinorFamily(s.scale) ? "minor" : "major");
        o->setProperty("hostBpm", hostBpm.load());
        o->setProperty("numBuiltInPads", numBuiltInPads);
        o->setProperty("maxLibraryPads", maxLibraryPads);

        juce::Array<juce::var> scaleList, typeList;
        for (const auto& n : scaleNames())
            scaleList.add(n);
        for (const auto& n : chordTypeNames())
            typeList.add(n);
        o->setProperty("scales", scaleList);
        o->setProperty("chordTypes", typeList);

        juce::Array<juce::var> pads;
        for (int p = 0; p < numBuiltInPads; ++p)
        {
            auto* pad = new juce::DynamicObject();
            pad->setProperty("index", p);
            pad->setProperty("name", padName(s, p));
            pad->setProperty("numeral", padNumeral(s, p));
            pad->setProperty("kind", p < numDiatonicPads ? "diatonic" : "colour");
            pad->setProperty("notes", notesToVar(buildPadChord(s, p, padRootNote(s, p)), prefersFlats(s, p) ? -1 : 1));
            pads.add(juce::var(pad));
        }

        std::array<ChordNotes, maxLibraryPads> libCopy;
        int libCount;
        {
            const juce::SpinLock::ScopedLockType lock(libraryLock);
            libCopy = library;
            libCount = libraryCount;
        }
        for (int i = 0; i < libCount; ++i)
        {
            auto* pad = new juce::DynamicObject();
            pad->setProperty("index", numBuiltInPads + i);
            pad->setProperty("name", libraryNames[i]);
            pad->setProperty("numeral", padNumeral(s, numBuiltInPads + i));
            pad->setProperty("kind", "library");
            pad->setProperty("notes", notesToVar(libCopy[(size_t) i]));
            pads.add(juce::var(pad));
        }
        o->setProperty("pads", pads);
        return juce::var(o);
    }

    juce::var Engine::getLiveState()
    {
        auto* o = new juce::DynamicObject();
        o->setProperty("padMask", livePadMask.load());
        o->setProperty("loopStep", liveLoopStep.load());
        ChordNotes last;
        last.count = juce::jlimit(0, maxChordNotes, liveNoteCount.load());
        for (int i = 0; i < last.count; ++i)
            last.notes[(size_t) i] = liveNotes[(size_t) i].load();
        o->setProperty("lastNotes", notesToVar(last));
        o->setProperty("lastName", nameForNotes(last));
        return juce::var(o);
    }

    juce::var Engine::toVar() const
    {
        const auto s = getSettings();
        auto* o = new juce::DynamicObject();
        o->setProperty("root", s.root);
        o->setProperty("scale", s.scale);
        o->setProperty("chordType", s.chordType);
        o->setProperty("voicing", s.voicing);
        o->setProperty("octave", s.octave);
        o->setProperty("smooth", s.smooth);
        o->setProperty("velocity", s.velocity);
        o->setProperty("targetSlot", targetSlot.load());
        o->setProperty("oneFinger", oneFinger.load());

        juce::Array<juce::var> lib;
        {
            const juce::SpinLock::ScopedLockType lock(libraryLock);
            for (int i = 0; i < libraryCount; ++i)
            {
                juce::Array<juce::var> notes;
                for (int n = 0; n < library[(size_t) i].count; ++n)
                    notes.add(library[(size_t) i].notes[(size_t) n]);
                lib.add(notes);
            }
        }
        o->setProperty("library", lib);
        return juce::var(o);
    }

    void Engine::fromVar(const juce::var& v)
    {
        if (!v.isObject())
            return;
        Settings s;
        s.root = (int) v.getProperty("root", 0);
        s.scale = (int) v.getProperty("scale", 0);
        s.chordType = (int) v.getProperty("chordType", 0);
        s.voicing = (int) v.getProperty("voicing", 0);
        s.octave = (int) v.getProperty("octave", 3);
        s.smooth = (bool) v.getProperty("smooth", true);
        s.velocity = (int) v.getProperty("velocity", 96);
        setSettings(s);
        setTargetSlot((int) v.getProperty("targetSlot", -1));
        setOneFinger((bool) v.getProperty("oneFinger", false));

        std::array<ChordNotes, maxLibraryPads> lib {};
        int count = 0;
        juce::StringArray names;
        if (const auto* arr = v.getProperty("library", juce::var()).getArray())
            for (const auto& chord : *arr)
            {
                if (count >= maxLibraryPads)
                    break;
                ChordNotes c;
                if (const auto* notes = chord.getArray())
                    for (const auto& n : *notes)
                        if (c.count < maxChordNotes)
                            c.notes[(size_t) c.count++] = juce::jlimit(0, 127, (int) n);
                if (c.count > 0)
                {
                    names.add(nameForNotes(c));
                    lib[(size_t) count++] = c;
                }
            }
        {
            const juce::SpinLock::ScopedLockType lock(libraryLock);
            library = lib;
            libraryCount = count;
        }
        libraryNames = names;
    }

    juce::File Engine::exportMidi(const juce::Array<int>& pads, int bars, const juce::String& label)
    {
        const auto s = getSettings();
        const double bpm = hostBpm.load();
        constexpr int ppq = 960;
        const int ticksPerChord = ppq * 4 * juce::jlimit(1, 4, bars);

        juce::MidiMessageSequence seq;
        auto tempo = juce::MidiMessage::tempoMetaEvent((int) std::round(60000000.0 / bpm));
        tempo.setTimeStamp(0);
        seq.addEvent(tempo);
        auto sig = juce::MidiMessage::timeSignatureMetaEvent(4, 4);
        sig.setTimeStamp(0);
        seq.addEvent(sig);

        ChordNotes previous;
        bool hasPrevious = false;
        int tick = 0;
        for (int pad : pads)
        {
            if (!juce::isPositiveAndBelow(pad, numPads))
                continue;
            ChordNotes voiced;
            if (!chordForPad(pad, pad < numBuiltInPads ? padRootNote(s, pad) : 0, s, previous, hasPrevious, voiced))
                continue;
            for (int i = 0; i < voiced.count; ++i)
            {
                auto on = juce::MidiMessage::noteOn(1, voiced.notes[(size_t) i], (juce::uint8) s.velocity);
                on.setTimeStamp(tick);
                auto off = juce::MidiMessage::noteOff(1, voiced.notes[(size_t) i]);
                off.setTimeStamp(tick + ticksPerChord - 1);
                seq.addEvent(on);
                seq.addEvent(off);
            }
            tick += ticksPerChord;
        }
        if (tick == 0)
            return {};
        seq.updateMatchedPairs();

        juce::MidiFile midi;
        midi.setTicksPerQuarterNote(ppq);
        midi.addTrack(seq);

        const auto keyLabel = juce::String(neutralNames[s.root]) + " " + scaleNames()[s.scale];
        const auto safeLabel = juce::File::createLegalFileName(label.isNotEmpty() ? label : juce::String("Chords"));

        auto folder = juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                          .getChildFile("GHS").getChildFile("Studio").getChildFile("Chords");
        folder.createDirectory();
        auto file = folder.getNonexistentChildFile(safeLabel + " - " + keyLabel + " - " + juce::String((int) std::round(bpm)) + "bpm", ".mid", false);

        {
            juce::FileOutputStream out(file);
            if (!out.openedOk() || !midi.writeTo(out))
                return {};
        }
        file.revealToUser();
        return file;
    }
}
