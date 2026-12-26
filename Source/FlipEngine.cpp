#include "FlipEngine.h"
#include "CloudFile.h"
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

        // The stretcher stops a little short of the end, so give it some of the
        // start again to run into; otherwise a loop ends in a small gap.
        const int runOff = 4096;
        juce::AudioBuffer<float> padded(buf.getNumChannels(), originalLen + runOff);
        for (int c = 0; c < buf.getNumChannels(); ++c)
        {
            padded.copyFrom(c, 0, buf, c, 0, originalLen);
            padded.copyFrom(c, originalLen, buf, c, 0, runOff);
        }
        auto stretched = RiffHouse::timeStretch(padded, 1.0 / ratio);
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

static const Profile& profileFor(const juce::String& id)
{
    for (auto& p : profiles())
        if (p.id == id) return p;
    return profiles()[0];
}

Engine::Engine()
{
    formats.registerBasicFormats();
    keptMidi.ensureSize(4096);
    startTimer(250); // notices tempo changes, see timerCallback()
}

Engine::~Engine()
{
    stopTimer();
    pool.removeAllJobs(true, 5000);
}

void Engine::prepare(double sr) noexcept
{
    slices.prepare(sr);
    if (std::abs(hostSampleRate.exchange(sr) - sr) > 0.5 && originalLength.load() > 0)
        pool.addJob([this] { recomputeCurrentFromBase(); }); // `current` is at the old rate
}

bool Engine::readOriginal(const juce::File& file)
{
    if (CloudFile::isPlaceholder(file))
    {
        { const juce::ScopedLock l(metaLock); fetchingFile = file.getFileName(); }
        const bool here = CloudFile::fetch(file);
        { const juce::ScopedLock l(metaLock); fetchingFile.clear(); }
        if (! here) return false;
    }

    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
    if (reader == nullptr || reader->lengthInSamples <= 0) return false;

    const int len = (int) juce::jmin(reader->lengthInSamples, (juce::int64) (reader->sampleRate * 60 * 10));
    juce::AudioBuffer<float> buf((int) reader->numChannels, len);
    reader->read(&buf, 0, len, 0, true, true);

    original = std::move(buf);
    originalSampleRate.store(reader->sampleRate);
    originalLength.store(original.getNumSamples());
    pressCount = 0;

    const auto named = BeatGrid::tempoFromName(file.getFileNameWithoutExtension());
    auto tempo = BeatGrid::detect(original, reader->sampleRate, named);
    tempo.fromName = named > 0.0;

    {
        const juce::ScopedLock l(metaLock);
        loadedFileName = file.getFileName();
        loadedPath = file.getFullPathName();
        missingFile.clear();
        history.clear();
        recipe.clear();
        lastChords = juce::var(); // belonged to the previous file
        detected = tempo;
        bpm = tempo.bpm;
        firstBeatSeconds = tempo.firstBeatSeconds;
        lockedBars.clear();
    }
    currentBase = original;
    return true;
}

void Engine::loadFile(const juce::File& file, std::function<void(bool, double)> onDone)
{
    pool.addJob([this, file, onDone]
    {
        const bool ok = readOriginal(file);
        const double lengthSeconds = ok ? original.getNumSamples() / originalSampleRate.load() : 0.0;
        if (ok)
        {
            { const juce::ScopedLock l(metaLock); pendingState = {}; }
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

BeatGrid::Grid Engine::gridFor(const Op& op) const
{
    return op.beatLock ? BeatGrid::makeGrid(original.getNumSamples(), originalSampleRate.load(), op.bpm, op.firstBeat, op.stepsPerBeat)
                       : BeatGrid::Grid();
}

namespace
{
    juce::AudioBuffer<float> wholeBarsOf(const juce::AudioBuffer<float>& original, const BeatGrid::Grid& grid)
    {
        juce::AudioBuffer<float> out(original.getNumChannels(), grid.length());
        out.clear();
        const int start = juce::roundToInt(grid.firstStep);
        const int n = juce::jmin(grid.length(), original.getNumSamples() - start);
        for (int c = 0; c < out.getNumChannels(); ++c)
            out.copyFrom(c, 0, original, c, start, n);
        return out;
    }
}

juce::AudioBuffer<float> Engine::buildNext(const Op& op, const juce::AudioBuffer<float>& previous) const
{
    const auto& profile = profileFor(op.profile);
    const auto grid = gridFor(op);
    if (! grid.valid())
        return buildFlip(profile, op.seed);

    // Before the first flip (or after a free-time one) there is nothing on this
    // grid to keep, so a locked bar means "keep that bar of the original".
    juce::AudioBuffer<float> asLoaded;
    const bool usePrevious = previous.getNumSamples() == grid.length();
    if (! op.lockedBars.empty() && ! usePrevious)
        asLoaded = wholeBarsOf(original, grid);
    return BeatGrid::build(original, grid, BeatGrid::styleFor(profile.id), originalSampleRate.load(),
                           op.seed, usePrevious ? &previous : &asLoaded, op.lockedBars);
}

Engine::Op Engine::makeOp(int type, const juce::String& profileId)
{
    const juce::ScopedLock l(metaLock);
    Op op;
    // Reversing doesn't re-cut anything, so it stays on whatever grid the result has.
    if (type == Op::reverse && ! recipe.empty()) op = recipe.back();
    else
    {
        op.beatLock = beatLock;
        op.bpm = bpm;
        op.firstBeat = firstBeatSeconds;
        op.stepsPerBeat = stepsPerBeat;
        op.lockedBars = lockedBars;
    }
    op.type = type;
    op.profile = profileId;
    if (type != Op::reverse) op.seed = ++pressCount;
    return op;
}

void Engine::apply(const Op& op, juce::AudioBuffer<float>& base) const
{
    if (op.type == Op::flip)
    {
        base = buildNext(op, base);
        return;
    }

    if (op.type == Op::reverse)
    {
        for (int c = 0; c < base.getNumChannels(); ++c)
        {
            auto* d = base.getWritePointer(c);
            std::reverse(d, d + base.getNumSamples());
        }
        return;
    }

    // Turn: keep the first part, take a fresh second part.
    const int n = base.getNumSamples();
    // On the grid: half the bars / the last beat / the last bar. Free time has
    // no bars to go by, so those are approximated as fractions of the length.
    const auto grid = gridFor(op);
    const bool onGrid = grid.valid() && grid.length() == n;
    const int splitSample = onGrid
        ? grid.outPos(op.point == "half" ? (grid.numBars() > 1 ? grid.numBars() / 2 * grid.stepsPerBar() : grid.numSteps / 2)
                      : op.point == "end" ? grid.numSteps - grid.stepsPerBeat
                                          : juce::jmax(0, grid.numSteps - grid.stepsPerBar()))
        : op.point == "half" ? n / 2
        : op.point == "end" ? (int) (n * 0.9)
                            : (int) (n * 0.875); // lastBar (approx)

    // On the grid the new take is the same length and already lines up, so its
    // own second part is used; in free time any stretch will do.
    const auto tail = onGrid ? buildNext(op, base) : buildFlip(profileFor(op.profile), op.seed);
    const int tailStart = onGrid ? splitSample : 0;
    const int tailLen = juce::jmax(0, juce::jmin(tail.getNumSamples() - tailStart, n - splitSample));

    juce::AudioBuffer<float> out(base.getNumChannels(), splitSample + tailLen);
    for (int c = 0; c < out.getNumChannels(); ++c)
    {
        out.copyFrom(c, 0, base, c, 0, splitSample);
        if (tailLen > 0)
            out.copyFrom(c, splitSample, tail, c, tailStart, tailLen);
    }
    if (! onGrid)
        addFade(out, (int) (0.003 * originalSampleRate.load()));
    base = std::move(out);
}

void Engine::perform(Op op)
{
    if (original.getNumSamples() == 0) return;
    if (op.type == Op::turn && currentBase.getNumSamples() == original.getNumSamples() && gridFor(op).valid())
        op.type = Op::flip; // nothing flipped yet, so there is no first part to keep

    pushBaseToHistory();
    apply(op, currentBase);
    {
        const juce::ScopedLock l(metaLock);
        // A fresh flip that keeps nothing owes nothing to the steps before it.
        if (op.type == Op::flip && op.lockedBars.empty()) recipe.clear();
        recipe.push_back(op);
        currentProfileId = op.profile;
    }
    recomputeCurrentFromBase();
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
    history.push_back({ currentBase, recipe, pitchSemitones, filterType, filterCutoffHz });
    if (history.size() > 8)
        history.erase(history.begin());
}

void Engine::recomputeCurrentFromBase()
{
    if (original.getNumSamples() == 0) return;

    Op last;
    bool flipped, follow;
    {
        const juce::ScopedLock l(metaLock);
        flipped = ! recipe.empty();
        follow = followSong;
        if (flipped) last = recipe.back();
        else { last.beatLock = beatLock; last.bpm = bpm; last.firstBeat = firstBeatSeconds; last.stepsPerBeat = stepsPerBeat; }
    }
    const auto grid = gridFor(last);

    // Not flipped yet: play the file's whole bars, so it loops and its slices line up.
    juce::AudioBuffer<float> rendered = ! flipped && grid.valid() ? wholeBarsOf(original, grid) : currentBase;
    applyFilterAndPitch(rendered);

    const bool onGrid = grid.valid() && rendered.getNumSamples() == grid.length();
    double beats = onGrid ? (double) grid.numSteps / grid.stepsPerBeat : 0.0;
    const double song = hostBpm.load();
    renderedForBpm = follow ? song : 0.0;
    if (follow && onGrid && song > 0.0)
    {
        int doublings = 0;
        const double rate = BeatGrid::foldedRate(last.bpm, song, doublings);
        rendered = BeatGrid::retime(rendered, juce::jmax(1, grid.numSteps / grid.stepsPerBeat), rate);
        beats *= std::pow(2.0, doublings); // a 70 loop fills twice as many beats of a 140 song
    }

    // `rendered` is still at the loaded file's own sample rate; playback copies
    // samples 1:1 into the host's buffer, so resample to the host rate here -
    // same fix RiffHouse::Engine::installBacking already applies to its own
    // backing-track buffer for the same reason.
    const double fileRate = originalSampleRate.load(), hostRate = hostSampleRate.load();
    if (rendered.getNumSamples() > 0 && std::abs(fileRate - hostRate) > 0.5)
    {
        const double ratio = fileRate / hostRate;
        const int outLen = juce::jmax(1, juce::roundToInt(rendered.getNumSamples() / ratio));
        juce::AudioBuffer<float> resampled(rendered.getNumChannels(), outLen);
        for (int c = 0; c < rendered.getNumChannels(); ++c)
        {
            juce::LagrangeInterpolator li;
            li.process(ratio, rendered.getReadPointer(c), resampled.getWritePointer(c), outLen, rendered.getNumSamples(), 0);
        }
        rendered = std::move(resampled);
    }

    const juce::SpinLock::ScopedLockType lock(currentLock);
    std::swap(current, rendered); // the old audio is freed after the lock is let go
    currentBeats = beats;
    currentSlices = onGrid ? grid.numSteps : 16;
    renderedToSong = follow && song > 0.0;
    ++currentGeneration;
    playPos = 0;
}

void Engine::flip(const juce::String& profileId, std::function<void()> onDone)
{
    pool.addJob([this, profileId, onDone]
    {
        if (original.getNumSamples() > 0)
            perform(makeOp(Op::flip, profileFor(profileId).id));
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::turn(const juce::String& rerollPoint, std::function<void()> onDone)
{
    pool.addJob([this, rerollPoint, onDone]
    {
        if (original.getNumSamples() > 0)
        {
            juce::String profileId;
            { const juce::ScopedLock l(metaLock); profileId = currentProfileId; }
            auto op = makeOp(Op::turn, profileId);
            op.point = rerollPoint;
            perform(op);
        }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::reverse(std::function<void()> onDone)
{
    pool.addJob([this, onDone]
    {
        if (original.getNumSamples() > 0)
        {
            juce::String profileId;
            { const juce::ScopedLock l(metaLock); profileId = currentProfileId; }
            perform(makeOp(Op::reverse, profileId));
        }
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
        bool has = false;
        {
            const juce::ScopedLock l(metaLock);
            if (! history.empty())
            {
                // Only the flip goes back; pitch and filter stay where you set them.
                currentBase = std::move(history.back().base);
                recipe = std::move(history.back().recipe);
                history.pop_back();
                has = true;
            }
        }
        if (has) recomputeCurrentFromBase();
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::setFollowSong(bool shouldFollow, std::function<void()> onDone)
{
    pool.addJob([this, shouldFollow, onDone]
    {
        { const juce::ScopedLock l(metaLock); followSong = shouldFollow; }
        recomputeCurrentFromBase();
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::timerCallback()
{
    // Re-stretching takes a moment, so wait until the tempo has held still for a tick.
    const double now = hostBpm.load();
    if (now <= 0.0) return;
    if (std::abs(now - timerBpm) > 0.005) { timerBpm = now; tempoHandled = false; return; }
    if (tempoHandled) return;
    tempoHandled = true;
    pool.addJob([this]
    {
        bool follow;
        { const juce::ScopedLock l(metaLock); follow = followSong; }
        if (follow && std::abs(hostBpm.load() - renderedForBpm) > 0.005)
            recomputeCurrentFromBase();
    });
}

void Engine::setBeatLock(bool shouldLock, std::function<void()> onDone)
{
    pool.addJob([this, shouldLock, onDone]
    {
        { const juce::ScopedLock l(metaLock); beatLock = shouldLock; }
        if (recipe.empty()) recomputeCurrentFromBase(); // not flipped yet: the loop you hear is cut by this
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
        if (recipe.empty()) recomputeCurrentFromBase(); // not flipped yet: the loop you hear is cut by this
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
        if (recipe.empty()) recomputeCurrentFromBase(); // not flipped yet: the loop you hear is cut by this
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
        if (currentBase.getNumSamples() == 0) return;
        const juce::ScopedLock l(metaLock);
        if (tray.size() >= 8)
            tray.erase(tray.begin());
        tray.push_back({ currentBase, recipe, pitchSemitones, filterType, filterCutoffHz });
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
        Snapshot picked;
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
            {
                const juce::ScopedLock l(metaLock);
                currentBase = std::move(picked.base);
                recipe = std::move(picked.recipe);
                pitchSemitones = picked.pitch;
                filterType = picked.filterType;
                filterCutoffHz = picked.filterCutoff;
                if (! recipe.empty()) currentProfileId = recipe.back().profile;
            }
            recomputeCurrentFromBase();
        }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

void Engine::setTransport(bool isPlaying, double songBpm, double ppq) noexcept
{
    hostPlaying = isPlaying;
    hostPpq = ppq;
    if (songBpm > 0.0) hostBpm = songBpm;
}

void Engine::processSlices(juce::MidiBuffer& midi, juce::AudioBuffer<float>& buffer) noexcept
{
    const juce::SpinLock::ScopedTryLockType lock(currentLock);
    const bool ready = lock.isLocked() && current.getNumSamples() > 0;
    if (ready)
        slices.process(midi, buffer, current, currentSlices, currentGeneration, gain.load());

    if (! ready || ! slices.isEnabled() || midi.isEmpty()) return;
    keptMidi.clear();
    for (const auto meta : midi)
        if (! slices.takes(meta.getMessage(), currentSlices))
            keptMidi.addEvent(meta.getMessage(), meta.samplePosition);
    midi.swapWith(keptMidi);
}

void Engine::renderPreview(juce::AudioBuffer<float>& buffer) noexcept
{
    if (!playing.load()) return;
    const juce::SpinLock::ScopedTryLockType lock(currentLock);
    if (!lock.isLocked() || current.getNumSamples() == 0) return;

    const int n = buffer.getNumSamples(), length = current.getNumSamples();
    if (n <= 0) return; // a host may render an empty block; that is not the end of the sample
    const float g = gain.load();
    const auto add = [&](int at, juce::int64 from, int count)
    {
        for (int c = 0; c < buffer.getNumChannels(); ++c)
            buffer.addFrom(c, at, current, c % current.getNumChannels(), (int) from, count, g);
    };

    // In time with the song: the song's position says where in the loop we are.
    if (hostPlaying && currentBeats > 0.0 && renderedToSong)
    {
        double p = std::fmod(hostPpq, currentBeats) / currentBeats;
        if (p < 0.0) p += 1.0; // count-in / pre-roll
        const auto expected = juce::jlimit((juce::int64) 0, (juce::int64) length - 1, (juce::int64) (p * length + 0.5));
        auto pos = playPos.load();
        auto drift = std::abs(expected - pos);
        drift = juce::jmin(drift, (juce::int64) length - drift);
        if (! ranWithSong.exchange(true) || drift > 32 || pos >= length) pos = expected; // started, looped or jumped
        for (int done = 0; done < n;)
        {
            const int count = (int) juce::jmin((juce::int64) (n - done), length - pos);
            add(done, pos, count);
            done += count;
            pos = (pos + count) % length;
        }
        playPos = pos;
        return;
    }

    // The song stopped: go quiet with it, and come back in when it starts again.
    if (ranWithSong.load()) return;

    const auto pos = playPos.load();
    const int avail = (int) juce::jmin((juce::int64) n, (juce::int64) length - pos);
    if (avail <= 0) { playing = false; return; }
    add(0, pos, avail);
    playPos = pos + n;
}

void Engine::setPlaying(bool shouldPlay) noexcept
{
    if (shouldPlay)
        playPos = 0;
    ranWithSong = false;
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
                    wav.createWriterFor(stream.get(), hostSampleRate.load(), (unsigned int) toWrite.getNumChannels(), 24, {}, 0));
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
        o->setProperty("followSong", followSong);
        o->setProperty("missingFile", missingFile);
        o->setProperty("fetchingFile", fetchingFile);
    }
    o->setProperty("playing", playing.load());
    o->setProperty("songBpm", hostBpm.load());
    o->setProperty("sliceKeys", slices.isEnabled());
    o->setProperty("sliceMap", slices.getMap() == SlicePlayer::order ? "order" : "keys");
    o->setProperty("sliceHold", slices.getHoldToPlay());
    o->setProperty("lastSlice", slices.getLastSlice());

    const juce::SpinLock::ScopedTryLockType lock(currentLock);
    if (lock.isLocked() && current.getNumSamples() > 0 && hostSampleRate.load() > 0)
    {
        // `current` is at the host's sample rate (recomputeCurrentFromBase
        // resamples it there for playback), not the loaded file's own rate.
        o->setProperty("lengthSeconds", (double) current.getNumSamples() / hostSampleRate.load());
        o->setProperty("slices", currentSlices);
        o->setProperty("positionSeconds", (double) playPos.load() / hostSampleRate.load());
    }
    return juce::var(o);
}

juce::ValueTree Engine::recipeToTree(const juce::Identifier& name, const Recipe& ops)
{
    juce::ValueTree t(name);
    for (const auto& op : ops)
    {
        juce::ValueTree o("Op");
        o.setProperty("type", op.type, nullptr);
        o.setProperty("profile", op.profile, nullptr);
        if (op.point.isNotEmpty()) o.setProperty("point", op.point, nullptr);
        o.setProperty("seed", op.seed, nullptr);
        o.setProperty("beatLock", op.beatLock, nullptr);
        o.setProperty("bpm", op.bpm, nullptr);
        o.setProperty("firstBeat", op.firstBeat, nullptr);
        o.setProperty("stepsPerBeat", op.stepsPerBeat, nullptr);
        juce::StringArray bars;
        for (int b : op.lockedBars) bars.add(juce::String(b));
        if (! bars.isEmpty()) o.setProperty("lockedBars", bars.joinIntoString(","), nullptr);
        t.appendChild(o, nullptr);
    }
    return t;
}

namespace
{
    std::vector<int> barsFrom(const juce::String& s)
    {
        std::vector<int> v;
        for (const auto& b : juce::StringArray::fromTokens(s, ",", {}))
            if (b.isNotEmpty()) v.push_back(b.getIntValue());
        return v;
    }
}

Engine::Recipe Engine::recipeFromTree(const juce::ValueTree& t)
{
    Recipe ops;
    for (const auto& o : t)
    {
        if (! o.hasType("Op") || ops.size() >= 1000) continue;
        Op op;
        op.type = juce::jlimit(0, 2, (int) o.getProperty("type", 0));
        op.profile = profileFor(o.getProperty("profile", "bounce").toString()).id;
        op.point = o.getProperty("point", "").toString();
        op.seed = (juce::int64) o.getProperty("seed", 1);
        op.beatLock = o.getProperty("beatLock", true);
        op.bpm = o.getProperty("bpm", 0.0);
        op.firstBeat = o.getProperty("firstBeat", 0.0);
        op.stepsPerBeat = o.getProperty("stepsPerBeat", 2);
        op.lockedBars = barsFrom(o.getProperty("lockedBars", "").toString());
        ops.push_back(op);
    }
    return ops;
}

juce::ValueTree Engine::toState() const
{
    const juce::ScopedLock l(metaLock);
    juce::ValueTree t = pendingState.isValid() ? pendingState.createCopy() : juce::ValueTree("FlipState");
    // Player settings are live even while the file itself couldn't be found.
    t.setProperty("sliceKeys", slices.isEnabled(), nullptr);
    t.setProperty("sliceMap", slices.getMap(), nullptr);
    t.setProperty("sliceHold", slices.getHoldToPlay(), nullptr);
    t.setProperty("followSong", followSong, nullptr);
    t.setProperty("beatLock", beatLock, nullptr);
    t.setProperty("stepsPerBeat", stepsPerBeat, nullptr);
    if (pendingState.isValid() || loadedPath.isEmpty()) return t;

    t.setProperty("file", loadedPath, nullptr);
    t.setProperty("bpm", bpm, nullptr);
    t.setProperty("firstBeat", firstBeatSeconds, nullptr);
    t.setProperty("presses", pressCount, nullptr);
    t.setProperty("profile", currentProfileId, nullptr);
    t.setProperty("pitch", pitchSemitones, nullptr);
    t.setProperty("filter", filterType, nullptr);
    t.setProperty("cutoff", filterCutoffHz, nullptr);
    juce::StringArray bars;
    for (int b : lockedBars) bars.add(juce::String(b));
    t.setProperty("lockedBars", bars.joinIntoString(","), nullptr);
    t.appendChild(recipeToTree("Recipe", recipe), nullptr);
    for (const auto& s : tray)
    {
        auto h = recipeToTree("Heart", s.recipe);
        h.setProperty("pitch", s.pitch, nullptr);
        h.setProperty("filter", s.filterType, nullptr);
        h.setProperty("cutoff", s.filterCutoff, nullptr);
        t.appendChild(h, nullptr);
    }
    return t;
}

void Engine::fromState(const juce::ValueTree& state, std::function<void()> onDone)
{
    if (! state.isValid()) { if (onDone) onDone(); return; }
    const auto t = state.createCopy();
    slices.setEnabled(t.getProperty("sliceKeys", false));
    slices.setMap(t.getProperty("sliceMap", 0));
    slices.setHoldToPlay(t.getProperty("sliceHold", false));
    const auto path = t.getProperty("file", "").toString();
    {
        const juce::ScopedLock l(metaLock);
        followSong = t.getProperty("followSong", true);
        beatLock = t.getProperty("beatLock", true);
        stepsPerBeat = juce::jlimit(1, 4, (int) t.getProperty("stepsPerBeat", 2));
        // Until it is restored, this is still what the song should save.
        pendingState = path.isNotEmpty() ? t : juce::ValueTree();
    }
    if (path.isEmpty()) { if (onDone) onDone(); return; }

    pool.addJob([this, t, path, onDone]
    {
        const bool ok = juce::File::isAbsolutePath(path) && readOriginal(juce::File(path));
        if (! ok)
        {
            const juce::ScopedLock l(metaLock);
            missingFile = path.replaceCharacter('\\', '/').fromLastOccurrenceOf("/", false, false);
        }
        else
        {
            const auto rebuild = [this](const Recipe& ops)
            {
                juce::AudioBuffer<float> base = original;
                for (const auto& op : ops) apply(op, base);
                return base;
            };
            const auto ops = recipeFromTree(t.getChildWithName("Recipe"));
            auto base = rebuild(ops);
            std::vector<Snapshot> hearts;
            for (const auto& h : t)
                if (h.hasType("Heart") && hearts.size() < 8)
                {
                    const auto r = recipeFromTree(h);
                    hearts.push_back({ rebuild(r), r, (float) h.getProperty("pitch", 0.0f),
                                       h.getProperty("filter", "none").toString(), (float) h.getProperty("cutoff", 2000.0f) });
                }
            {
                const juce::ScopedLock l(metaLock);
                currentBase = std::move(base);
                recipe = ops;
                tray = std::move(hearts);
                bpm = t.getProperty("bpm", bpm);
                firstBeatSeconds = t.getProperty("firstBeat", firstBeatSeconds);
                pressCount = t.getProperty("presses", 0);
                currentProfileId = profileFor(t.getProperty("profile", "bounce").toString()).id;
                pitchSemitones = juce::jlimit(-7.0f, 7.0f, (float) t.getProperty("pitch", 0.0f));
                filterType = t.getProperty("filter", "none").toString();
                filterCutoffHz = t.getProperty("cutoff", 2000.0f);
                lockedBars = barsFrom(t.getProperty("lockedBars", "").toString());
                pendingState = {};
            }
            recomputeCurrentFromBase();
        }
        if (onDone) juce::MessageManager::callAsync(onDone);
    });
}

}
