#include "SlicePlayer.h"

void SlicePlayer::trigger(int slice) noexcept { clicked = slice; }

bool SlicePlayer::takes(const juce::MidiMessage& m, int numSlices) const noexcept
{
    if (! enabled.load() || numSlices <= 0 || ! m.isNoteOnOrOff()) return false;
    return map.load() == order || (m.getNoteNumber() >= firstKey && m.getNoteNumber() < firstKey + numSlices);
}

void SlicePlayer::release(Voice& v) const noexcept
{
    if (v.active && v.releaseLeft < 0) v.releaseLeft = fadeSamples(0.004);
}

void SlicePlayer::start(int slice, int note, float velocity, int numSlices, int length) noexcept
{
    if (slice < 0 || slice >= numSlices || length <= 0) return;
    for (auto& v : voices) release(v);

    Voice* free = nullptr;
    for (auto& v : voices)
        if (! v.active) { free = &v; break; }
    if (free == nullptr)            // all still fading: reuse the quietest
    {
        free = &voices[0];
        for (auto& v : voices)
            if (v.releaseLeft < free->releaseLeft) free = &v;
    }

    *free = Voice();
    free->active = true;
    free->note = note;
    free->pos = (int) ((juce::int64) slice * length / numSlices);
    free->end = (int) ((juce::int64) (slice + 1) * length / numSlices);
    free->level = 0.15f + 0.85f * velocity;
    lastSlice = slice;
}

void SlicePlayer::renderVoices(juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& src, int from, int to, float gain) noexcept
{
    const int fadeIn = fadeSamples(0.001), fadeEnd = fadeSamples(0.005), fadeRelease = fadeSamples(0.004);
    const int outChans = out.getNumChannels(), srcChans = src.getNumChannels();
    for (auto& v : voices)
    {
        for (int i = from; i < to && v.active; ++i)
        {
            float g = v.level * gain;
            if (v.age < fadeIn) g *= (float) v.age / (float) fadeIn;
            const int left = v.end - v.pos;
            if (left < fadeEnd) g *= (float) left / (float) fadeEnd;
            if (v.releaseLeft >= 0) g *= (float) v.releaseLeft / (float) fadeRelease;

            if (outChans == 1 && srcChans > 1)
                out.addSample(0, i, g * 0.5f * (src.getSample(0, v.pos) + src.getSample(1, v.pos)));
            else
                for (int c = 0; c < outChans; ++c)
                    out.addSample(c, i, g * src.getSample(juce::jmin(c, srcChans - 1), v.pos));

            ++v.age;
            if (++v.pos >= v.end || (v.releaseLeft >= 0 && --v.releaseLeft < 0)) v.active = false;
        }
    }
}

void SlicePlayer::process(const juce::MidiBuffer& midi, juce::AudioBuffer<float>& out, const juce::AudioBuffer<float>& source,
                          int numSlices, juce::uint32 generation, float gain) noexcept
{
    const int length = source.getNumSamples();
    if (generation != seenGeneration)
    {
        for (auto& v : voices) v.active = false; // their positions belong to the old audio
        seenGeneration = generation;
        nextInOrder = 0;
    }
    if (restart.exchange(false)) nextInOrder = 0;

    const int click = clicked.exchange(-1);
    if (length == 0 || source.getNumChannels() == 0 || numSlices <= 0) return;
    if (click >= 0) start(click, -1, 0.85f, numSlices, length);

    int done = 0;
    for (const auto meta : midi)
    {
        const auto m = meta.getMessage();
        if (! takes(m, numSlices)) continue;
        const int at = juce::jlimit(done, out.getNumSamples(), meta.samplePosition);
        renderVoices(out, source, done, at, gain);
        done = at;

        if (m.isNoteOn())
        {
            int slice = m.getNoteNumber() - firstKey;
            if (map.load() == order)
            {
                slice = nextInOrder % numSlices;
                nextInOrder = (slice + 1) % numSlices;
            }
            start(slice, m.getNoteNumber(), m.getFloatVelocity(), numSlices, length);
        }
        else if (holdToPlay.load())
        {
            for (auto& v : voices)
                if (v.note == m.getNoteNumber()) release(v);
        }
    }
    renderVoices(out, source, done, out.getNumSamples(), gain);
}
