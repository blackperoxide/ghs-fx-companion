#include "FlipEngine.h"
#include "ChordDetect.h"
#include "RiffHouseEngine.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>

namespace Flip
{

namespace
{
    // Simple speed-change pitch shift (duration changes slightly) - used for
    // per-chop jitter during a flip. Authentic to how classic sample chops
    // get "tuned" (SP-1200/MPC-style), and avoids RiffHouse::timeStretch's
    // 8192-sample minimum-length guard, which most individual chops are
    // under.
    void resamplePitchOnly(juce::AudioBuffer<float>& buf, float semitones)
    {
        if (std::abs(semitones) < 0.01f || buf.getNumSamples() < 8) return;
        const double speed = std::pow(2.0, semitones / 12.0);
        const int outLen = juce::jmax(1, (int) (buf.getNumSamples() / speed));
        juce::AudioBuffer<float> out(buf.getNumChannels(), outLen);
        for (int c = 0; c < buf.getNumChannels(); ++c)
        {
            juce::LagrangeInterpolator li;
            li.process(speed, buf.getReadPointer(c), out.getWritePointer(c), outLen);
        }
        buf = std::move(out);
    }

    // Pitch shift that keeps duration unchanged: RiffHouse::timeStretch (WSOLA)
    // makes the buffer `ratio` times longer at the same pitch, then resampling
    // it back down to the original length raises pitch by `ratio` and restores
    // the original duration. Falls back to no change on very short buffers -
    // RiffHouse::timeStretch itself no-ops under 8192 samples.
    void shiftPitchPreserveDuration(juce::AudioBuffer<float>& buf, float semitones)
    {
        if (std::abs(semitones) < 0.01f) return;
        const double ratio = std::pow(2.0, semitones / 12.0);
        const int originalLen = buf.getNumSamples();
        if (originalLen < 8192) return;

        auto stretched = RiffHouse::timeStretch(buf, 1.0 / ratio);
        juce::AudioBuffer<float> resampled(stretched.getNumChannels(), originalLen);
        for (int c = 0; c < stretched.getNumChannels(); ++c)
        {
            juce::LagrangeInterpolator li;
            li.process(ratio, stretched.getReadPointer(c), resampled.getWritePointer(c), originalLen);
        }
        buf = std::move(resampled);
    }

    void addFade(juce::AudioBuffer<float>& buf, int fadeSamples)
    {
        const int n = buf.getNumSamples();
        fadeSamples = juce::jmin(fadeSamples, n / 2);
        if (fadeSamples <= 0) return;
        for (int c = 0; c < buf.getNumChannels(); ++c)
        {
            auto* d = buf.getWritePointer(c);
            for (int i = 0; i < fadeSamples; ++i)
            {
                const float g = (float) i / (float) fadeSamples;
                d[i] *= g;
                d[n - 1 - i] *= g;
            }
        }
    }
}

const std::vector<Profile>& profiles()
{
    static const std::vector<Profile> p = {
        { "bounce", "Bounce", 80.0f, 220.0f, 0.15f, 0.0f, 0.05f },
        { "roll", "Roll", 40.0f, 140.0f, 0.10f, 2.0f, 0.02f },
        { "drift", "Drift", 250.0f, 700.0f, 0.25f, 4.0f, 0.10f },
        { "space", "Space", 300.0f, 900.0f, 0.35f, 0.0f, 0.35f },
    };
    return p;
}

Engine::Engine()
{
    formats.registerBasicFormats();
}

Engine::~Engine()
{
    pool.removeAllJobs(true, 2000);
}

void Engine::prepare(double sr) noexcept
{
    hostSampleRate = sr;
}

void Engine::loadFile(const juce::File& file, std::function<void(bool, double)> onDone)
{
    pool.addJob([this, file, onDone]
    {
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        bool ok = reader != nullptr;
        double lengthSeconds = 0.0;

        if (ok)
        {
            const int len = (int) juce::jmin(reader->lengthInSamples, (juce::int64) (reader->sampleRate * 60 * 10));
            juce::AudioBuffer<float> buf((int) reader->numChannels, len);
            reader->read(&buf, 0, len, 0, true, true);

            original = std::move(buf);
            originalSampleRate.store(reader->sampleRate);
            originalLength.store(original.getNumSamples());
            lengthSeconds = (double) original.getNumSamples() / reader->sampleRate;
            pressCount = 0;

            const auto named = BeatGrid::tempoFromName(file.getFileNameWithoutExtension());
            auto tempo = BeatGrid::detect(original, reader->sampleRate, named);
            tempo.fromName = named > 0.0;

            {
                const juce::ScopedLock l(metaLock);
                loadedFileName = file.getFileName();
                history.clear();
                lastChords = juce::var(); // belonged to the previous file
                detected = tempo;
                bpm = tempo.bpm;
                firstBeatSeconds = tempo.firstBeatSeconds;
                lockedBars.clear();
            }

            currentBase = original;
            recomputeCurrentFromBase();
        }

        if (onDone)
            juce::MessageManager::callAsync([onDone, ok, lengthSeconds] { onDone(ok, lengthSeconds); });
    });
}

juce::AudioBuffer<float> Engine::buildFlip(const Profile& profile, juce::int64 seed) const
{
    const int chans = original.getNumChannels();
    const int totalLen = original.getNumSamples();
    if (chans == 0 || totalLen == 0)
        return {};

    juce::Random r(seed);
    const double sr = originalSampleRate.load();

    std::vector<juce::AudioBuffer<float>> chops;
    int covered = 0;

    while (covered < totalLen && chops.size() < 4096)
    {
        const float chopMs = juce::jmap(r.nextFloat(), 0.0f, 1.0f, profile.minChopMs, profile.maxChopMs);
        const int chopLen = juce::jmax(64, (int) (chopMs * 0.001 * sr));
        int srcStart = r.nextInt(juce::jmax(1, totalLen));
        int avail = juce::jmin(chopLen, totalLen - srcStart);
        if (avail < 64)
        {
            srcStart = 0;
            avail = juce::jmin(chopLen, totalLen);
        }

        juce::AudioBuffer<float> chop(chans, avail);
        for (int c = 0; c < chans; ++c)
            chop.copyFrom(c, 0, original, c, srcStart, avail);
        addFade(chop, (int) (0.003 * sr));

        if (r.nextFloat() < profile.reverseProb)
            for (int c = 0; c < chans; ++c)
            {
                auto* d = chop.getWritePointer(c);
                std::reverse(d, d + chop.getNumSamples());
            }

        if (profile.pitchJitterSemis > 0.0f)
        {
            const float semis = juce::jmap(r.nextFloat(), 0.0f, 1.0f, -profile.pitchJitterSemis, profile.pitchJitterSemis);
            resamplePitchOnly(chop, semis);
        }

        if (r.nextFloat() < profile.gapProb)
        {
            const int gapLen = (int) (0.05 * sr) + r.nextInt(juce::jmax(1, (int) (0.15 * sr)));
            juce::AudioBuffer<float> gap(chans, gapLen);
            gap.clear();
            covered += gapLen;
            chops.push_back(std::move(gap));
        }

        covered += chop.getNumSamples();
        chops.push_back(std::move(chop));
    }

    juce::AudioBuffer<float> out(chans, covered);
    out.clear();
    int pos = 0;
    for (auto& c : chops)
    {
        for (int ch = 0; ch < chans; ++ch)
            out.copyFrom(ch, pos, c, ch, 0, c.getNumSamples());
        pos += c.getNumSamples();
    }
    return out;
}

BeatGrid::Grid Engine::currentGrid() const
{
    return BeatGrid::makeGrid(original.getNumSamples(), originalSampleRate.load(), bpm, firstBeatSeconds, stepsPerBeat);
}

juce::AudioBuffer<float> Engine::buildNext(const Profile& profile, juce::int64 seed)
{
    if (beatLock)
    {
        const auto grid = currentGrid();
        if (grid.valid())
        {
            // Before the first flip (or after a free-time one) there is nothing on
            // this grid to keep, so a locked bar means "keep that bar of the original".
            juce::AudioBuffer<float> asLoaded;
            const juce::AudioBuffer<float>* keepFrom = &currentBase;
            if (! lockedBars.empty() && currentBase.getNumSamples() != grid.length())
            {
                asLoaded.setSize(original.getNumChannels(), grid.length());
                asLoaded.clear();
                const int start = juce::roundToInt(grid.firstStep);
                const int n = juce::jmin(grid.length(), original.getNumSamples() - start);
                for (int c = 0; c < asLoaded.getNumChannels(); ++c)
                    asLoaded.copyFrom(c, 0, original, c, start, n);
                keepFrom = &asLoaded;
            }
            return BeatGrid::build(original, grid, BeatGrid::styleFor(profile.id), originalSampleRate.load(),
                                   seed, keepFrom, lockedBars);
        }
    }
    return buildFlip(profile, seed);
}

void Engine::applyFilterAndPitch(juce::AudioBuffer<float>& inOut) const
{
    const double sr = originalSampleRate.load();

    if (filterType != "none" && inOut.getNumSamples() > 0)
    {
        const double cutoff = juce::jlimit(20.0, sr * 0.45, (double) filterCutoffHz);
        auto coeffs = (filterType == "highpass")
                          ? juce::dsp::IIR::Coefficients<float>::makeHighPass(sr, cutoff)
                          : juce::dsp::IIR::Coefficients<float>::makeLowPass(sr, cutoff);
        for (int c = 0; c < inOut.getNumChannels(); ++c)
        {
            juce::dsp::IIR::Filter<float> filter(coeffs);
            auto* d = inOut.getWritePointer(c);
            for (int i = 0; i < inOut.getNumSamples(); ++i)
                d[i] = filter.processSample(d[i]);
        }
    }

    if (std::abs(pitchSemitones) > 0.01f)
        shiftPitchPreserveDuration(inOut, pitchSemitones);
}

void Engine::pushBaseToHistory()
{
    const juce::ScopedLock l(metaLock);
    history.push_back(currentBase);
    if (history.size() > 8)
        history.erase(history.begin());
}

void Engine::recomputeCurrentFromBase()
{
    juce::AudioBuffer<float> rendered = currentBase;
    applyFilterAndPitch(rendered);

    // `rendered` is still at the loaded file's own sample rate; renderPreview
    // copies samples 1:1 into the host's buffer, so resample to the host rate
    // here - same fix RiffHouse::Engine::installBacking already applies to
    // its own backing-track buffer for the same reason.
    const double fileRate = originalSampleRate.load();
    if (rendered.getNumSamples() > 0 && std::abs(fileRate - hostSampleRate) > 0.5)
    {
        const double ratio = fileRate / hostSampleRate;
        const int outLen = juce::jmax(1, (int) (rendered.getNumSamples() / ratio));
        juce::AudioBuffer<float> resampled(rendered.getNumChannels(), outLen);
        for (int c = 0; c < rendered.getNumChannels(); ++c)
        {
            juce::LagrangeInterpolator li;
            li.process(ratio, rendered.getReadPointer(c), resampled.getWritePointer(c), outLen);
        }
        rendered = std::move(resampled);
    }

    const juce::SpinLock::ScopedLockType lock(currentLock);
    current = std::move(rendered);
    playPos = 0;
}

void Engine::flip(const juce::String& profileId, std::function<void()> onDone)
{
    pool.addJob([this, profileId, onDone]
    {
        if (original.getNumSamples() == 0)
        {
            if (onDone) juce::MessageManager::callAsync(onDone);
            return;
        }

        const Profile* chosen = &profiles()[0];
        for (auto& p : profiles())
            if (p.id == profileId) { chosen = &p; break; }

        pushBaseToHistory();
        currentBase = buildNext(*chosen, ++pressCount);

        {
            const juce::ScopedLock l(metaLock);
            currentProfileId = chosen->id;
        }

        recomputeCurrentFromBase();

        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::turn(const juce::String& rerollPoint, std::function<void()> onDone)
{
    pool.addJob([this, rerollPoint, onDone]
    {
        if (currentBase.getNumSamples() == 0)
        {
            if (onDone) juce::MessageManager::callAsync(onDone);
            return;
        }

        const int n = currentBase.getNumSamples();
        // On the grid: half the bars / the last beat / the last bar. Free time has
        // no bars to go by, so those are approximated as fractions of the length.
        const auto grid = currentGrid();
        const bool onGrid = beatLock && grid.valid() && grid.length() == n;
        const int splitSample = onGrid
            ? grid.outPos(rerollPoint == "half" ? (grid.numBars() > 1 ? grid.numBars() / 2 * grid.stepsPerBar() : grid.numSteps / 2)
                          : rerollPoint == "end" ? grid.numSteps - grid.stepsPerBeat
                                                 : juce::jmax(0, grid.numSteps - grid.stepsPerBar()))
            : rerollPoint == "half" ? n / 2
            : rerollPoint == "end" ? (int) (n * 0.9)
                                   : (int) (n * 0.875); // lastBar (approx)

        juce::String profileId;
        {
            const juce::ScopedLock l(metaLock);
            profileId = currentProfileId;
        }
        const Profile* chosen = &profiles()[0];
        for (auto& p : profiles())
            if (p.id == profileId) { chosen = &p; break; }

        pushBaseToHistory();

        juce::AudioBuffer<float> kept(currentBase.getNumChannels(), splitSample);
        for (int c = 0; c < kept.getNumChannels(); ++c)
            kept.copyFrom(c, 0, currentBase, c, 0, splitSample);

        // On the grid the new take is the same length and already lines up, so its
        // own second part is used; in free time any stretch will do.
        auto tail = onGrid ? buildNext(*chosen, ++pressCount) : buildFlip(*chosen, ++pressCount);
        const int tailStart = onGrid ? splitSample : 0;
        const int tailLen = juce::jmin(tail.getNumSamples() - tailStart, n - splitSample);

        juce::AudioBuffer<float> out(kept.getNumChannels(), splitSample + tailLen);
        for (int c = 0; c < out.getNumChannels(); ++c)
        {
            out.copyFrom(c, 0, kept, c, 0, splitSample);
            if (tailLen > 0)
                out.copyFrom(c, splitSample, tail, c, tailStart, tailLen);
        }
        if (! onGrid)
            addFade(out, (int) (0.003 * originalSampleRate.load()));

        currentBase = std::move(out);
        recomputeCurrentFromBase();

        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::reverse(std::function<void()> onDone)
{
    pool.addJob([this, onDone]
    {
        pushBaseToHistory();
        for (int c = 0; c < currentBase.getNumChannels(); ++c)
        {
            auto* d = currentBase.getWritePointer(c);
            std::reverse(d, d + currentBase.getNumSamples());
        }
        recomputeCurrentFromBase();
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::setPitchSemitones(float semitones, std::function<void()> onDone)
{
    pool.addJob([this, semitones, onDone]
    {
        {
            const juce::ScopedLock l(metaLock);
            pitchSemitones = juce::jlimit(-7.0f, 7.0f, semitones);
        }
        recomputeCurrentFromBase();
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::setFilter(const juce::String& type, float cutoffHz, std::function<void()> onDone)
{
    pool.addJob([this, type, cutoffHz, onDone]
    {
        {
            const juce::ScopedLock l(metaLock);
            filterType = type;
            filterCutoffHz = cutoffHz;
        }
        recomputeCurrentFromBase();
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::back(std::function<void()> onDone)
{
    pool.addJob([this, onDone]
    {
        juce::AudioBuffer<float> restored;
        bool has = false;
        {
            const juce::ScopedLock l(metaLock);
            if (!history.empty())
            {
                restored = history.back();
                history.pop_back();
                has = true;
            }
        }
        if (has)
        {
            currentBase = std::move(restored);
            recomputeCurrentFromBase();
        }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::setBeatLock(bool shouldLock, std::function<void()> onDone)
{
    pool.addJob([this, shouldLock, onDone]
    {
        { const juce::ScopedLock l(metaLock); beatLock = shouldLock; }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::setTempo(double newBpm, std::function<void()> onDone)
{
    pool.addJob([this, newBpm, onDone]
    {
        const bool toDetected = newBpm <= 0.0;
        const double wanted = toDetected ? detected.bpm : juce::jlimit(30.0, 300.0, newBpm);
        // The first beat depends on the tempo, so look for it again.
        const double first = toDetected ? detected.firstBeatSeconds
                                        : BeatGrid::detect(original, originalSampleRate.load(), wanted).firstBeatSeconds;
        {
            const juce::ScopedLock l(metaLock);
            bpm = wanted;
            firstBeatSeconds = first;
            lockedBars.clear();
        }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::setStepsPerBeat(int steps, std::function<void()> onDone)
{
    pool.addJob([this, steps, onDone]
    {
        {
            // Bars keep their length whatever the grid, so locked bars stay locked.
            const juce::ScopedLock l(metaLock);
            stepsPerBeat = steps >= 4 ? 4 : steps >= 2 ? 2 : 1;
        }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::setBarLocked(int bar, bool shouldLock, std::function<void()> onDone)
{
    pool.addJob([this, bar, shouldLock, onDone]
    {
        {
            const juce::ScopedLock l(metaLock);
            lockedBars.erase(std::remove(lockedBars.begin(), lockedBars.end(), bar), lockedBars.end());
            if (shouldLock && juce::isPositiveAndBelow(bar, currentGrid().numBars()))
                lockedBars.push_back(bar);
        }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::heartCurrent()
{
    pool.addJob([this]
    {
        juce::AudioBuffer<float> snapshot;
        {
            const juce::SpinLock::ScopedLockType l(currentLock);
            snapshot = current;
        }
        const juce::ScopedLock l2(metaLock);
        if (tray.size() >= 8)
            tray.erase(tray.begin());
        tray.push_back(std::move(snapshot));
    });
}

void Engine::unheart(int trayIndex)
{
    pool.addJob([this, trayIndex]
    {
        const juce::ScopedLock l(metaLock);
        if (juce::isPositiveAndBelow(trayIndex, (int) tray.size()))
            tray.erase(tray.begin() + trayIndex);
    });
}

void Engine::loadFromTray(int trayIndex, std::function<void()> onDone)
{
    pool.addJob([this, trayIndex, onDone]
    {
        juce::AudioBuffer<float> picked;
        bool has = false;
        {
            const juce::ScopedLock l(metaLock);
            if (juce::isPositiveAndBelow(trayIndex, (int) tray.size()))
            {
                picked = tray[(size_t) trayIndex];
                has = true;
            }
        }
        if (has)
        {
            pushBaseToHistory();
            currentBase = std::move(picked);
            recomputeCurrentFromBase();
        }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::renderPreview(juce::AudioBuffer<float>& buffer) noexcept
{
    if (!playing.load()) return;
    const juce::SpinLock::ScopedTryLockType lock(currentLock);
    if (!lock.isLocked() || current.getNumSamples() == 0) return;

    auto pos = playPos.load();
    const int n = buffer.getNumSamples();
    const int avail = (int) juce::jmin((juce::int64) n, (juce::int64) current.getNumSamples() - pos);
    if (avail <= 0) { playing = false; return; }

    const float g = gain.load();
    for (int c = 0; c < buffer.getNumChannels(); ++c)
        buffer.addFrom(c, 0, current, c % current.getNumChannels(), (int) pos, avail, g);
    playPos = pos + n;
}

void Engine::setPlaying(bool shouldPlay) noexcept
{
    if (shouldPlay)
        playPos = 0;
    playing = shouldPlay;
}

void Engine::exportCurrent(std::function<void(juce::File)> onDone)
{
    pool.addJob([this, onDone]
    {
        juce::AudioBuffer<float> toWrite;
        {
            const juce::SpinLock::ScopedLockType lock(currentLock);
            toWrite = current;
        }

        juce::String baseName;
        {
            const juce::ScopedLock l(metaLock);
            baseName = loadedFileName.isEmpty() ? juce::String("flip") : loadedFileName.upToLastOccurrenceOf(".", false, false);
        }

        auto folder = juce::File::getSpecialLocation(juce::File::userMusicDirectory)
                          .getChildFile("GHS").getChildFile("Studio").getChildFile("Flips");
        folder.createDirectory();
        auto file = folder.getChildFile(baseName + "-" + juce::String(juce::Time::getCurrentTime().toMilliseconds()) + ".wav");

        bool ok = false;
        if (toWrite.getNumSamples() > 0)
        {
            file.deleteFile();
            auto stream = std::make_unique<juce::FileOutputStream>(file);
            if (stream->openedOk())
            {
                juce::WavAudioFormat wav;
                // toWrite is a copy of `current`, which recomputeCurrentFromBase
                // already resampled to hostSampleRate for playback - the WAV
                // must declare that same rate, not the loaded file's own rate.
                std::unique_ptr<juce::AudioFormatWriter> writer(
                    wav.createWriterFor(stream.get(), hostSampleRate, (unsigned int) toWrite.getNumChannels(), 24, {}, 0));
                if (writer != nullptr)
                {
                    stream.release(); // writer owns it now
                    ok = writer->writeFromAudioSampleBuffer(toWrite, 0, toWrite.getNumSamples());
                }
            }
        }

        if (ok)
            folder.revealToUser();

        if (onDone)
            juce::MessageManager::callAsync([onDone, file, ok] { onDone(ok ? file : juce::File()); });
    });
}

void Engine::findChords(std::function<void(juce::var)> onDone)
{
    pool.addJob([this, onDone]
    {
        juce::var result;
        if (original.getNumSamples() > 0)
        {
            // Mix to mono at the file's own rate - no resampling needed for analysis.
            const int n = original.getNumSamples(), chans = original.getNumChannels();
            std::vector<float> mono((size_t) n, 0.0f);
            for (int ch = 0; ch < chans; ++ch)
            {
                const float* src = original.getReadPointer(ch);
                for (int i = 0; i < n; ++i)
                    mono[(size_t) i] += src[i] / (float) chans;
            }
            result = ChordDetect::toVar(ChordDetect::analyse(mono.data(), n, originalSampleRate.load()));
            const juce::ScopedLock l(metaLock);
            if (auto* o = result.getDynamicObject())
                o->setProperty("fileName", loadedFileName);
            lastChords = result;
        }
        if (onDone)
            juce::MessageManager::callAsync([onDone, result] { onDone(result); });
    });
}

juce::var Engine::getLiveState()
{
    auto* o = new juce::DynamicObject();
    {
        const juce::ScopedLock l(metaLock);
        o->setProperty("loadedFileName", loadedFileName);
        o->setProperty("profile", currentProfileId);
        o->setProperty("pitchSemitones", pitchSemitones);
        o->setProperty("filterType", filterType);
        o->setProperty("filterCutoffHz", filterCutoffHz);
        o->setProperty("trayCount", (int) tray.size());
        o->setProperty("historyCount", (int) history.size());
        o->setProperty("chords", lastChords);
        o->setProperty("beatLock", beatLock);
        o->setProperty("bpm", bpm);
        o->setProperty("detectedBpm", detected.bpm);
        o->setProperty("tempoFromName", detected.fromName);
        o->setProperty("tempoConfidence", detected.confidence);
        o->setProperty("stepsPerBeat", stepsPerBeat);
        const auto grid = BeatGrid::makeGrid(originalLength.load(), originalSampleRate.load(), bpm, firstBeatSeconds, stepsPerBeat);
        o->setProperty("bars", grid.valid() ? grid.numBars() : 0);
        juce::Array<juce::var> locked;
        for (int b : lockedBars) locked.add(b);
        o->setProperty("lockedBars", locked);
    }
    o->setProperty("playing", playing.load());

    const juce::SpinLock::ScopedTryLockType lock(currentLock);
    if (lock.isLocked() && current.getNumSamples() > 0 && hostSampleRate > 0)
    {
        // `current` is at the host's sample rate (recomputeCurrentFromBase
        // resamples it there for playback), not the loaded file's own rate.
        o->setProperty("lengthSeconds", (double) current.getNumSamples() / hostSampleRate);
        o->setProperty("positionSeconds", (double) playPos.load() / hostSampleRate);
    }
    return juce::var(o);
}

}
