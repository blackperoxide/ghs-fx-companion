#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_dsp/juce_dsp.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include <mutex>
#include "GuideGuitar.h"

/**
 * Riff House: the play-along / practice side of GHS FX Companion.
 *
 * Everything that needs real audio lives here, in C++, so the game works
 * with whatever is plugged into the track (Tone cable, interface, mic, a DAW
 * bus) and with any MIDI routed to the plugin. The webview only draws the
 * note highway and runs scoring; it reads the live state this engine emits.
 *
 *  - Live input analysis on a background thread (never the audio thread):
 *      YIN monophonic pitch (guitar/bass/voice) + 12-bin chroma (strummed
 *      chords) + held MIDI notes (keys).
 *  - Always-on 60 s retro capture ("Save that") -> WAV + MIDI in the Inbox.
 *  - Loop / slice export of the last capture for samplers and DAWs.
 *  - Song import: audio file or stem (in-plugin monophonic transcription),
 *    MIDI file (e.g. from Basic Pitch), or a song folder made by
 *    tools/riffhouse_import.py (Demucs stems + Basic Pitch MIDI).
 *  - Backing playback (minus-one stems) with pitch-preserving slow-down.
 */
namespace RiffHouse
{
    juce::File rootFolder();   // ~/Music/GHS/RiffHouse
    juce::File chartsFolder(); // ~/Music/GHS/RiffHouse/Charts
    juce::File lessonsFolder(); // ~/Music/GHS/RiffHouse/Lessons (your fixes to a chart, and which video goes with it)
    juce::File inboxFolder();  // ~/Music/GHS/Inbox
    juce::File journalFolder(); // ~/Music/GHS/RiffHouse/Journal (practice log + program journal)

    // Your changes to a chart (JSON written by the Play tab) and the video that goes with it.
    juce::String loadLesson(const juce::String& id);
    bool saveLesson(const juce::String& id, const juce::String& json);
    juce::File videoFor(const juce::String& id);
    bool setVideoFor(const juce::String& id, const juce::File& video); // an empty File takes it away
    bool isVideo(const juce::File& f);

    /** YIN pitch estimate in Hz (0 if unvoiced). clarity is 1 - aperiodicity (0..1). */
    float detectPitchYin(const float* x, int n, double sampleRate, float& clarity, float minHz = 38.0f, float maxHz = 1400.0f);

    /** Box-filter decimation to ~12 kHz - shared with Voice::Engine's live pitch path. */
    std::vector<float> decimate(const float* x, int n, double sampleRate, double& outSampleRate);
    float rmsOf(const float* x, int n);

    /** WSOLA time-stretch. rate < 1 = slower, pitch unchanged. */
    juce::AudioBuffer<float> timeStretch(const juce::AudioBuffer<float>& in, double rate);

    class Engine : private juce::Thread
    {
    public:
        Engine();
        ~Engine() override;

        void prepare(double sampleRate, int maxBlockSize);

        /** Audio thread, called with the raw input before the rack processes it. Lock-free. */
        void processInput(const juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi) noexcept;

        /** Audio thread, after the rack: mixes the backing track in. Never blocks. */
        void renderBacking(juce::AudioBuffer<float>& buffer) noexcept;

        // ---- message thread API (all return JSON-friendly vars) ----
        juce::var getLiveState();

        juce::var saveThat(double seconds, double bpm);
        juce::var getCaptureWave(int numPoints);
        juce::var exportLoop(double startSec, double endSec, double bpm);
        juce::var exportSlices(double startSec, double endSec, double sensitivity, double bpm);

        /** Background. Transcribes a (mostly monophonic) audio file into a chart. */
        void importAudioAsync(const juce::File& file, const juce::String& instrument, std::function<void(juce::var)> onDone);
        juce::var importMidi(const juce::File& file, const juce::String& instrument);
        /** Background. Song folder from tools/riffhouse_import.py (song.json + stems + midi). */
        void importSongFolderAsync(const juce::File& folder, std::function<void(juce::var)> onDone);
        /** Background. Rocksmith-style arrangement XML (one file, or a folder of them) - charts with
            real string/fret/technique data (see ArrangementImport.h). Result: { charts, titles, skipped, audio }. */
        void importArrangementAsync(const juce::File& fileOrFolder, std::function<void(juce::var)> onDone);

        juce::var listCharts();
        /** Returns the chart JSON and loads its audio: the backing, and (if hearPart) the recorded part as its
            own track so its level can change while playing. Adds backingLoaded, partLoaded, length and wave (0-1 peaks). */
        void loadChartAsync(const juce::String& id, bool hearPart, double rate, std::function<void(juce::var)> onDone);

        /** The gain argument is unused; levels come from setMix. */
        void setTransport(bool playing, double positionSec, float gain);

        /** Levels for the song without the part, the recorded part, and the guide guitar. */
        void setMix(float song, float part, float guide) noexcept;
        void setGuideTone(float drive, float tone, float space) noexcept;
        /** Rows of [time, length, midi, string, flags, slideTo], in chart seconds. */
        void setGuideNotes(const juce::var& rows);
        /** Sounds one string now, whatever the guide's level is (tapping the neck, stepping through notes). */
        void pluck(int string, float midi, int flags) noexcept;
        void setRateAsync(double rate, std::function<void()> onDone);

        /** Apollo/Console-style zero-latency monitoring: plugin outputs only the backing, never your dry/wet input. */
        void setMonitorExternally(bool b) { monitorExternally = b; }
        bool isMonitoringExternally() const noexcept { return monitorExternally.load(); }

    private:
        void run() override; // analysis thread

        static juce::var makeChartVar(const juce::String& title, const juce::String& instrument, double bpm,
                                      const std::vector<std::array<double, 3>>& notes,
                                      const juce::StringArray& backing, const juce::String& part,
                                      const juce::String& source);
        static juce::String saveChart(const juce::var& chart);
        static juce::var transcribeBuffer(const juce::AudioBuffer<float>& mono, double sr,
                                          const juce::String& title, const juce::String& instrument,
                                          const juce::StringArray& backing, const juce::String& part,
                                          const juce::String& source);
        juce::var midiFileToChart(const juce::File& f, const juce::String& title, const juce::String& instrument,
                                  const juce::StringArray& backing, const juce::String& part);
        bool readMono(const juce::File& f, juce::AudioBuffer<float>& out, double& sr);
        bool writeWav(const juce::File& f, const float* data, int n, double sr);
        void resampleToHost(juce::AudioBuffer<float>& raw, double sr) const;
        bool mixFiles(const juce::StringArray& paths, int channels, juce::AudioBuffer<float>& out, double& sr);
        void renderGuide(juce::AudioBuffer<float>& buffer, double chartPos, bool running) noexcept;

        juce::AudioFormatManager formats;

        double sampleRate = 48000.0;

        // retro capture ring (mono) - written by the audio thread only
        juce::HeapBlock<float> ring;
        int ringSize = 0;
        std::atomic<juce::int64> totalWritten { 0 };

        // MIDI
        struct MidiEv { juce::int64 pos; juce::uint8 status, note, vel; };
        juce::AbstractFifo midiFifo { 4096 };
        std::array<MidiEv, 4096> midiEvBuf {};
        std::atomic<juce::uint64> held[2] {};
        std::mutex midiLogLock;
        std::vector<MidiEv> midiLog; // analysis thread fills, trimmed to 60 s

        // live analysis results
        std::atomic<float> liveHz { 0 }, liveClarity { 0 }, liveRms { 0 };
        std::mutex chromaLock;
        std::array<float, 12> chroma {};

        // last saved capture (for loop/slice)
        juce::AudioBuffer<float> lastCapture;
        juce::String lastCaptureName;

        // backing
        juce::SpinLock backingLock;
        juce::AudioBuffer<float> backingRaw, backingPlay; // raw at file rate (resampled to host rate), play = stretched
        juce::AudioBuffer<float> partRaw, partPlay;       // the recorded part, mono, same treatment
        std::atomic<double> backingRate { 1.0 };
        std::atomic<double> silentSeconds { 0.0 }; // how long a chart without audio runs for (chart time)
        std::atomic<bool> playing { false };
        std::atomic<juce::int64> playPos { 0 };
        std::atomic<float> backingGain { 1.0f }, partGain { 1.0f }, guideGain { 0.0f };
        float backingNow = 1.0f, partNow = 1.0f, guideNow = 0.0f, tapLevel = 0.0f; // audio thread: levels glide, so switching never clicks

        // guide guitar - notes swap under backingLock; the synth itself belongs to the audio thread
        GuideGuitar guide;
        std::vector<GuideNote> guideNotes;
        std::atomic<float> guideDrive { 0.35f }, guideTone { 0.5f }, guideSpace { 0.2f };
        std::atomic<bool> guideStop { false };
        juce::AudioBuffer<float> guideBuf;
        struct Pluck { int string, flags; float midi; };
        juce::AbstractFifo pluckFifo { 32 };
        std::array<Pluck, 32> plucks {};
        std::atomic<bool> busy { false };
        std::mutex audioJob;
        std::atomic<int> audioAsk { 0 };
        std::atomic<bool> monitorExternally { false };

        // MIDI CC from any controller (pedal, knobs, pads) - the UI does "MIDI learn" for game actions & rack control
        std::atomic<int> ccValue[128];
        std::atomic<juce::uint32> ccSerial[128];

        juce::ThreadPool pool { juce::jmax(2, juce::SystemStats::getNumCpus() - 2) }; // M1 Pro/Max: 8-8 worker threads

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Engine)
    };
}
