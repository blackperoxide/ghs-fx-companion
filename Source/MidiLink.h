#pragma once

#include <juce_audio_devices/juce_audio_devices.h>
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <vector>

/**
 * MIDI Link: GHS talking to the rest of the rig over ordinary MIDI ports -
 * which includes Bluetooth MIDI (a CME WIDI Jack / WIDI Uhost paired in
 * Audio MIDI Setup shows up as a normal port) and a Katana's own USB MIDI.
 *
 *  - In: learned pedal/controller messages trigger GHS actions (chord pads,
 *    the chord loop, Flip, Rack bypass, preset changes, Katana channels).
 *  - Instrument in: a MIDI guitar/keyboard opened directly, its notes fed
 *    straight into GHS's own MIDI (Riff House, one-finger chords, Rack
 *    instruments) - so it works even when the host doesn't route MIDI to
 *    an effect plugin (Logic doesn't, by default).
 *  - Out: Program Changes to an amp - built around the BOSS Katana's
 *    channels (Panel, A1-A4, B1-B4), sent from buttons or when a linked
 *    Rack chain preset loads. Tone editing stays in the amp's own editor
 *    (e.g. Tone Ninja / BOSS Tone Studio); this only switches channels.
 *
 * One Hub per process (juce::SharedResourcePointer), like Console 1's
 * DeviceHub: it owns the ports, so several GHS instances in a session never
 * fight over them, and incoming actions go only to the instance whose window
 * was opened most recently. Settings live in a user-level JSON file - they
 * describe the rig, not one song.
 */
namespace MidiLink
{
    enum class Action
    {
        chordPad,       // arg = pad index; held while the pedal is held
        chordLoop,      // toggle the chord progression loop
        chordAllOff,
        flip,           // re-flip with the current Flip profile
        flipReverse,
        flipBack,
        flipHeart,
        flipPlay,       // toggle preview playback
        rackBypass,     // arg = slot index; toggles
        presetNext,
        presetPrev,
        katanaChannel,  // arg = 0 Panel, 1-4 A1-A4, 5-8 B1-B4
        numActions
    };

    juce::String actionId(Action);
    Action actionFromId(const juce::String&);
    /** True for actions that care about release (a pad sounds while held). */
    bool isMomentary(Action);

    /** What a pedal/controller sends, reduced to something learnable. */
    struct Trigger
    {
        enum Kind { none, note, cc, program } kind = none;
        int channel = 1;   // 1-16
        int number = 0;    // note / CC / program number
        bool pressed = false;

        static Trigger fromMessage(const juce::MidiMessage&);
        bool sameSource(const Trigger& o) const { return kind == o.kind && channel == o.channel && number == o.number; }
        juce::String describe() const; // "CC 20 ch 1"
    };

    struct Mapping
    {
        Trigger trigger;
        Action action = Action::chordPad;
        int arg = 0;
    };

    constexpr int numKatanaChannels = 9;
    juce::String katanaChannelName(int index); // "Panel", "A1".."B4"

    class Hub : private juce::MidiInputCallback, private juce::Timer
    {
    public:
        Hub();
        ~Hub() override;

        using Perform = std::function<void(Action, int arg, bool pressed)>;

        // --- message thread ---
        void registerOwner(void* key, Perform perform);
        void unregisterOwner(void* key);
        void claim(void* key); // this instance's window was opened: it gets the actions

        /** Empty name = not used. Saved. */
        void setDevices(const juce::String& inputName, const juce::String& outputName);
        /** Instrument MIDI opened directly by GHS. Empty = off. Saved. */
        void setPlayInput(const juce::String& name);

        /** Audio thread: if `key` is the active instance, appends instrument MIDI
            received since the last call (at sample 0; anything older than 300 ms
            is dropped rather than played late). Never blocks or allocates past
            the buffer's reserved size. */
        void drainPlayMidi(void* key, juce::MidiBuffer& into) noexcept;

        void startLearn(Action, int arg); // the next message heard gets mapped to this
        void cancelLearn();
        void removeMapping(int index);

        void setKatanaConfig(int midiChannel, const std::array<int, numKatanaChannels>& programs);
        bool sendKatanaChannel(int index); // false if no output open
        void linkPreset(const juce::String& presetName, int katanaIndex); // -1 = unlink
        /** Call when a Rack chain preset loads: sends its linked Katana channel, if any. */
        void presetLoaded(const juce::String& presetName);

        juce::var getState() const;     // full: device lists, mappings, Katana setup
        juce::var getLiveState() const; // cheap, for polling: learning, last message heard, ports open

        /** Pure matching (also used by tests): every mapping this trigger fires. */
        static std::vector<Mapping> match(const std::vector<Mapping>&, const Trigger&);

        /** Testing hooks: handle a message as if it came from the pedal / instrument port. */
        void injectForTest(const juce::MidiMessage& m) { handleIncomingMidiMessage(nullptr, m); }
        void injectPlayForTest(const juce::MidiMessage& m) { playReceiver.handleIncomingMidiMessage(nullptr, m); }
        /** Testing hook: use this folder instead of the user settings folder. */
        explicit Hub(const juce::File& settingsFolderOverride);

    private:
        void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage&) override; // MIDI thread
        void timerCallback() override; // hot-plug: Bluetooth MIDI ports come and go
        void handleOnMessageThread(const Trigger&);
        void setOwner(void* key);
        void refreshMappedSnapshot();

        struct PlayReceiver : juce::MidiInputCallback
        {
            explicit PlayReceiver(Hub& h) : hub(h) {}
            void handleIncomingMidiMessage(juce::MidiInput*, const juce::MidiMessage&) override; // MIDI thread
            Hub& hub;
        };
        PlayReceiver playReceiver { *this };

        struct PlayEvent { juce::uint8 bytes[3]; int size; juce::uint32 ms; };
        static constexpr int playFifoSize = 512;
        juce::AbstractFifo playFifo { playFifoSize };
        std::array<PlayEvent, playFifoSize> playBuf {};
        juce::SpinLock drainLock; // two instances' audio threads can overlap for a block when ownership moves
        std::atomic<void*> audioOwner { nullptr };

        mutable std::mutex mapLock; // guards mappedTriggers (read on the MIDI thread)
        std::vector<Trigger> mappedTriggers; // pedal messages, kept out of the instrument feed
        void tryOpen();
        void closePorts();
        void load();
        void save() const;
        juce::File settingsFile() const;

        juce::File folder;

        mutable std::mutex portLock; // guards the three ports only
        std::unique_ptr<juce::MidiInput> input;
        std::unique_ptr<juce::MidiInput> playInput;
        std::unique_ptr<juce::MidiOutput> output;

        // Message thread only from here down.
        juce::String inputName, outputName, playInputName;
        std::vector<Mapping> mappings;
        int katanaMidiChannel = 1;
        std::array<int, numKatanaChannels> katanaPrograms { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
        std::map<juce::String, int> presetLinks;
        int currentKatanaChannel = -1;

        bool learning = false;
        Action learnAction = Action::chordPad;
        int learnArg = 0;
        Trigger lastHeard;

        std::vector<std::pair<void*, Perform>> owners;
        void* owner = nullptr;

        JUCE_DECLARE_WEAK_REFERENCEABLE(Hub)
        JUCE_DECLARE_NON_COPYABLE(Hub)
    };
}
