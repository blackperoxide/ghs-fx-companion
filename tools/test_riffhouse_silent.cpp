// A chart with no backing audio must still run, at the chosen speed, and stop after the last note.
// Built against the plugin's own shared code (see docs in CLAUDE.md); needs CFFIXED_USER_HOME set to a scratch folder.
#include "../Source/RiffHouseEngine.h"
#include <CoreFoundation/CoreFoundation.h>
#include <iostream>
int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto dir = RiffHouse::chartsFolder();
    if (!dir.getFullPathName().contains("scratch")) { std::cout << "refusing to touch " << dir.getFullPathName() << "\n"; return 2; }
    dir.getChildFile("silent.riffchart.json").replaceWithText(R"({"riffChart":1,"title":"Silent","instrument":"guitar","bpm":120,"backing":[],"part":"","notes":[[1.0,0.5,45],[3.0,0.5,47]]})");
    int fails = 0;
    auto check = [&](const char* name, bool ok) { std::cout << (ok ? "ok   " : "FAIL ") << name << "\n"; fails += !ok; };
    for (double rate : { 1.0, 0.5 })
    {
        RiffHouse::Engine e; e.prepare(48000, 512);
        bool loaded = false;
        e.loadChartAsync("silent", true, rate, [&](juce::var) { loaded = true; });
        for (int i = 0; i < 300 && !loaded; ++i) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
        check("chart loads", loaded);
        juce::AudioBuffer<float> b(2, 512); b.clear();
        auto pos = [&] { return (double) e.getLiveState()["pos"]; };
        e.renderBacking(b); check("stays put until play", pos() < 0.001);
        e.setTransport(true, 0, 1.0f);
        for (int i = 0; i < 94; ++i) e.renderBacking(b); // about one second of audio
        check("moves at the chosen speed", std::abs(pos() - 1.0027 * rate) < 0.02);
        check("adds no sound", b.getMagnitude(0, 512) == 0.0f);
        for (int i = 0; i < 1400; ++i) e.renderBacking(b);
        check("stops itself after the last note", !(bool) e.getLiveState()["playing"] && std::abs(pos() - 5.5) < 0.1);
    }
    return fails;
}
