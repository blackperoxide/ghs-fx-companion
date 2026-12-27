// Guide guitar checks: in tune across the neck, fades, stops, never blows up.
//   g++ -std=c++17 -O2 tools/test_guide_guitar.cpp -o /tmp/gg && /tmp/gg [out.wav]
#include "../Source/GuideGuitar.h"
#include <cstdio>
#include <cstring>
using namespace RiffHouse;
static int fails = 0;
static void check(const char* n, bool ok, double v = 0) { std::printf("%s %s (%.3f)\n", ok ? "ok  " : "FAIL", n, v); fails += !ok; }
static double peak(const std::vector<float>& x, size_t a, size_t b) { double p = 0; for (size_t i = a; i < b && i < x.size(); ++i) p = std::max(p, (double) std::abs(x[i])); return p; }
/** Pitch by autocorrelation around the expected period, refined by parabola. */
static double hzOf(const std::vector<float>& x, size_t from, double sr, double expect)
{
    const int n = 8192, lo = (int) (sr / expect / 1.12), hi = (int) (sr / expect * 1.12) + 2;
    std::vector<double> r((size_t) hi + 2);
    for (int l = lo - 1; l <= hi + 1; ++l) { double s = 0, e = 0; for (int i = 0; i < n; ++i) { s += (double) x[from + (size_t) i] * x[from + (size_t) (i + l)]; e += (double) x[from + (size_t) (i + l)] * x[from + (size_t) (i + l)]; } r[(size_t) l] = s / std::sqrt(e + 1e-12); }
    int best = lo; for (int l = lo; l <= hi; ++l) if (r[(size_t) l] > r[(size_t) best]) best = l;
    const double a = r[(size_t) best - 1], b = r[(size_t) best], c = r[(size_t) best + 1];
    return sr / (best + 0.5 * (a - c) / (a - 2 * b + c));
}
int main(int argc, char** argv)
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        double worst = 0;
        for (int m = 33; m <= 88; m += 5)
        {
            GuideGuitar g; g.prepare(sr); g.setTone(0, 1, 0);
            std::vector<float> l((size_t) (sr * 0.6)); g.noteOn(0, (float) m, 0, sr * 2, 0); g.render(l.data(), nullptr, (int) l.size(), 1);
            const double want = 440 * std::pow(2, (m - 69) / 12.0), cents = 1200 * std::log2(hzOf(l, (size_t) (sr * 0.15), sr, want) / want);
            if (std::abs(cents) > std::abs(worst)) worst = cents;
        }
        check("in tune, worst cents", std::abs(worst) < 6, worst);
    }
    const double sr = 48000;
    auto play = [&](int flags, float slide, double len, double secs, float drv) { GuideGuitar g; g.prepare(sr); g.setTone(drv, .5f, 0); std::vector<float> l((size_t) (sr * secs)); g.noteOn(2, 50, flags, sr * len, slide); g.render(l.data(), nullptr, (int) l.size(), 1); return l; };
    auto n = play(0, 0, 1, 1.6, .3f), pm = play(GuideGuitar::palm, 0, 1, 1.6, .3f);
    check("audible, not clipping", peak(n, 0, 24000) > .1 && peak(n, 0, 24000) < 1, peak(n, 0, 24000));
    check("stops after the note ends", peak(n, 70000, 76000) < .002, peak(n, 70000, 76000));
    check("palm mute dies away sooner", peak(pm, 24000, 30000) < .4 * peak(n, 24000, 30000), peak(pm, 24000, 30000));
    auto sl = play(GuideGuitar::slide, 55, 1, 1.0, 0); check("slide arrives", std::abs(1200 * std::log2(hzOf(play(GuideGuitar::slide, 55, .5, .9, 0), 23500, sr, 196) / 196)) < 25, hzOf(sl, 1000, sr, 146.8));
    auto b = play(GuideGuitar::bend, 0, 1, 1, 0); check("bend rises a whole step", std::abs(1200 * std::log2(hzOf(b, 30000, sr, 164.8) / 164.81)) < 12, hzOf(b, 30000, sr, 164.8));
    double loud = 0; bool bad = false;
    for (float d : { 0.f, .5f, 1.f }) { GuideGuitar g; g.prepare(sr); g.setTone(d, 1, 1); std::vector<float> l(sr * 12), r(sr * 12); for (int i = 0; i < 240; ++i) { g.noteOn(i % 6, 40.f + (i * 7) % 40, (i * 37) & 2047, sr * .2, i % 5 ? 0 : 60); g.render(l.data() + i * 2400, r.data() + i * 2400, 2400, 1); } for (float x : l) { bad |= !std::isfinite(x); loud = std::max(loud, (double) std::abs(x)); } if (d == .5f) { g.damp(); std::vector<float> t(sr * 4); g.render(t.data(), nullptr, (int) t.size(), 1); g.render(t.data(), nullptr, 48000, 1); check("goes fully quiet after stop", peak(t, 180000, 192000) < 1e-3, peak(t, 180000, 192000)); } }
    check("240 random notes stay finite and sane", !bad && loud < 2.0, loud);
    check("starts silent", GuideGuitar().silent());
    if (argc > 1) { FILE* f = std::fopen(argv[1], "wb"); auto put = [&](uint32_t v, int k) { std::fwrite(&v, (size_t) k, 1, f); };
        GuideGuitar g; g.prepare(sr); g.setTone(.45f, .5f, .25f); const int N = (int) (sr * 6); std::vector<float> l((size_t) N), r((size_t) N); int fr[] = { 7, 8, 10, 11, 9, 10, 12, 9 }, st[] = { 1, 1, 1, 1, 2, 2, 2, 3 }, op[] = { 40, 45, 50, 55 }, fl[] = { 4, 0, 1, 1, 0, 1, 1, 0 };
        for (int i = 0; i < 16; ++i) { int k = i % 8; g.noteOn(st[k], (float) (op[st[k]] + fr[k]), fl[k], sr * .24, k ? 0 : (float) (op[1] + 8)); g.render(l.data() + i * 12000, r.data() + i * 12000, 12000, .8f); }
        for (int s = 0; s < 3; ++s) g.noteOn(s, (float) (op[s] + (s ? 7 : 5)), 0, sr * 1.6, 0); g.render(l.data() + 192000, r.data() + 192000, N - 192000, .8f);
        std::fwrite("RIFF", 1, 4, f); put(36 + N * 4, 4); std::fwrite("WAVEfmt ", 1, 8, f); put(16, 4); put(1, 2); put(2, 2); put(48000, 4); put(192000, 4); put(4, 2); put(16, 2); std::fwrite("data", 1, 4, f); put(N * 4, 4);
        for (int i = 0; i < N; ++i) { put((uint32_t) (int) (std::clamp(l[i], -1.f, 1.f) * 32000), 2); put((uint32_t) (int) (std::clamp(r[i], -1.f, 1.f) * 32000), 2); } std::fclose(f); }
    std::printf("%d failed\n", fails); return fails;
}
