#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

/**
 * The guide guitar: plays a Riff House chart so you can hear the part without
 * the recording. One plucked string (Karplus-Strong) per guitar string, then a
 * small amp: drive, a cabinet-style low-pass, and an echo.
 *
 * Plain C++ with no JUCE so it can be tested on its own (tools/test_guide_guitar.cpp).
 * Nothing here allocates or locks after prepare().
 */
namespace RiffHouse
{
    struct GuideNote
    {
        double t = 0, dur = 0;  // chart seconds
        float midi = 60;
        int string = 0, flags = 0;
        float slideTo = 0;      // MIDI pitch to arrive at by the end, 0 = no slide
    };

    class GuideGuitar
    {
    public:
        // Same bits as ArrangementImport.h
        enum { hammer = 1, pull = 2, slide = 4, bend = 8, palm = 16, harmonic = 32, dead = 64, tremolo = 128, vibrato = 256, accent = 512, tap = 1024 };
        static constexpr int numStrings = 8;

        void prepare(double newRate)
        {
            sr = newRate > 0 ? newRate : 48000.0;
            for (auto& v : strings) { v.line.assign((size_t) (sr / 25.0) + 8, 0.0f); v.live = false; }
            echo.assign((size_t) (sr * 0.5), 0.0f);
            echoPos = 0; hp = hpIn = lp1 = lp2 = lp3 = 0; energy = 0;
        }

        /** All 0-1. */
        void setTone(float newDrive, float newTone, float newSpace) noexcept
        {
            drive = limit(newDrive); tone = limit(newTone); space = limit(newSpace);
        }

        /** lengthSamples counts output samples, so a slowed-down song holds its notes for longer. */
        void noteOn(int s, float midi, int flags, double lengthSamples, float slideTo) noexcept
        {
            auto& v = strings[(size_t) std::clamp(s, 0, numStrings - 1)];
            if (v.line.empty()) return;
            const float hz = pitch(midi);
            const bool legato = v.live && v.level > 0.02f && (flags & (hammer | pull | tap)) != 0;

            v.age = 0; v.length = std::max(sr * 0.05, lengthSamples); v.flags = flags;
            v.from = hz; v.to = slideTo > 0 ? pitch(slideTo) : hz;
            v.release = 1.0f; v.live = true;
            const bool muted = (flags & palm) != 0, dull = (flags & dead) != 0;
            const double ring = dull ? 0.05 : muted ? 0.28 : 4.5 * std::pow(0.985, std::max(0.0f, midi - 40.0f)); // seconds to fade 60 dB
            v.loss = (float) std::pow(10.0, -3.0 / (hz * ring));
            v.smooth = dull ? 0.5f : muted ? 0.42f : 0.18f; // weight of the one-sample average in the loop
            if (!legato) v.hz = hz;
            pluck(v, hz, legato ? 0.35f : (flags & accent) ? 1.0f : 0.8f, legato, muted || dull);
        }

        /** Stop or jump: fade everything quickly rather than cutting it. */
        void damp() noexcept { for (auto& v : strings) if (v.live) v.length = std::min(v.length, v.age); }

        bool silent() const noexcept
        {
            if (energy > 1.0e-5f) return false;
            for (auto& v : strings) if (v.live) return false;
            return true;
        }

        /** Adds n samples to left/right. */
        void render(float* left, float* right, int n, float gain) noexcept
        {
            if (silent() || echo.empty()) return;
            const float pre = 1.0f + 45.0f * drive * drive, post = 0.62f / std::tanh(std::min(3.0f, 0.55f * pre));
            const float cut = 1.0f - (float) std::exp(-6.2831853 * (1500.0 + 6500.0 * tone * tone) / sr);
            const float low = (float) std::exp(-6.2831853 * 75.0 / sr);
            const float relStep = (float) std::exp(-1.0 / (0.03 * sr)), glide = 1.0f - (float) std::exp(-1.0 / (0.006 * sr));
            const int echoLen = (int) echo.size(), tapA = (int) (sr * 0.31), tapB = (int) (sr * 0.43);

            for (int i = 0; i < n; ++i)
            {
                float x = 0;
                for (auto& v : strings) if (v.live) x += tick(v, relStep, glide);
                const float h = low * (hp + x - hpIn); hpIn = x; hp = h;
                float y = std::tanh(h * pre * 0.9f) * post;
                lp1 += cut * (y - lp1); lp2 += cut * (lp1 - lp2); lp3 += cut * (lp2 - lp3);
                y = lp3;
                const float a = echo[(size_t) ((echoPos - tapA + echoLen) % echoLen)], b = echo[(size_t) ((echoPos - tapB + echoLen) % echoLen)];
                echo[(size_t) echoPos] = y + 0.32f * a * space;
                echoPos = (echoPos + 1) % echoLen;
                energy = std::max(std::abs(y), energy * 0.99995f);
                left[i] += gain * (y + 0.45f * space * a);
                if (right != nullptr) right[i] += gain * (y + 0.45f * space * b);
            }
        }

    private:
        struct String
        {
            std::vector<float> line;
            size_t write = 0;
            bool live = false;
            float hz = 110, from = 110, to = 110, loss = 0.99f, smooth = 0.2f, last = 0, level = 0, release = 1;
            double age = 0, length = 0;
            int flags = 0;
        };

        static float limit(float v) noexcept { return std::clamp(std::isfinite(v) ? v : 0.0f, 0.0f, 1.0f); }
        static float pitch(float midi) noexcept { return 440.0f * std::pow(2.0f, (std::clamp(midi, 23.0f, 100.0f) - 69.0f) / 12.0f); }
        float noise() noexcept { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed * 4.6566e-10f; }

        /** One period of filtered noise, notched where a pick near the bridge would leave a node. */
        void pluck(String& v, float hz, float force, bool add, bool soft) noexcept
        {
            const int size = (int) v.line.size(), period = std::min(size - 4, (int) (sr / hz) + 1), notch = std::max(1, period / 7);
            const float k = soft ? 0.22f : 0.5f;
            float f = 0, mean = 0;
            // Built in place: the newest `period` samples of the line are what the loop reads next.
            for (int i = 0; i < period; ++i)
            {
                f += k * (noise() - f);
                auto& s = v.line[(v.write + (size_t) (size - period + i)) % (size_t) size];
                const float e = force * f * 1.6f;
                s = add ? s + e * 0.4f : e;
                mean += s;
            }
            mean /= (float) period;
            for (int i = period - 1; i >= 0; --i)
            {
                auto& s = v.line[(v.write + (size_t) (size - period + i)) % (size_t) size];
                s -= mean;
                if (!add && i >= notch) s -= 0.7f * v.line[(v.write + (size_t) (size - period + i - notch)) % (size_t) size];
            }
            v.level = std::max(v.level, 0.2f);
            if (!add) v.last = 0;
        }

        float tick(String& v, float relStep, float glide) noexcept
        {
            // Where the pitch should be now: slide over the last part of the note, bend up a whole step, vibrato.
            float target = v.from;
            const float part = (float) std::min(1.0, v.age / v.length), secs = (float) (v.age / sr);
            if (v.to != v.from) target = v.from + (v.to - v.from) * std::clamp((part - 0.55f) / 0.45f, 0.0f, 1.0f);
            if (v.flags & bend) target *= 1.0f + 0.12246f * std::clamp(part / 0.45f, 0.0f, 1.0f);
            if (v.flags & vibrato) target *= 1.0f + 0.009f * std::min(1.0f, secs * 4.0f) * std::sin(secs * 34.0f);
            v.hz += glide * (target - v.hz);

            const int size = (int) v.line.size();
            const float delay = std::clamp((float) sr / v.hz - v.smooth, 3.0f, (float) size - 4.0f);
            const int whole = (int) delay;
            const float t = delay - (float) whole;
            auto at = [&](int back) { return v.line[(v.write + (size_t) (size - back)) % (size_t) size]; };
            const float a = at(whole - 1), b = at(whole), c = at(whole + 1), d = at(whole + 2);
            const float in = b + 0.5f * t * (c - a + t * (2.0f * a - 5.0f * b + 4.0f * c - d + t * (3.0f * (b - c) + d - a)));

            const float out = v.loss * ((1.0f - v.smooth) * in + v.smooth * v.last);
            v.last = in;
            v.line[v.write] = out;
            v.write = (v.write + 1) % (size_t) size;

            v.age += 1.0;
            if (v.age >= v.length) v.release *= relStep;
            v.level += 0.002f * (std::abs(out) - v.level);
            if (v.release < 0.0005f || (secs > 0.2f && v.level < 0.00005f)) v.live = false;
            return out * v.release;
        }

        double sr = 48000.0;
        std::array<String, numStrings> strings;
        std::vector<float> echo;
        int echoPos = 0;
        float drive = 0.35f, tone = 0.5f, space = 0.2f, hp = 0, hpIn = 0, lp1 = 0, lp2 = 0, lp3 = 0, energy = 0;
        uint32_t seed = 22222;
    };
}
