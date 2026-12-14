#include "ChordDetect.h"

#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace ChordDetect
{
    namespace
    {
        constexpr int numChords = 12 * numQualities; // state index = quality * 12 + root
        constexpr int noChordState = numChords;      // one extra state for silence / no clear chord
        constexpr int numStates = numChords + 1;

        using Chroma = std::array<float, 12>;

        // Templates expect overtones, not just the chord's own notes: a low root's 5th
        // harmonic is its major 3rd, so a plain "root + 5th" power chord also lights up
        // a faint major 3rd. Each chord note adds harmonics 1-6 (falling off by 0.55 each),
        // folded onto pitch classes; the root is weighted a little heavier than the rest.
        Chroma makeTemplate(int root, int quality)
        {
            static constexpr int harmonicSemis[6] = { 0, 12, 19, 24, 28, 31 };
            std::vector<std::pair<int, float>> notes { { 0, 1.0f }, { 7, 0.85f } };
            if (quality == major) notes.push_back({ 4, 0.8f });
            if (quality == minor) notes.push_back({ 3, 0.8f });
            if (quality == power) notes.push_back({ 12, 0.6f });
            Chroma t {};
            for (const auto& [interval, weight] : notes)
            {
                float amp = weight;
                for (int h = 0; h < 6; ++h, amp *= 0.55f)
                    t[(size_t) ((root + interval + harmonicSemis[h]) % 12)] += amp;
            }
            float norm = 0.0f;
            for (auto v : t) norm += v * v;
            norm = std::sqrt(norm);
            for (auto& v : t) v /= norm;
            return t;
        }

        // Krumhansl-Kessler key profiles, C major / C minor.
        constexpr std::array<float, 12> kkMajor { 6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f, 2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f };
        constexpr std::array<float, 12> kkMinor { 6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f, 2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f };

        float pearson(const Chroma& a, const std::array<float, 12>& profile, int rotate)
        {
            float ma = 0.0f, mb = 0.0f;
            for (int i = 0; i < 12; ++i) { ma += a[(size_t) i]; mb += profile[(size_t) i]; }
            ma /= 12.0f; mb /= 12.0f;
            float num = 0.0f, da = 0.0f, db = 0.0f;
            for (int i = 0; i < 12; ++i)
            {
                const float x = a[(size_t) ((i + rotate) % 12)] - ma;
                const float y = profile[(size_t) i] - mb;
                num += x * y; da += x * x; db += y * y;
            }
            return (da > 0.0f && db > 0.0f) ? num / std::sqrt(da * db) : 0.0f;
        }

        const char* const pcNames[12] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    }

    juce::String chordName(int root, int quality)
    {
        const juce::String r = pcNames[((root % 12) + 12) % 12];
        if (quality == minor) return r + "m";
        if (quality == power) return r + "5";
        return r;
    }

    juce::String keyName(const Key& k)
    {
        return juce::String(pcNames[((k.root % 12) + 12) % 12]) + (k.minor ? " minor" : " major");
    }

    std::vector<int> chordNotes(int root, int quality)
    {
        const int base = 48 + ((root % 12) + 12) % 12;
        if (quality == power) return { base, base + 7, base + 12 };
        return { base, base + (quality == minor ? 3 : 4), base + 7 };
    }

    Result analyse(const float* mono, int numSamples, double sampleRate, const Options& opt)
    {
        Result result;
        if (mono == nullptr || numSamples <= 0 || sampleRate <= 0.0)
            return result;
        result.lengthSeconds = numSamples / sampleRate;

        // ~0.35 s window for low-note resolution, hop of a quarter of that (~90 ms).
        const int order = sampleRate > 32000.0 ? 14 : 13;
        const int fftSize = 1 << order;
        const int hop = fftSize / 4;
        juce::dsp::FFT fft(order);
        juce::dsp::WindowingFunction<float> window((size_t) fftSize, juce::dsp::WindowingFunction<float>::hann, false);

        // Precompute, for each FFT bin in range, which pitch class it feeds and how much.
        // Fundamentals of guitar/bass/keys chords sit in ~40 Hz - 1.6 kHz; above that it's
        // mostly harmonics, which smear the chroma towards the 5th and major 3rd.
        struct BinMap { int bin; int pc; float weight; bool bass; };
        std::vector<BinMap> bins;
        for (int k = 1; k < fftSize / 2; ++k)
        {
            const double f = k * sampleRate / fftSize;
            if (f < 40.0 || f > 1600.0) continue;
            const double midi = 69.0 + 12.0 * std::log2(f / 440.0);
            const double nearest = std::round(midi);
            const double d = std::abs(midi - nearest); // 0..0.5 semitones off
            const float closeness = (float) std::pow(std::cos(juce::MathConstants<double>::pi * d), 2.0);
            if (closeness < 0.1f) continue;
            const float tilt = (float) (f <= 200.0 ? 1.0 : std::sqrt(200.0 / f)); // favour fundamentals
            bins.push_back({ k, ((int) nearest % 12 + 12) % 12, closeness * tilt, f < 200.0 });
        }

        std::vector<float> fftBuf((size_t) fftSize * 2);
        std::vector<Chroma> chroma, bassChroma;
        std::vector<float> energy;

        for (int start = 0; start < numSamples; start += hop)
        {
            std::fill(fftBuf.begin(), fftBuf.end(), 0.0f);
            const int n = std::min(fftSize, numSamples - start);
            std::copy(mono + start, mono + start + n, fftBuf.begin());
            window.multiplyWithWindowingTable(fftBuf.data(), (size_t) fftSize);
            fft.performFrequencyOnlyForwardTransform(fftBuf.data(), true);

            Chroma c {}, b {};
            float e = 0.0f, frameMax = 0.0f;
            for (const auto& m : bins)
            {
                const float mag = fftBuf[(size_t) m.bin];
                e += mag * mag;
                frameMax = std::max(frameMax, mag);
            }
            if (frameMax > 0.0f)
                for (const auto& m : bins)
                {
                    // Gentle compression relative to this frame's loudest bin, so a quiet
                    // chord tone still counts without overtones flattening everything.
                    const float v = std::log1p(8.0f * fftBuf[(size_t) m.bin] / frameMax) * m.weight;
                    c[(size_t) m.pc] += v;
                    if (m.bass) b[(size_t) m.pc] += v;
                }
            chroma.push_back(c);
            bassChroma.push_back(b);
            energy.push_back(e);
            if (start + fftSize >= numSamples) break;
        }

        const int numFrames = (int) chroma.size();
        if (numFrames == 0)
            return result;

        const float maxEnergy = *std::max_element(energy.begin(), energy.end());
        const float silenceRatio = std::pow(10.0f, opt.silenceDb / 10.0f); // energy is power

        std::array<Chroma, numChords> templates;
        for (int q = 0; q < numQualities; ++q)
            for (int r = 0; r < 12; ++r)
                templates[(size_t) (q * 12 + r)] = makeTemplate(r, q);

        // Frame scores: cosine similarity with each template, plus a small nudge
        // towards the chord whose root the bass is playing.
        std::vector<std::array<float, numStates>> score((size_t) numFrames);
        Chroma keyChroma {};
        for (int t = 0; t < numFrames; ++t)
        {
            auto& s = score[(size_t) t];
            const bool silent = maxEnergy <= 0.0f || energy[(size_t) t] < maxEnergy * silenceRatio;
            Chroma c = chroma[(size_t) t];
            float norm = 0.0f;
            for (auto v : c) norm += v * v;
            norm = std::sqrt(norm);
            if (silent || norm <= 1.0e-9f)
            {
                s.fill(0.0f);
                s[noChordState] = 1.0f;
                continue;
            }
            for (auto& v : c) v /= norm;
            for (int i = 0; i < 12; ++i) keyChroma[(size_t) i] += c[(size_t) i];

            const auto& bc = bassChroma[(size_t) t];
            const float bassMax = *std::max_element(bc.begin(), bc.end());
            for (int st = 0; st < numChords; ++st)
            {
                float dot = 0.0f;
                for (int i = 0; i < 12; ++i) dot += c[(size_t) i] * templates[(size_t) st][(size_t) i];
                const int root = st % 12;
                const float bassBonus = bassMax > 0.0f ? opt.bassWeight * bc[(size_t) root] / bassMax : 0.0f;
                s[(size_t) st] = dot + bassBonus;
            }
            s[noChordState] = 0.6f;  // anything that fits no chord this badly is noise / drums only
        }

        // Viterbi: best label sequence where each change costs changePenalty.
        std::vector<std::array<float, numStates>> delta((size_t) numFrames);
        std::vector<std::array<int, numStates>> back((size_t) numFrames);
        delta[0] = score[0];
        for (int t = 1; t < numFrames; ++t)
        {
            const auto& prev = delta[(size_t) t - 1];
            int bestPrev = 0;
            for (int st = 1; st < numStates; ++st)
                if (prev[(size_t) st] > prev[(size_t) bestPrev]) bestPrev = st;
            for (int st = 0; st < numStates; ++st)
            {
                const float stay = prev[(size_t) st];
                const float move = prev[(size_t) bestPrev] - opt.changePenalty;
                if (stay >= move) { delta[(size_t) t][(size_t) st] = stay + score[(size_t) t][(size_t) st]; back[(size_t) t][(size_t) st] = st; }
                else              { delta[(size_t) t][(size_t) st] = move + score[(size_t) t][(size_t) st]; back[(size_t) t][(size_t) st] = bestPrev; }
            }
        }
        std::vector<int> path((size_t) numFrames);
        {
            const auto& last = delta[(size_t) numFrames - 1];
            path[(size_t) numFrames - 1] = (int) (std::max_element(last.begin(), last.end()) - last.begin());
            for (int t = numFrames - 1; t > 0; --t)
                path[(size_t) t - 1] = back[(size_t) t][(size_t) path[(size_t) t]];
        }

        // Runs of one label -> segments; too-short runs take their longer neighbour's label.
        const double frameSeconds = hop / sampleRate;
        const int minFrames = std::max(1, (int) std::round(opt.minSegmentSeconds / frameSeconds));
        struct Run { int state, first, last; };
        auto toRuns = [&]
        {
            std::vector<Run> runs;
            for (int t = 0; t < numFrames; ++t)
                if (runs.empty() || runs.back().state != path[(size_t) t]) runs.push_back({ path[(size_t) t], t, t });
                else runs.back().last = t;
            return runs;
        };
        // Each merge removes at least one run, so this ends.
        for (;;)
        {
            const auto runs = toRuns();
            if (runs.size() <= 1) break;
            bool merged = false;
            for (size_t i = 0; i < runs.size() && !merged; ++i)
            {
                const auto& r = runs[i];
                if (r.last - r.first + 1 >= minFrames) continue;
                const int prevLen = i > 0 ? runs[i - 1].last - runs[i - 1].first + 1 : -1;
                const int nextLen = i + 1 < runs.size() ? runs[i + 1].last - runs[i + 1].first + 1 : -1;
                const int into = prevLen >= nextLen ? runs[i - 1].state : runs[i + 1].state;
                for (int t = r.first; t <= r.last; ++t) path[(size_t) t] = into;
                merged = true;
            }
            if (!merged) break;
        }

        // Frame t's window is centred on t*hop + fftSize/2.
        const double offset = (fftSize / 2 - hop / 2) / sampleRate;
        for (const auto& r : toRuns())
        {
            if (r.state == noChordState) continue;
            Segment seg;
            seg.root = r.state % 12;
            seg.quality = r.state / 12;
            seg.startSeconds = juce::jlimit(0.0, result.lengthSeconds, r.first == 0 ? 0.0 : r.first * frameSeconds + offset);
            seg.endSeconds = juce::jlimit(0.0, result.lengthSeconds,
                                          r.last == numFrames - 1 ? result.lengthSeconds : (r.last + 1) * frameSeconds + offset);
            float sum = 0.0f;
            for (int t = r.first; t <= r.last; ++t) sum += score[(size_t) t][(size_t) r.state];
            // Mean match (incl. the small bass nudge) mapped so ~0.6 (barely beats "no chord") = 0 and ~0.95 = 1.
            seg.confidence = juce::jlimit(0.0f, 1.0f, (sum / (float) (r.last - r.first + 1) - 0.6f) / 0.35f);
            if (seg.endSeconds > seg.startSeconds)
                result.segments.push_back(seg);
        }

        // Key: Krumhansl-Kessler on the whole file, plus a nudge towards keys whose
        // tonic chord takes up a lot of the song (settles relative major/minor).
        double chordTime = 0.0;
        std::array<double, 12> majorTonicTime {}, minorTonicTime {};
        for (const auto& s : result.segments)
        {
            const double d = s.endSeconds - s.startSeconds;
            chordTime += d;
            if (s.quality != minor) majorTonicTime[(size_t) s.root] += d;
            if (s.quality != major) minorTonicTime[(size_t) s.root] += d;
        }
        float best = -2.0f, second = -2.0f;
        for (int r = 0; r < 12; ++r)
            for (int m = 0; m < 2; ++m)
            {
                float v = pearson(keyChroma, m ? kkMinor : kkMajor, r);
                if (chordTime > 0.0)
                    v += 0.25f * (float) ((m ? minorTonicTime : majorTonicTime)[(size_t) r] / chordTime);
                // Songs tend to start and (especially) end on the tonic chord.
                auto isTonic = [&](const Segment& sg) { return sg.root == r && (sg.quality == power || (sg.quality == minor) == (m == 1)); };
                if (!result.segments.empty())
                {
                    if (isTonic(result.segments.front())) v += 0.06f;
                    if (isTonic(result.segments.back())) v += 0.1f;
                }
                if (v > best) { second = best; best = v; result.key.root = r; result.key.minor = m == 1; }
                else if (v > second) second = v;
            }
        result.key.confidence = juce::jlimit(0.0f, 1.0f, (best - second) * 3.0f); // margin over the runner-up key
        return result;
    }

    juce::var toVar(const Result& r)
    {
        auto* o = new juce::DynamicObject();
        auto* k = new juce::DynamicObject();
        k->setProperty("root", r.key.root);
        k->setProperty("minor", r.key.minor);
        k->setProperty("name", keyName(r.key));
        k->setProperty("confidence", r.key.confidence);
        o->setProperty("key", juce::var(k));
        o->setProperty("length", r.lengthSeconds);
        juce::Array<juce::var> segs;
        for (const auto& s : r.segments)
        {
            auto* so = new juce::DynamicObject();
            so->setProperty("start", s.startSeconds);
            so->setProperty("end", s.endSeconds);
            so->setProperty("root", s.root);
            so->setProperty("quality", s.quality);
            so->setProperty("name", chordName(s.root, s.quality));
            so->setProperty("confidence", s.confidence);
            segs.add(juce::var(so));
        }
        o->setProperty("segments", segs);
        return juce::var(o);
    }
}
