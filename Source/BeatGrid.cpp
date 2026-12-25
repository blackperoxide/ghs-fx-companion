#include "BeatGrid.h"
#include "RiffHouseEngine.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace BeatGrid
{

double tempoFromName(const juce::String& fileName)
{
    const auto s = fileName.toLowerCase();
    const int at = s.indexOf("bpm");
    if (at < 0) return 0.0;

    // Number just before "bpm" ("92bpm", "92.5 bpm", "92_bpm") ...
    int end = at;
    while (end > 0 && juce::String(" _-").containsChar(s[end - 1])) --end;
    int start = end;
    while (start > 0 && (juce::CharacterFunctions::isDigit(s[start - 1]) || s[start - 1] == '.')) --start;
    double v = s.substring(start, end).getDoubleValue();

    // ... or just after it ("bpm92", "bpm 92").
    if (v < 40.0 || v > 240.0)
        v = s.substring(at + 3).trimCharactersAtStart(" _-=:").getDoubleValue();

    return v >= 40.0 && v <= 240.0 ? v : 0.0;
}

namespace
{
    constexpr double hopSeconds = 0.005;

    // How much louder each 5 ms gets, summed over three bands so a hi-hat
    // counts even while a bass note is ringing.
    std::vector<float> onsetEnvelope(const juce::AudioBuffer<float>& a, double sr)
    {
        const int hop = juce::jmax(1, juce::roundToInt(hopSeconds * sr));
        const int n = a.getNumSamples(), chans = a.getNumChannels();
        const int frames = n / hop;
        std::vector<float> env((size_t) juce::jmax(0, frames), 0.0f);
        if (frames < 4 || chans == 0) return env;

        const auto coeff = [sr](double hz) { return (float) (1.0 - std::exp(-juce::MathConstants<double>::twoPi * hz / sr)); };
        const float cLow = coeff(150.0), cMid = coeff(2500.0);
        float lp1 = 0.0f, lp2 = 0.0f;
        float prev[3] = { 0.0f, 0.0f, 0.0f };

        for (int f = 0; f < frames; ++f)
        {
            double e[3] = { 0.0, 0.0, 0.0 };
            for (int i = f * hop; i < (f + 1) * hop; ++i)
            {
                float x = 0.0f;
                for (int c = 0; c < chans; ++c) x += a.getSample(c, i);
                x /= (float) chans;
                lp1 += cLow * (x - lp1);
                lp2 += cMid * (x - lp2);
                const float bands[3] = { lp1, lp2 - lp1, x - lp2 };
                for (int b = 0; b < 3; ++b) e[b] += bands[b] * bands[b];
            }
            for (int b = 0; b < 3; ++b)
            {
                const float level = std::log10(1.0e-5f + (float) std::sqrt(e[b] / hop));
                if (f > 0) env[(size_t) f] += juce::jmax(0.0f, level - prev[b]);
                prev[b] = level;
            }
        }
        // The very first frame is an onset if the file starts on a hit.
        env[0] = *std::max_element(env.begin(), env.end()) * (a.getMagnitude(0, juce::jmin(n, hop * 2)) > 0.05f ? 0.5f : 0.0f);
        const float mean = std::accumulate(env.begin(), env.end(), 0.0f) / (float) frames;
        for (auto& v : env) v = juce::jmax(0.0f, v - mean);
        return env;
    }

    float at(const std::vector<float>& v, double pos)
    {
        const int i = (int) std::floor(pos);
        if (i < 0 || i + 1 >= (int) v.size()) return 0.0f;
        const float f = (float) (pos - i);
        return v[(size_t) i] * (1.0f - f) + v[(size_t) i + 1] * f;
    }

    // Strongest hit within +/- 15 ms of a beat, so loose playing still counts.
    float near(const std::vector<float>& v, double pos)
    {
        float best = 0.0f;
        for (int d = -3; d <= 3; ++d)
            best = juce::jmax(best, at(v, pos + d) * (1.0f - 0.12f * (float) std::abs(d)));
        return best;
    }

    float combScore(const std::vector<float>& env, double period, double phase)
    {
        float sum = 0.0f;
        int count = 0;
        for (double p = phase; p < (double) env.size(); p += period, ++count) sum += near(env, p);
        return count > 0 ? sum / (float) count : 0.0f;
    }

    std::pair<double, float> bestPhase(const std::vector<float>& env, double period)
    {
        double phase = 0.0;
        float best = -1.0f;
        for (double p = 0.0; p < period; p += 1.0)
        {
            const float s = combScore(env, period, p);
            if (s > best) { best = s; phase = p; }
        }
        return { phase, best };
    }
}

Tempo detect(const juce::AudioBuffer<float>& audio, double sr, double knownBpm)
{
    Tempo t;
    const auto env = onsetEnvelope(audio, sr);
    const int frames = (int) env.size();
    const double framesPerSecond = sr / juce::jmax(1, juce::roundToInt(hopSeconds * sr));
    t.bpm = knownBpm;
    if (frames < (int) framesPerSecond) return t;

    const double energy = std::inner_product(env.begin(), env.end(), env.begin(), 0.0);
    if (energy <= 0.0) return t;

    if (knownBpm <= 0.0)
    {
        // Autocorrelation at each candidate beat and its multiples, leaning
        // gently towards ordinary song tempos.
        double bestBpm = 0.0, bestScore = 0.0, total = 0.0;
        int count = 0;
        const auto corr = [&](double lag)
        {
            double s = 0.0;
            for (int i = 0; i + lag + 1 < frames; ++i) s += env[(size_t) i] * at(env, i + lag);
            return s / energy;
        };
        for (double bpm = 60.0; bpm <= 180.0; bpm += 0.5)
        {
            const double lag = 60.0 / bpm * framesPerSecond;
            double s = 0.0, w = 0.0;
            for (int m : { 1, 2, 4 })
                if (lag * m < frames * 0.6) { s += corr(lag * m); w += 1.0; }
            if (w <= 0.0) continue;
            const double octaves = std::log2(bpm / 95.0);
            s = s / w * std::exp(-0.5 * octaves * octaves / 0.49);
            total += s; ++count;
            if (s > bestScore) { bestScore = s; bestBpm = bpm; }
        }
        if (bestBpm <= 0.0) return t;

        // A small tempo error becomes a big timing error by the last bar, so
        // refine against the whole file, preferring a whole number when it
        // fits as well - most loops are made at one.
        double fine = bestBpm;
        float fineScore = -1.0f;
        for (double bpm = bestBpm - 1.0; bpm <= bestBpm + 1.0; bpm += 0.05)
        {
            const float s = bestPhase(env, 60.0 / bpm * framesPerSecond).second;
            if (s > fineScore) { fineScore = s; fine = bpm; }
        }
        const double whole = std::round(fine);
        if (std::abs(whole - fine) <= 0.35
            && bestPhase(env, 60.0 / whole * framesPerSecond).second >= fineScore * 0.93f)
            fine = whole;
        t.bpm = fine;
        const double mean = count > 0 ? total / count : 0.0;
        t.confidence = (float) juce::jlimit(0.0, 1.0, (bestScore - mean) / juce::jmax(1.0e-9, bestScore));
    }
    else
        t.confidence = 1.0f;

    // Where the first beat is. A loop cut or bounced on the grid starts at 0,
    // and people play a little early or late, so stay at 0 unless the beat is
    // clearly somewhere else.
    const double period = 60.0 / t.bpm * framesPerSecond;
    const auto best = bestPhase(env, period);
    const double fromZero = juce::jmin(best.first, period - best.first);
    const bool zeroIsFine = fromZero <= period * 0.12 || combScore(env, period, 0.0) >= best.second * 0.8f;
    t.firstBeatSeconds = zeroIsFine ? 0.0 : best.first / framesPerSecond;
    return t;
}

Grid makeGrid(int numSamples, double sr, double bpm, double firstBeatSeconds, int stepsPerBeat)
{
    Grid g;
    g.stepsPerBeat = juce::jlimit(1, 8, stepsPerBeat);
    if (bpm <= 0.0 || sr <= 0.0) return g;
    g.samplesPerStep = 60.0 / bpm * sr / g.stepsPerBeat;
    g.firstStep = juce::jmax(0.0, firstBeatSeconds * sr);
    // A few ms short of the last step still counts (MP3 trims, rounded exports).
    const double available = numSamples - g.firstStep + 0.01 * sr;
    g.numSteps = juce::jmax(0, (int) std::floor(available / g.samplesPerStep));
    if (g.numSteps >= g.stepsPerBar())
        g.numSteps -= g.numSteps % g.stepsPerBar(); // whole bars, so it loops
    return g;
}

Style styleFor(const juce::String& id)
{
    //                       min max  rev    rest   stut   pitch  groove
    if (id == "roll")  return { 1, 2, 0.08f, 0.02f, 0.35f, 0.12f, 0.70f };
    if (id == "drift") return { 2, 4, 0.22f, 0.06f, 0.05f, 0.30f, 0.60f };
    if (id == "space") return { 2, 6, 0.28f, 0.28f, 0.00f, 0.10f, 0.65f };
    return                      { 1, 3, 0.10f, 0.05f, 0.12f, 0.00f, 0.80f }; // bounce
}

namespace
{
    // Copies `len` output samples from srcStart, `speed` times as fast (tape
    // style, so pitch and speed move together but the slot length is fixed).
    void renderChop(const juce::AudioBuffer<float>& src, double srcStart, juce::AudioBuffer<float>& out,
                    int outStart, int len, double speed, bool reversed, double sr)
    {
        const int n = src.getNumSamples();
        const int fadeIn = juce::jmin(len / 4, (int) (0.001 * sr)), fadeOut = juce::jmin(len / 4, (int) (0.005 * sr));
        for (int c = 0; c < out.getNumChannels(); ++c)
        {
            const float* s = src.getReadPointer(c);
            float* d = out.getWritePointer(c);
            for (int i = 0; i < len; ++i)
            {
                const double pos = srcStart + (reversed ? len - 1 - i : i) * speed;
                const int k = (int) std::floor(pos);
                float v = 0.0f;
                if (k >= 0 && k < n)
                {
                    const float f = (float) (pos - k);
                    if (f < 1.0e-6f) v = s[k];
                    else
                    {
                        // 4-point Hermite
                        const float a = s[juce::jmax(0, k - 1)], b = s[k];
                        const float e = k + 1 < n ? s[k + 1] : 0.0f, g = k + 2 < n ? s[k + 2] : 0.0f;
                        const float c1 = 0.5f * (e - a), c2 = a - 2.5f * b + 2.0f * e - 0.5f * g, c3 = 0.5f * (g - a) + 1.5f * (b - e);
                        v = ((c3 * f + c2) * f + c1) * f + b;
                    }
                }
                if (i < fadeIn) v *= (float) i / (float) fadeIn;
                if (len - 1 - i < fadeOut) v *= (float) (len - 1 - i) / (float) fadeOut;
                d[outStart + i] = v;
            }
        }
    }
}

juce::AudioBuffer<float> build(const juce::AudioBuffer<float>& source, const Grid& g, const Style& style,
                               double sr, juce::int64 seed, const juce::AudioBuffer<float>* previous,
                               const std::vector<int>& lockedBars)
{
    if (! g.valid() || source.getNumChannels() == 0) return {};
    juce::AudioBuffer<float> out(source.getNumChannels(), g.length());
    out.clear();

    juce::Random r(seed);
    r.nextInt(); // neighbouring seeds start out alike
    const int perBar = g.stepsPerBar();
    const bool canLock = previous != nullptr && previous->getNumSamples() == g.length()
                         && previous->getNumChannels() == source.getNumChannels();
    const auto barLocked = [&](int step)
    {
        return canLock && std::find(lockedBars.begin(), lockedBars.end(), step / perBar) != lockedBars.end();
    };

    int step = 0;
    while (step < g.numSteps)
    {
        const int barEnd = juce::jmin(g.numSteps, (step / perBar + 1) * perBar);
        if (barLocked(step))
        {
            const int a = g.outPos(step), b = g.outPos(barEnd);
            for (int c = 0; c < out.getNumChannels(); ++c) out.copyFrom(c, a, *previous, c, a, b - a);
            step = barEnd;
            continue;
        }

        // Chops never cross a bar line, so every bar starts with a fresh "1".
        const int steps = juce::jmin(style.minSteps + r.nextInt(style.maxSteps - style.minSteps + 1), barEnd - step);
        const int a = g.outPos(step), len = g.outPos(step + steps) - a;
        const int inBar = step % perBar;
        const bool downbeat = inBar == 0;

        // Always draw every die, so one setting doesn't reshuffle the rest.
        const float dGroove = r.nextFloat(), dRest = r.nextFloat(), dRev = r.nextFloat(), dStut = r.nextFloat(), dPitch = r.nextFloat();
        const int dBar = r.nextInt(juce::jmax(1, g.numBars())), dAny = r.nextInt(g.numSteps), dInterval = r.nextInt(3);

        int from;
        if (g.numBars() > 0 && (downbeat || dGroove < style.keepGroove))
            from = dBar * perBar + inBar;               // same spot, another bar: the groove survives
        else
        {
            from = dAny - dAny % g.stepsPerBeat + inBar % g.stepsPerBeat; // any beat, same place within it
            while (from + steps > g.numSteps && from >= g.stepsPerBeat) from -= g.stepsPerBeat;
        }

        if (! downbeat && dRest < style.restProb) { step += steps; continue; }

        double speed = 1.0;
        if (! downbeat && dPitch < style.pitchProb)
            speed = std::pow(2.0, (dInterval == 0 ? -12 : dInterval == 1 ? -5 : 7) / 12.0); // stay near the key
        const bool reversed = ! downbeat && dRev < style.reverseProb;
        const double srcStart = g.firstStep + from * g.samplesPerStep;

        if (! downbeat && dStut < style.stutterProb)
        {
            const int half = len / 2;
            renderChop(source, srcStart, out, a, half, speed, reversed, sr);
            renderChop(source, srcStart, out, a + half, len - half, speed, reversed, sr);
        }
        else
            renderChop(source, srcStart, out, a, len, speed, reversed, sr);
        step += steps;
    }
    return out;
}

double foldedRate(double oldBpm, double newBpm, int& doublings)
{
    doublings = 0;
    if (oldBpm <= 0.0 || newBpm <= 0.0) return 1.0;
    doublings = juce::roundToInt(std::log2(newBpm / oldBpm));
    return newBpm / oldBpm / std::pow(2.0, doublings);
}

juce::AudioBuffer<float> retime(const juce::AudioBuffer<float>& loop, int numBeats, double rate)
{
    const int n = loop.getNumSamples(), chans = loop.getNumChannels();
    if (n == 0 || chans == 0 || numBeats <= 0 || rate <= 0.0 || std::abs(rate - 1.0) < 1.0e-6) return loop;

    const double outLen = n / rate;
    juce::AudioBuffer<float> out(chans, juce::roundToInt(outLen));
    out.clear();
    const int extra = 4096; // the stretcher needs run-off past the end of each beat
    const int blend = 96;   // ~2 ms where one beat hands over to the next

    for (int b = 0; b < numBeats; ++b)
    {
        const int from = (int) ((juce::int64) b * n / numBeats), to = (int) ((juce::int64) (b + 1) * n / numBeats);
        juce::AudioBuffer<float> beat(chans, juce::jmax(8192, to - from + extra));
        for (int c = 0; c < chans; ++c)
            for (int i = 0; i < beat.getNumSamples(); ++i)
            {
                // Past its own end a beat reads backwards into itself, never on into the
                // next beat: the stretcher would let that beat's hit through early (a flam).
                const int len = to - from, k = i % (2 * len);
                beat.setSample(c, i, loop.getSample(c, from + (k < len ? k : 2 * len - 1 - k)));
            }
        const auto stretched = RiffHouse::timeStretch(beat, rate);

        const int outFrom = juce::roundToInt(b * outLen / numBeats), outTo = juce::roundToInt((b + 1) * outLen / numBeats);
        for (int c = 0; c < chans; ++c)
        {
            const float* s = stretched.getReadPointer(c);
            float* d = out.getWritePointer(c);
            for (int i = 0; i < outTo - outFrom + blend && i < stretched.getNumSamples(); ++i)
            {
                float g = 1.0f;
                if (i < blend) g = (float) i / (float) blend;
                else if (i >= outTo - outFrom) g = 1.0f - (float) (i - (outTo - outFrom)) / (float) blend;
                d[(outFrom + i) % out.getNumSamples()] += s[i] * g;
            }
        }
    }
    return out;
}

}
