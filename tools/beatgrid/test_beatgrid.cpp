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

    // ---- another tempo: exact length, every beat where it belongs, same pitch, no gap at the loop point
    for (double to : { 60.0, 82.0, 90.0, 105.0 })
    {
        const int beats = 32; const double from = 75.0;
        juce::AudioBuffer<float> src(1, (int) (beats * 60.0 / from * sr)); src.clear();
        for (int i = 0; i < src.getNumSamples(); ++i) src.setSample(0, i, 0.05f * (float) std::sin(juce::MathConstants<double>::twoPi * 220.0 * i / sr));
        for (int b = 0; b < beats; ++b) for (int i = 40; i < 90; ++i) src.setSample(0, (int) (b * 60.0 / from * sr) + i, 0.9f);
        const auto out = BeatGrid::retime(src, beats, to / from);
        const double beatLen = 60.0 / to * sr; double worst = 0; int found = 0;
        for (int b = 0; b < beats; ++b)
        {
            const int lo = juce::jmax(0, (int) (b * beatLen) - 400); int first = -1;
            for (int i = lo; i < lo + 1400 && i < out.getNumSamples() && first < 0; ++i) if (out.getSample(0, i) > 0.4f) first = i;
            if (first >= 0) { ++found; worst = juce::jmax(worst, std::abs(first - (b * beatLen + 40))); }
        }
        int cross = 0; const int a0 = (int) (beatLen * 0.3), a1 = (int) (beatLen * 0.9);
        for (int i = a0 + 1; i < a1; ++i) if (out.getSample(0, i - 1) <= 0 && out.getSample(0, i) > 0) ++cross;
        const double hz = cross / ((a1 - a0) / sr);
        check(std::abs(out.getNumSamples() - beats * beatLen) <= 1.0 && found == beats && worst < 0.003 * sr && std::abs(hz - 220) < 6
                  && out.getRMSLevel(0, out.getNumSamples() - 2000, 2000) > 0.015f,
              "75 -> " + juce::String(to) + ": beats within " + juce::String(worst / sr * 1000, 2) + " ms, pitch " + juce::String(hz, 0) + " Hz, no gap at the end");
    }
    { int d2 = 0; const double r1 = BeatGrid::foldedRate(70, 140, d2); check(r1 == 1.0 && d2 == 1, "a 70 loop in a 140 song plays at its own speed"); }

    // ---- running with the song
    {
        Flip::Engine e; e.prepare(sr);
        juce::AudioBuffer<float> clicks(2, (int) (32 * 0.8 * sr) + 20000); clicks.clear(); // 8 bars at 75, plus a tail
        for (int b = 0; b < 32; ++b) for (int c = 0; c < 2; ++c) for (int i = 40; i < 90; ++i) clicks.setSample(c, (int) (b * 0.8 * sr) + i, b % 4 ? 0.5f : 0.9f);
        e.setTransport(false, 90.0, 0.0);
        e.loadFile(write("clicks 75bpm.wav", clicks), [&](bool, double) { d = true; }); wait(d);
        check(std::abs((double) e.getLiveState()["lengthSeconds"] - 32 * 60.0 / 90.0) < 0.001, "loads at the song's 90 BPM, whole bars only");
        e.setPlaying(true);
        const auto run = [&](double startPpq, double seconds, bool playing, double bpm)
        {
            juce::AudioBuffer<float> all(2, (int) (seconds * sr)); all.clear();
            for (int pos = 0; pos < all.getNumSamples(); pos += 256)
            {
                juce::AudioBuffer<float> blk(2, juce::jmin(256, all.getNumSamples() - pos)); blk.clear();
                e.setTransport(playing, bpm, startPpq + pos / sr * bpm / 60.0);
                e.renderPreview(blk);
                for (int c = 0; c < 2; ++c) all.copyFrom(c, pos, blk, c, 0, blk.getNumSamples());
            }
            return all;
        };
        const auto worstBeat = [&](const juce::AudioBuffer<float>& a, double startPpq, double bpm)
        {
            const double len = 60.0 / bpm * sr; double w = 0;
            for (double b = std::ceil(startPpq + 0.01); (b - startPpq) * len < a.getNumSamples() - 2000; b += 1.0)
            {
                const double want = (b - startPpq) * len + 40; int first = -1;
                for (int i = juce::jmax(0, (int) want - 1500); i < want + 1500 && first < 0; ++i) if (a.getSample(0, i) > 0.2f) first = i;
                w = juce::jmax(w, first < 0 ? 1.0e6 : std::abs(first - want));
            }
            return w / sr * 1000.0;
        };
        double w = worstBeat(run(29.5, 8.0, true, 90.0), 29.5, 90.0);
        check(w < 3.0, "plays in time with the song, across the loop point: worst " + juce::String(w, 2) + " ms");
        w = worstBeat(run(101.25, 3.0, true, 90.0), 101.25, 90.0);
        check(w < 3.0, "jumping around the song stays in time");
        check(run(0, 0.5, false, 90.0).getMagnitude(0, 24000) == 0.0f, "song stops: quiet");
        check(worstBeat(run(8.0, 3.0, true, 90.0), 8.0, 90.0) < 3.0, "song starts again: back in time without pressing Play");
        run(0, 0.01, true, 100.0);
        for (int i = 0; i < 150; ++i) mm->runDispatchLoopUntil(10);
        check(std::abs((double) e.getLiveState()["lengthSeconds"] - 32 * 60.0 / 100.0) < 0.001, "tempo change in the song is picked up by itself");
        run(0, 0.01, true, 110.0);
        for (int i = 0; i < 150; ++i) mm->runDispatchLoopUntil(10);
        check(std::abs((double) e.getLiveState()["lengthSeconds"] - 32 * 60.0 / 55.0) < 0.001, "75 in a 110 song: half time is the smaller stretch");
        w = worstBeat(run(4.0, 5.0, true, 110.0), 4.0, 55.0);
        check(worstBeat(run(4.0, 5.0, true, 110.0), 4.0, 55.0) < 3.0, "half time still lands on the song's beats: worst " + juce::String(w, 2) + " ms");
        e.setFollowSong(false, done); wait(d);
        check(std::abs((double) e.getLiveState()["lengthSeconds"] - 25.6) < 0.001, "follow off: back to its own tempo");
        e.setPlaying(true);
        { juce::AudioBuffer<float> none(2, 0); e.renderPreview(none); }
        check((bool) e.getLiveState()["playing"], "an empty block from the host doesn't stop playback");
        check(run(0, 1.0, true, 110.0).getMagnitude(0, 48000) > 0.3f, "follow off: Play just plays");
        e.setPlaying(false);
    }

    // ---- slices: slice k is a constant (k + 1) / 100
    {
        SlicePlayer p; p.prepare(sr);
        const int N = 16, L = 4800; juce::AudioBuffer<float> src(2, N * L);
        for (int i = 0; i < N * L; ++i) for (int c = 0; c < 2; ++c) src.setSample(c, i, (float) (i / L + 1) / 100.0f);
        juce::uint32 gen = 1;
        const auto go = [&](std::vector<std::pair<int, juce::MidiMessage>> ev, int len = 2400)
        {
            juce::MidiBuffer m; for (auto& x : ev) m.addEvent(x.second, x.first);
            juce::AudioBuffer<float> o(2, len); o.clear(); p.process(m, o, src, N, gen, 1.0f); return o;
        };
        const auto on = [](int n, int v = 127) { return juce::MidiMessage::noteOn(1, n, (juce::uint8) v); };
        const auto is = [](float a, float b) { return std::abs(a - b) < 0.0006f; };
        check(go({ { 0, on(36) } }).getMagnitude(0, 2400) == 0.0f, "slices: off until switched on");
        p.trigger(4); check(is(go({}).getSample(0, 1500), 0.05f * (0.15f + 0.85f * 0.85f)), "slices: a click plays even when MIDI is off");
        p.setEnabled(true); ++gen;
        auto o = go({ { 700, on(38) } });
        check(o.getMagnitude(0, 700) == 0.0f && is(o.getSample(1, 900), 0.03f), "slices: D1 is slice 3, on the exact sample");
        o = go({ { 100, on(45) } });
        check(is(o.getSample(0, 1000), 0.10f), "slices: a new hit cuts off the last one");
        o = go({ { 0, juce::MidiMessage::noteOff(1, 45) } });
        check(is(o.getSample(0, 1000), 0.10f), "slices: plays on after a quick pad hit");
        p.setHoldToPlay(true); go({ { 0, on(40) } }); o = go({ { 0, juce::MidiMessage::noteOff(1, 40) } });
        check(o.getSample(0, 600) == 0.0f, "slices: 'stop when I let go' stops"); p.setHoldToPlay(false);
        o = go({ { 0, on(37) } }, 9600);
        check(is(o.getSample(0, 4000), 0.02f) && o.getMagnitude(4810, 4000) == 0.0f, "slices: ends where the slice ends");
        const float soft = go({ { 0, on(36, 20) } }).getSample(0, 1000); ++gen;
        check(soft > 0.0f && soft < 0.005f, "slices: soft hits are quieter");
        p.setMap(SlicePlayer::order); p.restartOrder(); bool seq = true;
        for (int k = 0; k < 18; ++k) seq = seq && is(go({ { 0, on(k % 2 ? 38 : 100) } }).getSample(0, 1500), (float) (k % 16 + 1) / 100.0f);
        check(seq, "slices: any hit plays the next one, then round again");
        check(p.takes(on(127), N) && ! p.takes(juce::MidiMessage::controllerEvent(1, 1, 5), N), "slices: takes notes, leaves controllers alone");
        p.setMap(SlicePlayer::keys); check(! p.takes(on(35), N) && ! p.takes(on(52), N) && p.takes(on(51), N), "slices: keys outside the slices stay free for the Rack");
        juce::Random r(9); bool finite = true, bounded = true;
        for (int k = 0; k < 400; ++k) { std::vector<std::pair<int, juce::MidiMessage>> ev; for (int j = r.nextInt(12); --j >= 0;) ev.push_back({ r.nextInt(64), r.nextBool() ? on(30 + r.nextInt(30), 1 + r.nextInt(127)) : juce::MidiMessage::noteOff(1, 30 + r.nextInt(30)) });
            if (r.nextInt(20) == 0) ++gen; o = go(ev, 1 + r.nextInt(64)); for (int i = 0; i < o.getNumSamples(); ++i) { finite = finite && std::isfinite(o.getSample(0, i)); bounded = bounded && std::abs(o.getSample(0, i)) < 1.0f; } }
        check(finite && bounded, "slices: 400 blocks of frantic playing, nothing blows up");
    }
    {
        Flip::Engine e; e.prepare(sr);
        e.loadFile(tmp.getChildFile("drums.wav"), [&](bool, double) { d = true; }); wait(d);
        e.getSlices().setEnabled(true);
        juce::MidiBuffer m; m.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8) 100), 5); m.addEvent(juce::MidiMessage::noteOn(1, 20, (juce::uint8) 100), 6); m.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 7);
        juce::AudioBuffer<float> b(2, 4096); b.clear(); e.processSlices(m, b);
        check(b.getMagnitude(0, 4096) > 0.1f && m.getNumEvents() == 2, "engine: slice notes are played and not passed on, the rest is");
    }

    // ---- saving with the song
    {
        const auto audio = [&](Flip::Engine& e) { juce::File f; e.exportCurrent([&](juce::File x) { f = x; d = true; }); wait(d); juce::MemoryBlock mb; f.loadFileAsData(mb); f.deleteFile(); return mb; };
        const auto roundTrip = [](const juce::ValueTree& t) { juce::MemoryOutputStream o; t.writeToStream(o); return juce::ValueTree::readFromData(o.getData(), o.getDataSize()); };
        const auto src = tmp.getChildFile("song.wav"); tmp.getChildFile("drums.wav").copyFileTo(src);
        Flip::Engine e; e.prepare(sr);
        check(e.toState().isValid(), "save: nothing loaded is fine");
        e.loadFile(src, [&](bool, double) { d = true; }); wait(d);
        e.flip("roll", done); wait(d); e.setBarLocked(1, true, done); wait(d); e.flip("drift", done); wait(d);
        e.heartCurrent(); e.turn("half", done); wait(d); e.reverse(done); wait(d); e.setPitchSemitones(-3, done); wait(d);
        e.setFilter("lowpass", 1800, done); wait(d); e.getSlices().setEnabled(true); e.getSlices().setMap(SlicePlayer::order);
        const auto saved = roundTrip(e.toState()); const auto before = audio(e);
        { juce::MemoryOutputStream o; saved.writeToStream(o); check(o.getDataSize() < 4096, "save: small (" + juce::String((int) o.getDataSize()) + " bytes, no audio)"); }
        Flip::Engine f; f.prepare(sr); f.fromState(saved, done);
        check(roundTrip(f.toState()).isEquivalentTo(saved), "save: saving again before it has finished loading loses nothing");
        wait(d);
        check(audio(f) == before, "save: reopened song gives back the identical audio");
        const auto st = f.getLiveState();
        check((bool) st["sliceKeys"] && st["sliceMap"].toString() == "order" && (int) st["trayCount"] == 1 && (double) st["pitchSemitones"] == -3.0 && st["lockedBars"].size() == 1, "save: settings, hearts and kept bars come back");
        e.loadFromTray(0, done); wait(d); f.loadFromTray(0, done); wait(d);
        check(audio(e) == audio(f), "save: the hearted flip is identical too");
        e.flip("space", done); wait(d); f.flip("space", done); wait(d);
        check(audio(e) == audio(f), "save: the next flip carries on where it left off");
        src.moveFileTo(tmp.getChildFile("elsewhere.wav"));
        Flip::Engine g; g.prepare(sr); g.fromState(saved, done); wait(d);
        check(g.getLiveState()["missingFile"].toString() == "song.wav" && g.toState().isEquivalentTo(saved), "save: file moved: says which one, and keeps the song's flip");
        tmp.getChildFile("elsewhere.wav").moveFileTo(src);
        Flip::Engine h; h.prepare(sr); h.fromState(g.toState(), done); wait(d);
        check(audio(h) == before, "save: put the file back and it returns");
        Flip::Engine z; z.prepare(sr); juce::ValueTree junk("FlipState"); junk.setProperty("file", "not/a/path", nullptr); junk.setProperty("stepsPerBeat", 999, nullptr);
        z.fromState(junk, done); wait(d); check(z.getLiveState()["loadedFileName"].toString().isEmpty(), "save: junk is ignored safely");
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
