#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <atomic>

/**
 * Chords: rule-based chord pads (the "One Chords" idea, without any AI).
 * Pick a key and scale and you get the seven chords that belong to it, six
 * borrowed "colour" chords, and up to 16 "Library" pads imported from the
 * user's own MIDI chord packs (played exactly as voiced in the file). Chord
 * types run from triads through 7ths, 9ths, 11ths and 13ths, plus sus2/sus4,
 * add9 and 6/9. Everything plays through one chosen Rack slot's instrument:
 *   - by pressing pads in the UI (mouse or computer keys),
 *   - by "one-finger" mode: single notes from the user's own MIDI keyboard
 *     become full chords (the scale note picks the chord) - the user still
 *     performs every chord change themselves,
 *   - by auditioning a progression as a loop at the host tempo.
 * A progression can also be exported as a .mid file to drag into the DAW.
 *
 * All chord building and note on/off bookkeeping happens on the audio
 * thread (allocation-free, fixed-size arrays), so pads, one-finger and the
 * loop share one voice-leading memory and never leave a stuck note.
 */
namespace Chords
{
    constexpr int maxChordNotes = 8;
    constexpr int numDiatonicPads = 7;
    constexpr int numColourPads = 6;
    constexpr int numBuiltInPads = numDiatonicPads + numColourPads; // 13
    constexpr int maxLibraryPads = 16;
    constexpr int numPads = numBuiltInPads + maxLibraryPads;        // 29 - fits a 32-bit live mask
    constexpr int maxProgressionLength = 8;

    /** Chord types, in UI order. */
    enum ChordType { triad, seventh, ninth, eleventh, thirteenth, sus2, sus4, add9, sixNine, numChordTypes };

    struct Settings
    {
        int root = 0;       // 0 = C .. 11 = B
        int scale = 0;      // index into scaleNames()
        int chordType = 0;  // ChordType
        int voicing = 0;    // 0 close, 1 open, 2 close + bass note
        int octave = 3;     // register of the key's root (C3 = MIDI 48)
        bool smooth = true; // pick the inversion nearest the last chord
        int velocity = 96;
    };

    struct ChordNotes
    {
        std::array<int, maxChordNotes> notes {};
        int count = 0;
    };

    /** `base` with whatever of root/scale/chordType/voicing/octave/smooth/velocity `changes` holds. */
    Settings withChanges(Settings base, const juce::var& changes);

    const juce::StringArray& scaleNames();
    const juce::StringArray& chordTypeNames();
    bool isMinorFamily(int scale);

    /** Root-position chord for a built-in pad, root at rootNote. Pure, allocation-free. */
    ChordNotes buildPadChord(const Settings&, int pad, int rootNote) noexcept;
    /** The MIDI note a built-in pad's root sits on at the settings' octave. */
    int padRootNote(const Settings&, int pad) noexcept;
    /** Applies smoothing (against previousUpper, if any), open spread and bass. Pure, allocation-free. */
    ChordNotes voiceChord(const Settings&, const ChordNotes& rootPosition, const ChordNotes* previousUpper,
                          ChordNotes& upperOut) noexcept;
    /** Which built-in pad a played pitch class (0-11) triggers in one-finger mode, -1 = none. */
    int padForPitchClass(const Settings&, int pitchClass) noexcept;

    juce::String padName(const Settings&, int pad);    // e.g. "Am7", built-in pads only
    juce::String padNumeral(const Settings&, int pad); // e.g. "vi", "bVII", built-in pads only
    /** Best-effort chord name for any set of notes ("Cmaj7", "Dm9/F"), else the note names. */
    juce::String nameForNotes(const ChordNotes&);
    /** "C3". spelling: -1 flats, +1 sharps, 0 the usual mix (Eb, F#, Bb...). */
    juce::String noteName(int midiNote, int spelling = 0);
    /** Whether a built-in pad's chord is spelled with flats in this key. */
    bool prefersFlats(const Settings&, int pad);

    class Engine
    {
    public:
        Engine() = default;

        /** Message thread, audio stopped. */
        void prepare(double sampleRate, int samplesPerBlock);

        // --- message thread ---
        void setSettings(const Settings&) noexcept;
        Settings getSettings() const noexcept;
        void setTargetSlot(int slot) noexcept; // -1 = none
        int getTargetSlot() const noexcept { return targetSlot.load(); }
        void setOneFinger(bool on) noexcept { oneFinger.store(on); }
        bool getOneFinger() const noexcept { return oneFinger.load(); }

        void padDown(int pad) noexcept;
        void padUp(int pad) noexcept;
        void allOff() noexcept;
        void playProgression(const juce::Array<int>& pads, int barsPerChord) noexcept;
        void stopProgression() noexcept;
        /** Starts the last progression sent by playProgression, or stops it if it's playing (for a pedal). */
        void toggleProgressionLoop() noexcept;

        /** Reads chords out of MIDI files (notes that start together = one chord)
            and appends them as Library pads until all 16 are used. Returns how many were added. */
        int importLibrary(const juce::Array<juce::File>& midiFiles);
        void clearLibrary();
        void removeLibraryPad(int libraryIndex);

        /** Adds one chord as a Library pad (played exactly as given). Returns its pad
            index, or -1 if the library is full or the chord has under 2 notes. */
        int addLibraryChord(const ChordNotes&, const juce::String& name);

        /** Takes chords found in audio (Flip > Find chords):
            {key:{root,minor}, chords:[{root,quality}...]} with ChordDetect qualities.
            Sets the key (Major or Minor scale; other settings kept), then gives each chord
            a pad: a built-in pad in that key with the same root and major/minor quality,
            else a Library pad voiced as found - power chords stay root + 5th + octave -
            reusing an identical Library pad when there is one. Returns
            {pads:[pad index per chord, -1 = no room], added, skipped}. Message thread. */
        juce::var applyDetectedChords(const juce::var& detected);

        /** Writes the progression (one chord per barsPerChord bars, 4/4) to
            ~/Music/GHS/Studio/Chords and reveals it. Returns the file, or {} on failure. */
        juce::File exportMidi(const juce::Array<int>& pads, int barsPerChord, const juce::String& label);

        double getHostBpm() const noexcept { return hostBpm.load(); }

        juce::var getState();     // settings, pads (names/numerals/notes), family, library
        juce::var getLiveState(); // pads sounding, loop step, last chord's notes

        juce::var toVar() const;
        void fromVar(const juce::var&);

        // --- audio thread ---
        /** Once per block before the rack runs. Reads one-finger notes from
            hostMidi (when on), plays pad/loop events, and writes the chord
            notes into perSlot[slot] (each buffer cleared by the caller). */
        void process(const juce::MidiBuffer& hostMidi, juce::MidiBuffer* perSlot, int numSlots,
                     int numSamples, double bpm) noexcept;

        /** True for the slot that should get chords instead of raw host notes
            (one-finger mode on and this is the target). */
        bool stripsHostNotesFor(int slot) const noexcept
        {
            return oneFinger.load() && slot >= 0 && slot == targetSlot.load();
        }

    private:
        enum class EventType : int { padDown, padUp, allOff, loopStart, loopStop };
        struct Event { EventType type; int pad; };
        void push(EventType, int pad) noexcept;

        /** Any pad's notes, ready to play: built-in pads voiced with smoothing
            (updating `previous`), Library pads exactly as imported. False if
            there's nothing to play (empty library pad, or library busy). */
        bool chordForPad(int pad, int rootNote, const Settings&, ChordNotes& previous, bool& hasPrevious,
                         ChordNotes& out) const noexcept;

        // Trigger ids: 0..127 = one-finger key, 128 + pad = UI pad, loopTrigger = the loop.
        static constexpr int padTriggerBase = 128;
        static constexpr int loopTrigger = padTriggerBase + numPads;
        static constexpr int numTriggers = loopTrigger + 1;
        static constexpr int maxSlots = 16;

        struct Active { ChordNotes notes; int slot = -1; int pad = -1; bool on = false; };

        void trigger(int id, int pad, int rootNote, int velocity, int slot, int offset,
                     const Settings&, juce::MidiBuffer* perSlot, int numSlots) noexcept;
        void release(int id, int offset, juce::MidiBuffer* perSlot, int numSlots) noexcept;
        void releaseAll(int offset, juce::MidiBuffer* perSlot, int numSlots) noexcept;

        std::atomic<int> sRoot { 0 }, sScale { 0 }, sChordType { 0 }, sVoicing { 0 }, sOctave { 3 }, sVelocity { 96 };
        std::atomic<bool> sSmooth { true };
        std::atomic<int> targetSlot { -1 };
        std::atomic<bool> oneFinger { false };
        std::atomic<double> hostBpm { 120.0 };

        std::array<std::atomic<int>, maxProgressionLength> progression {};
        std::atomic<int> progressionLength { 0 };
        std::atomic<int> barsPerChord { 1 };

        static constexpr int fifoCapacity = 128;
        juce::AbstractFifo fifo { fifoCapacity };
        std::array<Event, fifoCapacity> fifoBuf {};

        // Library: written on the message thread, read on the audio thread
        // with a try-lock (a press that lands mid-import just doesn't sound).
        mutable juce::SpinLock libraryLock;
        std::array<ChordNotes, maxLibraryPads> library {};
        int libraryCount = 0;
        juce::StringArray libraryNames; // message thread only

        // Audio-thread state.
        double sampleRate = 48000.0;
        std::array<Active, numTriggers> active {};
        std::array<std::array<juce::uint8, 128>, maxSlots> refCount {};
        ChordNotes lastUpper;
        bool hasLastUpper = false;
        int lastTarget = -1;
        bool lastOneFinger = false;
        bool loopPlaying = false;
        int loopStep = 0;
        double samplesUntilNextStep = 0.0;

        // Audio thread -> UI.
        std::atomic<int> livePadMask { 0 };
        std::atomic<int> liveLoopStep { -1 };
        std::array<std::atomic<int>, maxChordNotes> liveNotes {};
        std::atomic<int> liveNoteCount { 0 };

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Engine)
    };
}
