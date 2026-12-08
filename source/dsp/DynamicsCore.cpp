#include "DynamicsCore.h"

#include <algorithm>
#include <cmath>

namespace tl::dsp
{
namespace
{
constexpr int kZeroRunCap = 1 << 20;

bool isMidSideMode (StereoMode m) noexcept
{
    return m == StereoMode::Mid || m == StereoMode::Side || m == StereoMode::MidSide;
}
} // namespace

DynamicsCore::DynamicsCore() noexcept
{
    for (auto& b : bands)
    {
        b.edges.prepare (fs);
        b.detEdges.prepare (fs);
        b.activity.prepare (fs);
        b.makeup.prepare (fs);
        b.mix.prepare (fs);
        b.sourceMix.prepare (fs, kSourceFadeSeconds);
        b.colour.prepare (fs);
        for (int c = 0; c < kMaxChannels; ++c) { b.fet[c].prepare (fs); b.opto[c].prepare (fs); }
    }
}

void DynamicsCore::prepare (double sampleRate) noexcept
{
    fs = sampleRate > 0.0 ? sampleRate : 48000.0;

    for (auto& b : bands)
    {
        b.edges.prepare (fs);
        b.detEdges.prepare (fs);
        b.activity.prepare (fs);
        b.makeup.prepare (fs);
        b.mix.prepare (fs);
        b.sourceMix.prepare (fs, kSourceFadeSeconds);
        b.colour.prepare (fs);
        for (int c = 0; c < kMaxChannels; ++c) { b.fet[c].prepare (fs); b.opto[c].prepare (fs); }
        b.attackMs = b.releaseMs = b.rmsMs = b.effectiveReleaseMs = -1.0f;   // force time-constant recomputation
        b.onsetFastA = onePoleCoefficient (kTransientFastSeconds, fs);
        b.onsetSlowB = 1.0 - onePoleCoefficient (kTransientSlowSeconds, fs);
        b.coeffLo = b.coeffHi = -1.0f;
        b.detLo = b.detHi = -1.0f;
    }
}

void DynamicsCore::reset() noexcept
{
    neutral = false;

    for (auto& b : bands)
    {
        resetBandState (b);
        b.active = false;
        b.used = false;
        b.started = false;
        b.midSide = false;
        b.zeroRun = 0;
        b.activity.setValue (0.0f);
        b.activity.setTarget (false);
    }
}

void DynamicsCore::resetBandState (Band& b) noexcept
{
    for (int c = 0; c < kMaxChannels; ++c)
    {
        b.smoother[c].reset();
        b.detState[c].reset();
        b.slowAmount[c] = 0.0;
        b.onsetFast[c] = b.onsetSlow[c] = 0.0;
        b.fet[c].reset();
        b.opto[c].reset();
        b.carryDb[c] = b.carryStep[c] = 0.0;
    }
    b.carryLeft = 0;
}

float DynamicsCore::carryGain (const Band& b, int c) noexcept
{
    return (float) std::pow (10.0, b.carryDb[c] / 20.0);
}

void DynamicsCore::advanceCarry (Band& b) noexcept
{
    if (--b.carryLeft > 0)
        for (int c = 0; c < kMaxChannels; ++c) b.carryDb[c] -= b.carryStep[c];
    else
        for (int c = 0; c < kMaxChannels; ++c) b.carryDb[c] = b.carryStep[c] = 0.0;
}

bool DynamicsCore::stateIsFinite (int band) const noexcept
{
    const auto& b = bands[band];
    for (int c = 0; c < kMaxChannels; ++c)
        if (! b.smoother[c].isFinite() || ! b.detState[c].isFinite()
            || ! std::isfinite (b.slowAmount[c]) || ! std::isfinite (b.onsetFast[c]) || ! std::isfinite (b.onsetSlow[c])
            || ! b.fet[c].isFinite() || ! b.opto[c].isFinite())
            return false;
    return true;
}

void DynamicsCore::resetAfterFault (int band) noexcept
{
    auto& b = bands[band];
    resetBandState (b);
    b.activity.setValue (0.0f);
    b.zeroRun = 0;
}

void DynamicsCore::retire (int band) noexcept
{
    auto& b = bands[band];
    resetBandState (b);
    b.active = false;
}

void DynamicsCore::updateCoefficients (Band& b, bool force) noexcept
{
    b.edges.clampedLog2 (b.coeffLo, b.coeffHi);

    float lo = 0.0f, hi = 0.0f;
    b.detEdges.clampedLog2 (lo, hi);

    // Identical inputs give identical coefficients, so skipping is exact (saves tan/exp2).
    if (! force && sameBits (lo, b.detLo) && sameBits (hi, b.detHi))
        return;

    b.detLo = lo;
    b.detHi = hi;

    const double wl = std::tan (kPi * std::exp2 ((double) lo) / fs);
    const double wh = std::tan (kPi * std::exp2 ((double) hi) / fs);

    b.hp = SvfCoeffs::make (wl, kButterworthR);
    b.lp = SvfCoeffs::make (wh, kButterworthR);
}

void DynamicsCore::updateActivityTarget (Band& b) noexcept
{
    // A stereo-mode change is made while the band is faded out (its lanes change meaning).
    b.activity.setTarget (! neutral && b.engaged && b.stereo == b.pendingStereo);
}

void DynamicsCore::applySettings() noexcept
{
    for (int i = 0; i < kMaxBands; ++i)
    {
        auto& b = bands[i];
        // What a Precision band was running with until now (a model switch below continues from it).
        const float wasAdaptive = b.adaptive;
        const bool wasUp = b.expandUp;
        // The settings the band runs with: unchanged for Precision, forced values for the models.
        const auto p = effectiveBandSettings (settings.bands[(size_t) i]);
        b.used = ((settings.usedMask >> i) & 1u) != 0u;

        // The filter follows Width; the detector (below) listens to the edges as set.
        const auto fe = widenedEdges (p.fLoHz, p.fHiHz, p.widthPercent);
        b.edges.setTargetsHz (fe.loHz, fe.hiHz);

        // Detector range: the band's own, another slot's nominal range, or a custom one.
        float detLoHz = p.fLoHz, detHiHz = p.fHiHz;
        if (p.rangeMode == DetectorRange::Band && p.rangeRefSlot >= 1 && p.rangeRefSlot <= kMaxBands)
        {
            detLoHz = settings.bands[(size_t) p.rangeRefSlot - 1].fLoHz;
            detHiHz = settings.bands[(size_t) p.rangeRefSlot - 1].fHiHz;
        }
        else if (p.rangeMode == DetectorRange::Custom)
        {
            detLoHz = p.scLoHz;
            detHiHz = p.scHiHz;
        }
        b.detEdges.setTargetsHz (detLoHz, detHiHz);

        b.sourceMix.setTarget (p.source == DetectorSource::External ? 1.0f : 0.0f);
        b.detChannels = p.detChannels;
        b.pendingStereo = p.stereoMode;

        b.computer.set (p.thresholdDb, p.ratio, p.kneeDb, p.rangeDb);
        b.detector.mode = p.detectorMode;
        b.detector.blend = std::clamp (p.detectorBlend, 0.0f, 1.0f);
        b.detector.setKneeStart (b.computer.kneeStartDb());
        b.link = std::clamp (p.linkPercent * 0.01f, 0.0f, 1.0f);
        b.makeup.setTargetDb (std::clamp (p.makeupDb, -48.0f, 48.0f));
        b.mix.setTarget (std::clamp (p.mixPercent * 0.01f, 0.0f, 1.0f));

        b.adaptive = std::clamp (p.adaptiveReleasePercent * 0.01f, 0.0f, 1.0f);
        b.transient = std::clamp (p.transientPercent * 0.01f, 0.0f, 1.0f);
        b.expandUp = p.expandUp;

        // Release after the frequency-dependent scaling (exactly p.releaseMs at 0 %).
        const float release = frequencyScaledReleaseMs (p.releaseMs, p.fLoHz, p.fHiHz, p.freqReleasePercent);

        if (! sameBits (p.attackMs, b.attackMs) || ! sameBits (release, b.effectiveReleaseMs))
        {
            b.attackMs = p.attackMs;
            b.releaseMs = p.releaseMs;
            b.effectiveReleaseMs = release;
            for (auto& sm : b.smoother) sm.setTimes (p.attackMs, release, fs);
            const double slowSeconds = std::max (kAdaptiveSlowFactor * (double) release * 1.0e-3, kAdaptiveSlowMinSeconds);
            b.slowB = 1.0 - onePoleCoefficient (slowSeconds, fs);
            b.slowChargeB = 1.0 - onePoleCoefficient (kAdaptiveChargeFactor * slowSeconds, fs);
        }

        if (! sameBits (p.rmsTimeMs, b.rmsMs))
        {
            b.rmsMs = p.rmsTimeMs;
            b.detector.setRmsTime (p.rmsTimeMs, fs);
        }

        for (int c = 0; c < kMaxChannels; ++c)
        {
            b.fet[c].setParameters (p.fetRatioIndex, (double) p.fetAttackUs, (double) p.fetReleaseMs,
                                    (double) p.thresholdDb, (double) p.rangeDb);
            b.opto[c].setParameters (p.optoLimit, (double) p.thresholdDb, (double) p.rangeDb);
        }

        // Model colour: the amount for the model in effect; a different curve fades out first.
        const bool colourModelMatches = p.model != BandModel::Precision && b.colourModel == p.model;
        b.colour.setTarget (colourModelMatches ? std::clamp (p.modelColourPercent * 0.01f, 0.0f, 1.0f) : 0.0f);

        if (b.used && ! b.active)
        {
            // Becoming used from the skipped state: fresh states (the engine clears its own via
            // consumeStarted()), edges and ramps start at their targets, activity ramps in from 0.
            // Coefficients are valid immediately (then grid updates).
            resetBandState (b);
            b.edges.snapToTargets();
            b.detEdges.snapToTargets();
            b.makeup.snap();
            b.mix.snap();
            b.sourceMix.snap();
            b.model = p.model;
            b.colourModel = p.model;
            b.colour.setTarget (p.model != BandModel::Precision ? std::clamp (p.modelColourPercent * 0.01f, 0.0f, 1.0f) : 0.0f);
            b.colour.snap();
            b.colourZeroRun = p.model != BandModel::Precision ? 0 : kZeroRunCap;   // Precision: never active
            b.stereo = b.pendingStereo;
            updateCoefficients (b, true);
            b.activity.setValue (0.0f);
            b.zeroRun = 0;
            b.active = true;
            b.started = true;
        }

        if (b.active && p.model != b.model)
            switchModel (b, p.model, wasAdaptive, wasUp);

        b.engaged = b.used && ! p.bypass && ! settings.bypassAll;
        updateActivityTarget (b);
    }
}

double DynamicsCore::modelReductionDb (int band, int lane) const noexcept
{
    const auto& b = bands[band];
    switch (b.model)
    {
        case BandModel::FetClassic:  return b.fet[lane].reductionDb();
        case BandModel::OptoLeveler: return b.opto[lane].reductionDb();
        case BandModel::Precision:
        default:                     return (double) b.smoother[lane].amountDb();
    }
}

void DynamicsCore::switchModel (Band& b, BandModel to, float wasAdaptive, bool wasUp) noexcept
{
    // The new model continues from the reduction each lane has reached, so the gain is continuous.
    // Where it cannot (a Precision band set to Direction Up boosts; models only cut), the gain
    // difference is carried on the wet gain and faded out (SPEC 9.2).
    bool carry = false;
    for (int c = 0; c < kMaxChannels; ++c)
    {
        // From Precision: the reduction it last applied, which includes the adaptive-release floor.
        // A Direction Up band was boosting, which no model can continue: the new model starts
        // neutral and the boost is carried (below).
        const double precisionAmount = std::max ((double) b.smoother[c].amountDb(), (double) wasAdaptive * b.slowAmount[c]);
        const double amount = std::max (0.0, b.model == BandModel::Precision
                                                 ? (wasUp ? 0.0 : precisionAmount)
                                                 : (b.model == BandModel::FetClassic ? b.fet[c].reductionDb() : b.opto[c].reductionDb()));
        // Compression gain in dB before the switch (makeup and mix are not affected by it).
        const double before = b.model == BandModel::Precision ? (wasUp ? precisionAmount : -precisionAmount) : -amount;
        b.fet[c].reset();
        b.opto[c].reset();
        switch (to)
        {
            case BandModel::FetClassic:  b.fet[c].prime (amount);  b.fet[c].continueRangeFrom (amount);  break;
            case BandModel::OptoLeveler: b.opto[c].prime (amount); b.opto[c].continueRangeFrom (amount); break;
            case BandModel::Precision:
            default:
                b.smoother[c].prime (b.expandUp ? 0.0f : (float) amount);   // into Up: start neutral, cut carried
                b.slowAmount[c] = 0.0;           // the adaptive floor builds up again from here
                break;
        }

        const double after = (to == BandModel::Precision && b.expandUp) ? 0.0 : -amount;
        b.carryDb[c] += before - after;     // adds to a carry still running from an earlier switch
        carry = carry || std::abs (b.carryDb[c]) > 1.0e-9;
    }
    if (carry)
    {
        b.carryLeft = std::max (1, (int) std::lround (kDirectionCarrySeconds * fs));
        for (int c = 0; c < kMaxChannels; ++c) b.carryStep[c] = b.carryDb[c] / b.carryLeft;
    }
    else
    {
        for (int c = 0; c < kMaxChannels; ++c) b.carryDb[c] = b.carryStep[c] = 0.0;
        b.carryLeft = 0;
    }
    b.model = to;
}

void DynamicsCore::setModelDiagnostics (const ModelDiagnostics& d) noexcept
{
    for (auto& b : bands)
        for (int c = 0; c < kMaxChannels; ++c)
        {
            b.fet[c].diag = d;
            b.opto[c].diag = d;
        }
}

void DynamicsCore::setActivityTargets (bool shouldBeNeutral) noexcept
{
    neutral = shouldBeNeutral;
    for (auto& b : bands)
        updateActivityTarget (b);
}

void DynamicsCore::buildDetectorInput (Band& b, const float* const* mainIn, int nCh,
                                       const float* const* scIn, int nSc, int n,
                                       const float*& lane0, const float*& lane1) noexcept
{
    const float* m0 = mainIn[0];
    const float* m1 = mainIn[nCh > 1 ? 1 : 0];
    const bool fading = b.sourceMix.isRamping();
    const bool mainOnly = ! fading && isExactlyZero (b.sourceMix.value());

    // Fast path (the default): main input, per-channel detection, left/right lanes.
    if (mainOnly && b.detChannels == DetectorChannels::PerChannel && ! b.midSide)
    {
        lane0 = m0;
        lane1 = m1;
        return;
    }

    // Source lanes s0/s1: main, external sidechain (mono is duplicated, absent is silence) or
    // their crossfade while the source is being switched.
    const float* e0 = nSc > 0 ? scIn[0] : nullptr;
    const float* e1 = nSc > 0 ? scIn[nSc > 1 ? 1 : 0] : nullptr;

    if (fading)
        for (int j = 0; j < n; ++j)
            sourceBuffer[j] = b.sourceMix.tick();

    const float held = b.sourceMix.value();
    const bool stereoOut = nCh > 1;
    auto mode = b.detChannels;
    if (! stereoOut && mode != DetectorChannels::Sum)
        mode = DetectorChannels::Mid;    // one lane: a stereo sidechain is summed to mono, and "Side"
                                         // (silent for a mono signal) means the same

    for (int j = 0; j < n; ++j)
    {
        const float x = fading ? sourceBuffer[j] : held;
        const float ext0 = e0 != nullptr ? e0[j] : 0.0f;
        const float ext1 = e1 != nullptr ? e1[j] : 0.0f;
        const float s0 = mainOnly ? m0[j] : m0[j] + x * (ext0 - m0[j]);
        const float s1 = mainOnly ? m1[j] : m1[j] + x * (ext1 - m1[j]);

        switch (mode)
        {
            case DetectorChannels::Mid:  detA[j] = detB[j] = 0.5f * (s0 + s1); break;
            case DetectorChannels::Side: detA[j] = detB[j] = 0.5f * (s0 - s1); break;
            case DetectorChannels::Sum:  detA[j] = detB[j] = s0 + s1;          break;
            case DetectorChannels::PerChannel:
            case DetectorChannels::Max:
            default:
                // Per lane: left/right, or mid/side when the band works on mid/side.
                detA[j] = b.midSide ? 0.5f * (s0 + s1) : s0;
                detB[j] = b.midSide ? 0.5f * (s0 - s1) : s1;
                break;
        }
    }

    lane0 = detA;
    lane1 = detB;
}

void DynamicsCore::computeChunk (const float* const* mainIn, int nCh,
                                 const float* const* scIn, int nSc,
                                 int n, std::uint64_t pos, const ExternalGains* external) noexcept
{
    // The segment layout only depends on the position.
    segmentCount = 0;
    for (int i = 0; i < n; i = segmentEnd (pos, i, n))
        ++segmentCount;

    if (listenBand >= 0)
    {
        for (auto& lane : listenBuffer) std::fill (lane, lane + n, 0.0f);
        listenMidSide = false;
    }

    for (int bi = 0; bi < kMaxBands; ++bi)
    {
        auto& b = bands[bi];
        if (! b.active)
            continue;

        // Adopt a requested stereo mode once the band has faded out, and has been neutral for
        // as long as an older gain may still be applied (lookahead); it then fades back in.
        if (b.stereo != b.pendingStereo && isExactlyZero (b.activity.value()) && b.zeroRun >= neutralHold)
        {
            b.stereo = b.pendingStereo;
            resetBandState (b);          // the lanes change meaning (L/R <-> M/S)
            updateActivityTarget (b);
        }
        b.midSide = nCh == 2 && isMidSideMode (b.stereo);

        // Edges (per sample), coefficients (on the grid), activity and gain ramps (per sample).
        int k = 0;
        for (int i = 0; i < n;)
        {
            const int end = segmentEnd (pos, i, n);
            for (int j = i; j < end; ++j)
            {
                b.edges.tick();
                b.detEdges.tick();
                if (j == i && onGrid (pos, j))
                    updateCoefficients (b, false);
                activityBuffer[j] = b.activity.tick();
                b.zeroRun = isExactlyZero (activityBuffer[j]) ? std::min (b.zeroRun + 1, kZeroRunCap) : 0;
                makeupBuffer[j] = b.makeup.tick();
                mixBuffer[j] = b.mix.tick();
            }
            auto& seg = segments[bi][k++];
            seg.hp = b.hp;
            seg.lp = b.lp;
            seg.lo = b.coeffLo;
            seg.hi = b.coeffHi;
            i = end;
        }

        const float* ext = external != nullptr ? external->data[bi] : nullptr;

        if (ext != nullptr)
        {
            const long long len = std::max (1LL, external->length);
            float lowest = 1.0f;
            for (int j = 0; j < n; ++j)
            {
                const long long idx = std::min (external->position + j, len - 1);
                lowest = std::min (lowest, ext[idx]);
                for (int c = 0; c < nCh; ++c)
                    gainBuffer[bi][c][j] = ext[idx];
            }
            for (int c = 0; c < nCh; ++c) minGrGain[bi][c] = lowest;
            // The detector states are not advanced while overridden; they restart cleanly.
            for (int c = 0; c < nCh; ++c) { b.detState[c].reset(); b.smoother[c].reset(); b.fet[c].reset(); b.opto[c].reset(); }
            for (int c = 0; c < kMaxChannels; ++c) b.carryDb[c] = b.carryStep[c] = 0.0;
            b.carryLeft = 0;
            b.colourActive = false;
            continue;
        }

        const float* det[kMaxChannels] { nullptr, nullptr };
        buildDetectorInput (b, mainIn, nCh, scIn, nSc, n, det[0], det[1]);

        // Lane linking: Stereo uses the link amount, the independent modes none; the Max
        // detector applies the deeper reduction to both lanes.
        float link = b.stereo == StereoMode::Stereo ? b.link : 0.0f;
        if (b.detChannels == DetectorChannels::Max) link = 1.0f;
        const float unlink = 1.0f - link;

        float lowest[kMaxChannels] { 1.0f, 1.0f };
        const bool listening = bi == listenBand;
        if (listening)
            listenMidSide = b.midSide && (b.detChannels == DetectorChannels::PerChannel || b.detChannels == DetectorChannels::Max);

        if (b.model == BandModel::Precision)
        {
            k = 0;
            for (int i = 0; i < n;)
            {
                const int end = segmentEnd (pos, i, n);
                const SvfCoeffs hpC = segments[bi][k].hp, lpC = segments[bi][k].lp;
                ++k;

                for (int j = i; j < end; ++j)
                {
                    float gr[kMaxChannels] { 0.0f, 0.0f };
                    for (int c = 0; c < nCh; ++c)
                    {
                        const float d = detectorFilter (b.detState[c], hpC, lpC, det[c][j]);
                        gr[c] = detectorGainReduction (b.detState[c], b.detector, b.computer, d);
                        if (listening) listenBuffer[c][j] = d;

                        if (b.transient > 0.0f)
                        {
                            // Onset detector: a peak follower with a 5 ms decay against its own 30 ms
                            // average. On a steady signal the two agree (no effect); at an onset the
                            // fast one is ahead, and the reduction command is scaled back for it.
                            const double a = std::abs ((double) d);
                            b.onsetFast[c] = std::max (a, b.onsetFastA * b.onsetFast[c]);
                            b.onsetSlow[c] += b.onsetSlowB * (b.onsetFast[c] - b.onsetSlow[c]);
                            if (gr[c] < 0.0f && b.onsetFast[c] > 1.0e-9)
                            {
                                const double onset = std::clamp (1.0 - b.onsetSlow[c] / b.onsetFast[c], 0.0, 1.0);
                                gr[c] *= (float) (1.0 - (double) b.transient * onset);
                            }
                        }
                    }

                    if (nCh == 2)
                    {
                        const float deepest = std::min (gr[0], gr[1]);
                        gr[0] = unlink * gr[0] + link * deepest;
                        gr[1] = unlink * gr[1] + link * deepest;
                    }

                    // Test hook (SPEC 10.2 replay): on the Precision path the trace holds the smoother's
                    // target in dB; on the FET / Opto path (below) the detector level fed to the model.
                    if (levelTrace != nullptr)
                        for (int c = 0; c < nCh; ++c)
                            if (float* dst = levelTrace->data[bi][c]; dst != nullptr && levelTrace->position + j < levelTrace->capacity)
                                dst[levelTrace->position + j] = gr[c];

                    const float a = activityBuffer[j];
                    const bool carrying = b.carryLeft > 0;
                    for (int c = 0; c < nCh; ++c)
                    {
                        float amount = b.smoother[c].tick (gr[c]);

                        if (b.adaptive > 0.0f)
                        {
                            // Adaptive release: a slow follower of the reduction sets a floor for the
                            // recovery. A brief peak leaves it near 0 (recovery at the set release);
                            // sustained reduction charges it, and the last part recovers slowly.
                            // Never more reduction than the smoothed reduction reached.
                            const double difference = (double) amount - b.slowAmount[c];
                            b.slowAmount[c] += (difference > 0.0 ? b.slowChargeB : b.slowB) * difference;
                            amount = std::max (amount, (float) ((double) b.adaptive * b.slowAmount[c]));
                        }

                        // The meters and the overlap modes see the amount as a reduction in both
                        // directions; Up applies its mirror image (a gain of 1 / that).
                        const float gReduce = GrSmoother::gainFromAmount (amount);
                        float gComp = b.expandUp ? 1.0f / gReduce : gReduce;
                        if (carrying) gComp *= carryGain (b, c);
                        lowest[c] = std::min (lowest[c], 1.0f + a * (gReduce - 1.0f));

                        // Wet band = compression * makeup; band mix and activity scale the whole
                        // change. With makeup 0 dB and mix 100 % this is 1 + a (gComp - 1) exactly.
                        gainBuffer[bi][c][j] = 1.0f + (a * mixBuffer[j]) * (gComp * makeupBuffer[j] - 1.0f);
                    }
                    if (carrying) advanceCarry (b);
                }
                i = end;
            }

        }
        else
            runModelChunk (b, bi, det, nCh, n, pos, link, unlink, listening, lowest);

        runModelColour (b, bi, nCh, n);

        // Mid only / Side only: the other component of the band is left untouched.
        if (b.midSide && b.stereo != StereoMode::MidSide)
        {
            const int idle = b.stereo == StereoMode::Mid ? 1 : 0;
            std::fill (gainBuffer[bi][idle], gainBuffer[bi][idle] + n, 1.0f);
            lowest[idle] = 1.0f;
        }

        for (int c = 0; c < nCh; ++c) minGrGain[bi][c] = lowest[c];
    }
}
void DynamicsCore::runModelChunk (Band& b, int bi, const float* const* det, int nCh, int n, std::uint64_t pos,
                                  float link, float unlink, bool listening, float* lowest) noexcept
{
    // FET Classic / Opto Leveler: the detector filter as for Precision, then the model's own
    // feedback core per lane on the (linked) linear level. The Precision RMS mean square and the
    // onset followers keep running so that a switch back to Precision continues from current state.
    const bool fet = b.model == BandModel::FetClassic;
    int k = 0;
    for (int i = 0; i < n;)
    {
        const int end = segmentEnd (pos, i, n);
        const SvfCoeffs hpC = segments[bi][k].hp, lpC = segments[bi][k].lp;
        ++k;

        for (int j = i; j < end; ++j)
        {
            float level[kMaxChannels] { 0.0f, 0.0f };
            for (int c = 0; c < nCh; ++c)
            {
                const float d = detectorFilter (b.detState[c], hpC, lpC, det[c][j]);
                b.detState[c].meanSquare += b.detector.rmsB * ((double) d * d - b.detState[c].meanSquare);
                if (listening) listenBuffer[c][j] = d;

                if (b.transient > 0.0f)
                {
                    const double ad = std::abs ((double) d);
                    b.onsetFast[c] = std::max (ad, b.onsetFastA * b.onsetFast[c]);
                    b.onsetSlow[c] += b.onsetSlowB * (b.onsetFast[c] - b.onsetSlow[c]);
                }
                level[c] = std::abs (d);
            }

            if (nCh == 2)
            {
                const float loudest = std::max (level[0], level[1]);
                level[0] = unlink * level[0] + link * loudest;
                level[1] = unlink * level[1] + link * loudest;
            }

            if (levelTrace != nullptr)
                for (int c = 0; c < nCh; ++c)
                    if (float* dst = levelTrace->data[bi][c]; dst != nullptr && levelTrace->position + j < levelTrace->capacity)
                        dst[levelTrace->position + j] = level[c];

            const float a = activityBuffer[j];
            const bool carrying = b.carryLeft > 0;
            for (int c = 0; c < nCh; ++c)
            {
                const double g = fet ? b.fet[c].tick ((double) level[c]) : b.opto[c].tick ((double) level[c]);
                const float amount = (float) g;
                amountBuffer[c][j] = amount;
                const float gReduce = GrSmoother::gainFromAmount (amount);
                lowest[c] = std::min (lowest[c], 1.0f + a * (gReduce - 1.0f));
                const float gComp = carrying ? gReduce * carryGain (b, c) : gReduce;
                gainBuffer[bi][c][j] = 1.0f + (a * mixBuffer[j]) * (gComp * makeupBuffer[j] - 1.0f);
            }
            if (carrying) advanceCarry (b);
        }
        i = end;
    }
}

void DynamicsCore::runModelColour (Band& b, int bi, int nCh, int n) noexcept
{
    // A different curve is adopted once the amount has been exactly 0 for the neutral hold (so no
    // delayed drive of the old curve is still to be applied), then the amount ramps in.
    if (b.colourModel != b.model && isExactlyZero (b.colour.value()) && ! b.colour.isRamping()
        && b.colourZeroRun >= neutralHold)
    {
        b.colourModel = b.model;
        if (b.model != BandModel::Precision)
            b.colour.setTarget (std::clamp (settings.bands[(size_t) bi].modelColourPercent * 0.01f, 0.0f, 1.0f));
    }

    const bool ramping = b.colour.isRamping();
    const bool zero = ! ramping && isExactlyZero (b.colour.value());
    b.colourActive = ! zero || b.colourZeroRun < neutralHold;
    if (zero)
    {
        b.colourZeroRun = (int) std::min<long long> ((long long) b.colourZeroRun + n, kZeroRunCap);
        if (b.colourActive)
            for (int c = 0; c < nCh; ++c) std::fill (driveBuffer[bi][c], driveBuffer[bi][c] + n, 0.0f);
        return;
    }
    b.colourZeroRun = 0;

    for (int j = 0; j < n; ++j)
        colourBuffer[j] = b.colour.tick();

    const bool fetCurve = b.colourModel == BandModel::FetClassic;
    const bool sameModel = b.colourModel == b.model;
    for (int c = 0; c < nCh; ++c)
    {
        float* drive = driveBuffer[bi][c];
        // Depth: the FET colour follows the reduction depth (per sample while the FET runs, the
        // lane's current reduction while another model fades it out); the Opto colour is constant.
        const float heldDepth = fetCurve ? fetColourDepth (modelReductionDb (bi, c)) : 1.0f;
        for (int j = 0; j < n; ++j)
        {
            const float depth = fetCurve && sameModel ? fetColourDepth ((double) amountBuffer[c][j]) : heldDepth;
            drive[j] = colourBuffer[j] * activityBuffer[j] * mixBuffer[j] * depth;
        }
    }

    // Mid only / Side only: the idle lane gets no colour.
    if (b.midSide && b.stereo != StereoMode::MidSide)
        std::fill (driveBuffer[bi][b.stereo == StereoMode::Mid ? 1 : 0], driveBuffer[bi][b.stereo == StereoMode::Mid ? 1 : 0] + n, 0.0f);
}
} // namespace tl::dsp
