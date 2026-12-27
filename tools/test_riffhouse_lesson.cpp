// The real engine: separate levels, guide guitar timing, stepping, speed changes, lessons and video import.
// Built against the plugin's shared code like test_riffhouse_silent.cpp; needs CFFIXED_USER_HOME set to a scratch folder.
#include "../Source/RiffHouseEngine.h"
#include <CoreFoundation/CoreFoundation.h>
#include <iostream>
int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto dir = RiffHouse::chartsFolder();
    if (!dir.getFullPathName().contains("scratch")) { std::cout << "refusing to touch " << dir.getFullPathName() << "\n"; return 2; }
    int fails = 0;
    auto check = [&](const char* name, bool ok, juce::String why = {}) { std::cout << (ok ? "ok   " : "FAIL ") << name << "  " << why << "\n"; fails += !ok; };
    auto spin = [](const std::function<bool()>& until, int tries = 3000) { for (int i = 0; i < tries && !until(); ++i) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false); };

    // Two stems at 44.1k (host runs at 48k): song = 300 Hz, part = 1000 Hz
    auto tone = [&](const char* name, double hz, float amp)
    {
        auto f = dir.getParentDirectory().getChildFile(name); f.deleteFile();
        juce::AudioBuffer<float> b(2, 44100 * 6);
        for (int c = 0; c < 2; ++c) for (int i = 0; i < b.getNumSamples(); ++i) b.setSample(c, i, amp * (float) std::sin(6.283185307 * hz * i / 44100.0));
        std::unique_ptr<juce::OutputStream> os(f.createOutputStream()); juce::WavAudioFormat w;
        if (auto wr = std::unique_ptr<juce::AudioFormatWriter>(w.createWriterFor(os.get(), 44100, 2, 16, {}, 0))) { os.release(); wr->writeFromAudioSampleBuffer(b, 0, b.getNumSamples()); }
        return f.getFullPathName();
    };
    auto* o = new juce::DynamicObject(); juce::var chart(o);
    o->setProperty("riffChart", 1); o->setProperty("title", "Stems"); o->setProperty("instrument", "guitar"); o->setProperty("bpm", 120);
    o->setProperty("backing", juce::Array<juce::var> { tone("song.wav", 300, 0.25f) }); o->setProperty("part", tone("part.wav", 1000, 0.25f));
    o->setProperty("notes", juce::JSON::parse("[[1.0,0.5,57],[2.0,0.5,60]]"));
    dir.getChildFile("stems.riffchart.json").replaceWithText(juce::JSON::toString(chart));

    RiffHouse::Engine e; e.prepare(48000, 512);
    juce::AudioBuffer<float> b(2, 512);
    auto run = [&](double secs) { std::vector<float> x; for (int i = 0; i < (int) (secs * 48000 / 512); ++i) { b.clear(); e.renderBacking(b); for (int k = 0; k < 512; ++k) x.push_back(b.getSample(0, k)); } return x; };
    auto level = [](const std::vector<float>& x, double hz, size_t from = 0, size_t n = 0) { if (!n) n = x.size() - from; double c = 0, s = 0; for (size_t i = 0; i < n; ++i) { const double w = 6.283185307 * hz * (double) i / 48000; c += x[from + i] * std::cos(w); s += x[from + i] * std::sin(w); } return 2 * std::sqrt(c * c + s * s) / (double) n; };
    auto peak = [](const std::vector<float>& x, double a, double z) { float p = 0; for (size_t i = (size_t) (a * 48000); i < x.size() && i < (size_t) (z * 48000); ++i) p = std::max(p, std::abs(x[i])); return p; };
    auto load = [&](const char* id, double rate) { juce::var got; bool done = false; e.loadChartAsync(id, true, rate, [&](juce::var v) { got = v; done = true; }); spin([&] { return done; }); return got; };

    auto got = load("stems", 1.0);
    check("song and part load separately", (bool) got["backingLoaded"] && (bool) got["partLoaded"]);
    check("length and waveform", std::abs((double) got["length"] - 6) < 0.05 && got["wave"].size() == 700, got["length"].toString());
    e.setMix(1, 1, 0); e.setTransport(true, 0, 1); auto x = run(0.5);
    check("both play at full level", std::abs(level(x, 300) - .25) < .03 && std::abs(level(x, 1000) - .25) < .03, juce::String(level(x, 300)) + " " + juce::String(level(x, 1000)));
    e.setMix(1, 0, 0); run(0.02); x = run(0.4);
    check("part switches off while playing, song stays", level(x, 300) > .2 && level(x, 1000) < .01, juce::String(level(x, 1000)));
    float step = 0; e.setMix(0, 0, 0); { auto y = run(0.05); for (size_t i = 1; i < y.size(); ++i) step = std::max(step, std::abs(y[i] - y[i - 1])); } check("switching doesn't click", step < 0.03f, juce::String(step));

    auto rows = juce::JSON::parse("[[1.0,0.5,57,2,0,0],[2.0,0.5,60,2,0,0]]");
    for (double rate : { 1.0, 0.5 })
    {
        e.setTransport(false, 0, 1); run(1.0); // let the last pass fade
        load("stems", rate); e.setGuideNotes(rows); e.setMix(0, 0, 1); e.setGuideTone(.2f, .8f, 0); e.setTransport(true, 0, 1); x = run(2.6 / rate);
        const auto n1 = 1.0 / rate, n2 = 2.0 / rate; double at = 0; for (size_t i = 0; i < x.size() && at == 0; ++i) if (std::abs(x[i]) > .004f) at = (double) i / 48000;
        check(rate == 1 ? "guide plays on time" : "guide plays on time at half speed", std::abs(at - n1) < .006, juce::String(at, 4) + " wanted " + juce::String(n1));
        check("  right pitch", level(x, 220, (size_t) ((n1 + .08) * 48000), 9600) > 3 * level(x, 247, (size_t) ((n1 + .08) * 48000), 9600) && peak(x, n2 + .02, n2 + .2) > .02);
    }
    e.setTransport(false, 1.0, 1); run(1.0); e.setMix(1, 1, 0); check("quiet when paused", peak(run(.1), 0, .1) < .001f);
    e.pluck(2, 57, 0); x = run(.4); check("one tapped note sounds while paused", peak(x, 0, .3) > .03f, juce::String(peak(x, 0, .3)));
    run(3); check("and fades to nothing", peak(run(.1), 0, .1) < .0005f);

    // Dragging the speed slider: the last request wins, and playback keeps its place in the song.
    load("stems", 1.0); e.setTransport(true, 2.0, 1); int answered = 0; for (double r : { .95, .9, .85, .8, .75, .7, .65, .6 }) e.setRateAsync(r, [&] { ++answered; });
    spin([&] { return answered == 8; }); { const double p0 = e.getLiveState()["pos"]; run(1.0); const double moved = (double) e.getLiveState()["pos"] - p0; check("last speed wins", std::abs(moved - .6) < .02 && std::abs(p0 - 2) < .05, juce::String(moved) + " from " + juce::String(p0)); }

    check("lesson saves and loads", RiffHouse::saveLesson("stems", "{\"version\":1,\"edits\":{}}") && RiffHouse::loadLesson("stems").contains("edits"));
    check("junk isn't saved, ids can't leave the folder", !RiffHouse::saveLesson("stems", "nope") && RiffHouse::saveLesson("../../oops", "{}") && !dir.getParentDirectory().getParentDirectory().getChildFile("oops.lesson.json").existsAsFile());
    for (int i = 1; i < argc; ++i)
    {
        juce::var v; bool done = false; const juce::File f(argv[i]);
        e.importAudioAsync(f, "guitar", [&](juce::var r) { v = r; done = true; }); spin([&] { return done; }, 20000);
        const auto id = v["id"].toString();
        check(("video becomes a lesson: " + f.getFileName()).toRawUTF8(), id.isNotEmpty() && RiffHouse::videoFor(id) == f && juce::File(v["backing"][0].toString()).existsAsFile(), v["error"].toString() + " " + juce::String(v["notes"].size()) + " notes");
        if (id.isNotEmpty()) { auto c = load(id.toRawUTF8(), 1.0); check("  and plays", (bool) c["backingLoaded"], c["length"].toString() + " s"); RiffHouse::setVideoFor(id, {}); check("  video can be taken off, file untouched", RiffHouse::videoFor(id) == juce::File() && f.existsAsFile()); }
    }
    std::cout << fails << " failed\n";
    return fails;
}
