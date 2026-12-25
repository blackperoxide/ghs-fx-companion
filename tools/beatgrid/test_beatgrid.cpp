// Tests for Flip's beat lock: BeatGrid on synthetic loops, then the real
// Flip::Engine end to end. Pass an audio file to also flip that (all four
// profiles are written next to argv[2]). Build: see CMakeLists.txt here.
#include "BeatGrid.h"
#include "FlipEngine.h"
#include <cmath>
#include <iostream>

static int fails = 0, checks = 0;
static void check(bool ok, const juce::String& what)
{
    ++checks; if (! ok) ++fails;
    std::cout << (ok ? "ok    " : "FAIL  ") << what << "\n";
}

// Kick on beats, snare on 2 and 4, hats on 8ths, with each bar at its own pitch.
static juce::AudioBuffer<float> loop(double bpm, int bars, double sr, double lateMs = 0.0, double lead = 0.0, double tail = 0.0, float bed = 0.0f)
{
    const double beat = 60.0 / bpm * sr;
    juce::AudioBuffer<float> b(2, (int) (beat * 4 * bars + (lead + tail) * sr));
    b.clear();
    juce::Random r(3);
    const auto hit = [&](double at, double hz, double decay, float amp, bool noise)
    {
        const int s = (int) (at + lead * sr + lateMs * 0.001 * sr);
        for (int i = 0; i < (int) (decay * 6 * sr) && s + i < b.getNumSamples(); ++i)
        {
            const double t = i / sr;
            const float v = amp * (float) (std::exp(-t / decay) * (noise ? r.nextFloat() * 2 - 1 : std::sin(juce::MathConstants<double>::twoPi * hz * t)));
            b.addSample(0, s + i, v); b.addSample(1, s + i, v);
        }
    };
    for (int k = 0; k < bars * 4; ++k)
    {
        hit(k * beat, 55, 0.08, 0.7f, false);
        if (k % 2) hit(k * beat, 0, 0.05, 0.4f, true);
        hit(k * beat, 0, 0.01, 0.15f, true);
        hit((k + 0.5) * beat, 0, 0.01, 0.15f, true);
    }
    if (bed > 0) for (int i = 0; i < b.getNumSamples(); ++i)
        for (int c = 0; c < 2; ++c) b.addSample(c, i, bed * (float) std::sin(juce::MathConstants<double>::twoPi * 110 * i / sr));
    return b;
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    constexpr double sr = 48000.0;

    check(BeatGrid::tempoFromName("Break_92bpm") == 92.0, "tempo from name: 92bpm");
    check(BeatGrid::tempoFromName("Break 92.5 BPM funk") == 92.5, "tempo from name: 92.5 BPM");
    check(BeatGrid::tempoFromName("BPM 140 keys") == 140.0, "tempo from name: BPM 140");
    check(BeatGrid::tempoFromName("808 kick take 3") == 0.0 && BeatGrid::tempoFromName("999bpm") == 0.0, "tempo from name: nothing invented");

    for (double bpm : { 70.0, 75.0, 88.0, 92.5, 100.0, 120.0, 140.0 })
    {
        const auto t = BeatGrid::detect(loop(bpm, 8, sr, 0, 0, 1.5, 0.05f), sr);
        const double ratio = t.bpm / bpm, oct = std::pow(2.0, std::round(std::log2(ratio)));
        check(std::abs(ratio / oct - 1) < 0.002 && t.firstBeatSeconds == 0.0,
              "detects " + juce::String(bpm) + " -> " + juce::String(t.bpm, 2) + (oct != 1 ? " (half/double)" : ""));
    }
    {
        const auto t = BeatGrid::detect(loop(75, 8, sr, 20), sr);
        check(std::abs(t.bpm - 75) < 0.01 && t.firstBeatSeconds == 0.0, "20 ms late playing keeps the grid at bar 1");
        const auto l = BeatGrid::detect(loop(100, 8, sr, 0, 0.25), sr);
        check(std::abs(l.bpm - 100) < 0.1 && std::abs(l.firstBeatSeconds - 0.25) < 0.012, "finds a first beat 250 ms in: " + juce::String(l.firstBeatSeconds, 3));
        juce::AudioBuffer<float> silent(2, 48000 * 4); silent.clear();
        check(BeatGrid::detect(silent, sr).bpm == 0.0, "silence has no tempo");
    }

    // Every cut on the grid: with a click only at the start of each step, a
    // click may appear in the flip only at step starts (or a stutter's middle).
    for (double bpm : { 75.0, 92.5, 133.3 })
        for (int spb : { 1, 2, 4 })
        {
            const auto g0 = BeatGrid::makeGrid((int) (60.0 / bpm * 16 * sr) + 9000, sr, bpm, 0.0, spb);
            check(g0.numBars() == 4 && g0.numSteps == 16 * spb, "grid " + juce::String(bpm) + "/" + juce::String(spb) + ": 4 whole bars, tail ignored");
            juce::AudioBuffer<float> src(1, (int) (60.0 / bpm * 16 * sr) + 9000); src.clear();
            for (int s = 0; s < g0.numSteps; ++s) for (int i = 60; i < 110; ++i) src.setSample(0, g0.outPos(s) + i, 1.0f);
            bool onGrid = true, exact = true, downbeats = true; double worst = 0;
            for (auto id : { "bounce", "roll", "drift", "space" })
                for (int seed = 1; seed <= 12; ++seed)
                {
                    auto st = BeatGrid::styleFor(id); st.reverseProb = 0; st.pitchProb = 0; // a reversed click is meant to land elsewhere
                    const auto out = BeatGrid::build(src, g0, st, sr, seed);
                    exact = exact && out.getNumSamples() == g0.length();
                    const auto* d = out.getReadPointer(0);
                    for (int i = 1; i < out.getNumSamples(); ++i)
                        if (d[i] > 0.5f && d[i - 1] <= 0.5f)
                        {
                            const double pos = (i - 60) / (g0.samplesPerStep / 2.0), off = std::abs(pos - std::round(pos)) * g0.samplesPerStep / 2.0;
                            worst = juce::jmax(worst, off); onGrid = onGrid && off <= 3.0;
                        }
                    for (int b = 0; b < 4; ++b) downbeats = downbeats && out.getMagnitude(0, g0.outPos(b * g0.stepsPerBar()), 200) > 0.5f;
                }
            check(onGrid && exact && downbeats, "  48 flips: hits on the grid (worst " + juce::String(worst, 1) + " samples), exact length, a hit on every 1");
        }

    {
        const auto src = loop(92.5, 8, sr, 0, 0, 0.5, 0.1f);
        const auto g = BeatGrid::makeGrid(src.getNumSamples(), sr, 92.5, 0, 4);
        const auto st = BeatGrid::styleFor("drift");
        const auto a = BeatGrid::build(src, g, st, sr, 1), again = BeatGrid::build(src, g, st, sr, 1);
        const auto b = BeatGrid::build(src, g, st, sr, 2, &a, { 0, 5 });
        const auto same = [&](const juce::AudioBuffer<float>& x, const juce::AudioBuffer<float>& y, int bar)
        {
            for (int i = g.outPos(bar * 16); i < g.outPos((bar + 1) * 16); ++i) if (x.getSample(0, i) != y.getSample(0, i)) return false;
            return true;
        };
        bool repeat = true; for (int i = 0; i < 8; ++i) repeat = repeat && same(a, again, i);
        check(repeat, "same seed, same flip");
        check(same(a, b, 0) && same(a, b, 5) && ! same(a, b, 1) && ! same(a, b, 6), "locked bars stay sample-exact, the rest change");
        bool finite = true; for (int i = 0; i < b.getNumSamples(); ++i) finite = finite && std::isfinite(b.getSample(0, i));
        check(finite && b.getMagnitude(0, b.getNumSamples()) <= src.getMagnitude(0, src.getNumSamples()) * 1.15f, "no NaNs, no level jump");
    }

    // ---- the engine ----
    auto* mm = juce::MessageManager::getInstance();
    const auto wait = [&](bool& d) { for (int i = 0; i < 3000 && ! d; ++i) mm->runDispatchLoopUntil(10); if (! d) { std::cout << "TIMEOUT\n"; std::exit(2); } d = false; };
    bool d = false;
    const auto done = [&] { d = true; };
    const auto tmp = juce::File::createTempFile("");
    tmp.createDirectory();
    const auto write = [&](const juce::String& name, const juce::AudioBuffer<float>& b)
    {
        auto f = tmp.getChildFile(name);
        juce::WavAudioFormat wav;
        std::unique_ptr<juce::AudioFormatWriter> w(wav.createWriterFor(new juce::FileOutputStream(f), sr, 2, 24, {}, 0));
        w->writeFromAudioSampleBuffer(b, 0, b.getNumSamples());
        return f;
    };
    {
        Flip::Engine e; e.prepare(sr);
        const auto get = [&](const char* k) { return e.getLiveState().getProperty(k, {}); };
        e.loadFile(write("drums.wav", loop(75, 8, sr, 20, 0, 1.5)), [&](bool, double) { d = true; }); wait(d);
        check((double) get("bpm") == 75.0 && (int) get("bars") == 8 && (bool) get("beatLock"), "engine: loads, finds 75 BPM and 8 bars, beat lock on");
        e.flip("bounce", done); wait(d);
        check(std::abs((double) get("lengthSeconds") - 25.6) < 1.0e-4, "engine: flip is exactly 8 bars (25.6 s)");
        for (auto p : { "half", "end", "lastBar" }) { e.turn(p, done); wait(d); }
        check(std::abs((double) get("lengthSeconds") - 25.6) < 1.0e-4, "engine: Turn keeps it exactly 8 bars");
        e.setBarLocked(2, true, done); wait(d); e.setBarLocked(99, true, done); wait(d);
        check(get("lockedBars").size() == 1, "engine: locks a real bar, ignores one that isn't there");
        e.setStepsPerBeat(4, done); wait(d);
        check(get("lockedBars").size() == 1 && (int) get("stepsPerBeat") == 4, "engine: changing cut size keeps the locks");
        e.setTempo(150, done); wait(d);
        check((int) get("bars") == 16 && get("lockedBars").size() == 0, "engine: typed tempo is used, locks cleared");
        e.setTempo(0, done); wait(d);
        check((double) get("bpm") == 75.0, "engine: 0 goes back to the detected tempo");
        e.setBeatLock(false, done); wait(d); e.flip("drift", done); wait(d);
        check(std::abs((double) get("lengthSeconds") - 25.6) > 0.01, "engine: beat lock off is the old free-time flip");
        e.loadFile(write("loop 100bpm.wav", loop(100, 4, sr)), [&](bool, double) { d = true; }); wait(d);
        check((double) get("bpm") == 100.0 && (bool) get("tempoFromName"), "engine: file-name tempo wins");
        Flip::Engine first; first.prepare(sr);
        first.flip("roll", done); wait(d);
        check(first.getLiveState().getProperty("loadedFileName", "x").toString().isEmpty(), "engine: flipping with nothing loaded is harmless");
    }
    tmp.deleteRecursively();

    if (argc > 2)
    {
        Flip::Engine e; e.prepare(sr);
        e.loadFile(juce::File(argv[1]), [&](bool, double) { d = true; }); wait(d);
        const auto st = e.getLiveState();
        std::cout << "FILE bpm " << (double) st["bpm"] << " bars " << (int) st["bars"] << " confidence " << (float) st["tempoConfidence"] << "\n";
        for (auto& p : Flip::profiles())
        {
            e.setStepsPerBeat(p.id == "roll" ? 4 : 2, done); wait(d);
            e.flip(p.id, done); wait(d);
            juce::File f; e.exportCurrent([&](juce::File x) { f = x; d = true; }); wait(d);
            f.moveFileTo(juce::File(argv[2]).getChildFile("Beat " + p.name + ".wav"));
        }
    }
    std::cout << checks - fails << "/" << checks << " passed\n";
    return fails ? 1 : 0;
}
