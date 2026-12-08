#pragma once

// Band compressor models beside Precision (M3-A): FET Classic and Opto Leveler.
// Independent designs; behavioural references are documented in docs/dsp/m3-analog/SPEC.md.
// Both cores close their feedback loop on the level they are given (the band-limited detector
// signal) with an implicit (zero-delay) solve, so the gain element's own reduction is inside the
// detection. Header-only (no JUCE), no allocation, double state, one instance per band and lane.

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

namespace tl::dsp
{
enum class BandModel { Precision = 0, FetClassic = 1, OptoLeveler = 2 };

/** Test-only switches that break a model on purpose (negative controls). Never set by the plugin. */
struct ModelDiagnostics
{
    bool feedForward = false;          // detector on the input level, no feedback (FET and Opto)
    bool disableOpticalHistory = false; // Opto: no slow cell charge, no exposure memory
    int  coarseUpdate = 0;             // FET: state updated every N samples only, held between (0 = off)
    bool pinSustain = false;           // FET: program-dependent release off (release knob convention)
    bool instantRangeRaise = false;    // Opto: a raised Range exposes the held reduction at once (pre-C8 behaviour)
};

namespace analog
{
inline constexpr double kLevelFloorLin = 1.0e-9;
inline constexpr double kNeutralV = 1.0e-7;     // divider-domain reduction below which a lane is exactly neutral

inline bool sameBits (double a, double b) noexcept { return std::bit_cast<std::uint64_t> (a) == std::bit_cast<std::uint64_t> (b); }
inline bool isZero (double x) noexcept { return (std::bit_cast<std::uint64_t> (x) << 1) == 0u; }

// exp/log forms: a fraction of the cost of pow/log10 (and of expm1/log1p, whose extra precision
// near 0 is not needed: v below kNeutralV is treated as exactly neutral).
inline constexpr double kNeperPerDb = 0.11512925464970228;   // ln(10) / 20
inline constexpr double kDbPerNeper = 8.6858896380650366;    // 20 / ln(10)
inline double dbToV (double grDb) noexcept   { return std::exp (grDb * kNeperPerDb) - 1.0; }
inline double vToDb (double v) noexcept      { return kDbPerNeper * std::log (1.0 + v); }
inline double linToDb (double lin) noexcept  { return kDbPerNeper * std::log (std::max (lin, kLevelFloorLin)); }

/** Giannoulis soft knee on the over-threshold level z (dB): 0 below, (z + W/2)^2 / 2W inside, z above. */
inline double softKnee (double z, double w) noexcept
{
    if (w <= 0.0) return std::max (0.0, z);
    if (2.0 * z <= -w) return 0.0;
    if (2.0 * z >= w)  return z;
    const double u = z + 0.5 * w;
    return u * u / (2.0 * w);
}

/** Solves w = c0 + a k K(q - w) for w (the implicit attack step), where c0 = (1 - a) G.
    F(w) = w - c0 - a k K(q - w) is strictly increasing, so the root is unique. */
inline double implicitAttack (double c0, double alpha, double k, double q, double w) noexcept
{
    const double ak = alpha * k;
    // Above the knee: K(z) = z.
    const double above = (c0 + ak * q) / (1.0 + ak);
    if (w <= 0.0)
        return q - above >= 0.0 ? above : c0;
    if (q - above >= 0.5 * w)
        return above;
    // Inside the knee: with u = q - w_n + W/2 in (0, W): a u^2 + u - c = 0.
    const double a = ak / (2.0 * w);
    const double c = q + 0.5 * w - c0;
    if (c <= 0.0)
        return c0;                                    // below the knee: no target (not reached in attack)
    const double u = 2.0 * c / (1.0 + std::sqrt (1.0 + 4.0 * a * c));
    return q + 0.5 * w - u;
}

/** Per-sample coefficient of a one-pole with time constant tau (1 - exp(-1/(tau fs))). */
inline double poleStep (double tauSeconds, double fs) noexcept
{
    const double n = tauSeconds * fs;
    return n > 0.0 ? 1.0 - std::exp (-1.0 / n) : 1.0;
}

/** Effective Range of a core (SPEC section 9.1). A lowered Range is reached by a linear ramp in dB
    over kRangeRampSeconds (computed at the change, recomputed if lowered again mid-ramp); a raised
    Range takes effect at once, because raising a cap moves no gain. After reset() the next value is
    taken without a ramp. With Range constant, value() is exactly the Range. */
struct RangeFollower
{
    static constexpr double kRangeRampSeconds = 0.020;

    explicit RangeFollower (bool rampWhenRaised = false) noexcept : rampUp (rampWhenRaised) {}

    void set (double rangeDb, double fs) noexcept
    {
        if (snap || (! rampUp && rangeDb >= eff)) { eff = rangeDb; step = 0.0; snap = false; return; }
        // Signed: positive while falling to a lowered Range, negative while rising (rampUp only).
        step = (eff - rangeDb) / std::max (1.0, kRangeRampSeconds * fs);
    }
    /** Advances one sample towards `rangeDb`; returns the effective Range. */
    double advance (double rangeDb) noexcept
    {
        if (step > 0.0)
        {
            eff -= step;
            if (eff <= rangeDb) { eff = rangeDb; step = 0.0; }
        }
        else if (step < 0.0)
        {
            eff -= step;
            if (eff >= rangeDb) { eff = rangeDb; step = 0.0; }
        }
        return eff;
    }
    void requestSnap() noexcept { snap = true; step = 0.0; }
    /** Continues from `fromDb` (a reduction a model switch carries in, SPEC 10.2): above the Range it
        ramps down over kRangeRampSeconds like a lowered Range; otherwise the Range applies at once. */
    void continueFrom (double fromDb, double rangeDb, double fs) noexcept
    {
        snap = false;
        eff = std::max (fromDb, rangeDb);
        step = eff > rangeDb ? (eff - rangeDb) / std::max (1.0, kRangeRampSeconds * fs) : 0.0;
    }
    double value() const noexcept { return eff; }

    double eff = 24.0, step = 0.0;
    bool snap = true;
    bool rampUp = false;
};
} // namespace analog

// ============================================================================================
/** FET Classic: feedback gain law, stepped ratios with ratio-dependent threshold and knee,
    implicit attack (open-loop RC time constant), divider-domain release with a programme-
    dependent slow-down. Output: reduction G (dB >= 0). */
class FetCore
{
public:
    static constexpr int kNumRatios = 4;
    static constexpr double kRatios[kNumRatios]          { 4.0, 8.0, 12.0, 20.0 };
    static constexpr double kThresholdOffsetDb[kNumRatios] { 0.0, 1.0, 2.0, 3.0 };   // tunable
    static constexpr double kKneeDb[kNumRatios]          { 6.0, 5.0, 4.0, 3.0 };     // tunable
    static constexpr double kReleaseConvention = 1.404;   // ln(v(10 dB) / v(3.7 dB))
    static constexpr double kSustainRiseSeconds = 0.5;    // programme-dependent release follower (tunable)
    static constexpr double kSustainFallSeconds = 2.0;    // tunable
    static constexpr double kSustainHoldDb = 1.0;         // "holding" = target within this of G (tunable)
    static constexpr double kSustainMax = 1.5;            // release up to (1 + max) times slower (tunable)

    void prepare (double sampleRate) noexcept { fs = sampleRate > 0.0 ? sampleRate : 48000.0; dirty = true; range.requestSnap(); }
    void reset() noexcept { g = 0.0; vg = 0.0; s = 0.0; holdCount = 0; range.requestSnap(); }
    void prime (double grDb) noexcept { g = std::max (0.0, grDb); vg = analog::dbToV (g); s = 0.0; holdCount = 0; }
    /** After prime() at a model switch: the effective Range continues from the carried reduction
        instead of snapping to the Range (SPEC 10.2, C9). */
    void continueRangeFrom (double grDb) noexcept { range.continueFrom (std::max (0.0, grDb), rngDb, fs); }

    void setParameters (int ratioIndex, double attackUs, double releaseMs, double thresholdDb, double rangeDb) noexcept
    {
        ratioIndex = std::clamp (ratioIndex, 0, kNumRatios - 1);
        if (ratioIndex != ri || ! analog::sameBits (attackUs, attUs) || ! analog::sameBits (releaseMs, relMs)
            || ! analog::sameBits (thresholdDb, thrDb) || ! analog::sameBits (rangeDb, rngDb))
        {
            if (! analog::sameBits (rangeDb, rngDb) || range.snap) range.set (rangeDb, fs);
            ri = ratioIndex; attUs = attackUs; relMs = releaseMs; thrDb = thresholdDb; rngDb = rangeDb;
            dirty = true;
        }
        else if (range.snap)
            range.set (rangeDb, fs);
    }

    double effectiveRangeDb() const noexcept { return range.value(); }

    double reductionDb() const noexcept { return g; }
    double sustain() const noexcept { return s; }
    bool isFinite() const noexcept { return std::isfinite (g) && std::isfinite (s); }

    /** One sample. `level` is the (linked) linear level |d| of the detector signal. */
    double tick (double level) noexcept
    {
        if (dirty) update();

        // Effective Range (SPEC 9.1): a lowered Range pulls the reduction down along its ramp,
        // whatever the release would do; the release then continues from there.
        const double rngEff = range.advance (rngDb);
        if (g > rngEff) { g = rngEff; vg = analog::dbToV (g); }

        if (diag.coarseUpdate > 1)
        {
            if (holdCount > 0) { --holdCount; return g; }
            holdCount = diag.coarseUpdate - 1;
        }

        // Fast exit: at rest and below the knee start only the sustain follower moves (no log).
        // Same result as the full path there (target 0, G stays 0, not holding).
        if (analog::isZero (g) && level < kneeStartLin)
        {
            s -= sustainFallB * s;
            if (s < 1.0e-9) s = 0.0;
            return 0.0;
        }

        const double q = analog::linToDb (level) - thrEff;
        const double fb = diag.feedForward ? 0.0 : g;
        const double kGain = diag.feedForward ? (1.0 - 1.0 / kRatios[ri]) : k;
        const double target = std::min (kGain * analog::softKnee (q - fb, knee), rngEff);

        if (target > g)
        {
            const double next = diag.feedForward ? g + alpha * (target - g)
                                                 : analog::implicitAttack ((1.0 - alpha) * g, alpha, k, q, knee);
            const double gn = std::min (std::max (next, g), rngEff);
            if (! analog::sameBits (gn, g)) { g = gn; vg = analog::dbToV (g); }
        }
        else
        {
            // Release in the divider domain; vg is dbToV (g), kept with g.
            const double vt = target > 0.0 ? analog::dbToV (target) : 0.0;
            const double b = releaseB / (1.0 + kSustainMax * (diag.pinSustain ? 0.0 : s));
            const double vn = vg + b * (vt - vg);
            if (vn < analog::kNeutralV) { g = 0.0; vg = 0.0; }
            else { vg = vn; g = analog::vToDb (vn); }
        }

        // Programme-dependent release: rises while the signal holds the reduction.
        const bool holding = g > 1.0 && target >= g - kSustainHoldDb;
        s += holding ? sustainRiseB * (1.0 - s) : -sustainFallB * s;
        if (s < 1.0e-9) s = 0.0;

        return g;
    }

    ModelDiagnostics diag;

private:
    void update() noexcept
    {
        dirty = false;
        k = kRatios[ri] - 1.0;
        thrEff = thrDb + kThresholdOffsetDb[ri];
        knee = kKneeDb[ri];
        kneeStartLin = std::pow (10.0, (thrEff - 0.5 * knee) / 20.0);
        alpha = analog::poleStep (std::max (attUs, 1.0) * 1.0e-6, fs);
        releaseB = analog::poleStep (std::max (relMs, 1.0) * 1.0e-3 / kReleaseConvention, fs);
        sustainRiseB = analog::poleStep (kSustainRiseSeconds, fs);
        sustainFallB = analog::poleStep (kSustainFallSeconds, fs);
    }

    double fs = 48000.0;
    bool dirty = true;
    int ri = 0;
    double attUs = 250.0, relMs = 250.0, thrDb = -18.0, rngDb = 24.0;
    analog::RangeFollower range;
    double k = 3.0, thrEff = -18.0, knee = 6.0, kneeStartLin = 0.0;
    double alpha = 1.0, releaseB = 1.0, sustainRiseB = 1.0, sustainFallB = 1.0;
    double g = 0.0, vg = 0.0, s = 0.0;
    int holdCount = 0;
};

// ============================================================================================
/** Opto Leveler: fast EL/cell component with an implicit ~10 ms attack and 60 ms half-release,
    a slow cell charge that holds part of the reduction, and an exposure memory that slows the
    slow part's recovery after long or repeated reduction. Output: reduction G (dB >= 0). */
class OptoCore
{
public:
    static constexpr double kAttackSeconds = 0.010;         // tunable
    static constexpr double kFastReleaseSeconds = 0.0866;   // 50 % of v_f in 60 ms
    static constexpr double kSlowChargeSeconds = 0.6;       // tunable
    static constexpr double kSlowReleaseSeconds = 0.35;     // base, tunable
    static constexpr double kMemorySlowdown = 6.0;          // tunable
    static constexpr double kDepthSlowdown = 0.5;           // tunable
    static constexpr double kVRef = 2.1623;                 // v of 10 dB
    static constexpr double kMemoryChargeSeconds = 4.0;     // tunable
    static constexpr double kMemoryDecaySeconds = 40.0;     // tunable
    static constexpr double kMemoryFullDb = 10.0;
    static constexpr double kSlowShare = 0.4;               // beta, tunable
    static constexpr double kCompressRatio = 3.0, kCompressKneeDb = 10.0;
    static constexpr double kLimitRatio = 20.0, kLimitKneeDb = 6.0;

    void prepare (double sampleRate) noexcept { fs = sampleRate > 0.0 ? sampleRate : 48000.0; dirty = true; range.requestSnap(); exposure.requestSnap(); }
    void reset() noexcept { gf = 0.0; vf = 0.0; vs = 0.0; m = 0.0; g = 0.0; range.requestSnap(); exposure.requestSnap(); }
    void prime (double grDb) noexcept
    {
        reset();
        gf = std::max (0.0, grDb);
        vf = analog::dbToV (gf);
        g = gf;
    }
    /** After prime() at a model switch (SPEC 10.2, C9); see FetCore::continueRangeFrom. */
    void continueRangeFrom (double grDb) noexcept
    {
        range.continueFrom (std::max (0.0, grDb), rngDb, fs);
        exposure.continueFrom (std::max (0.0, grDb), rngDb, fs);
    }

    void setParameters (bool limit, double thresholdDb, double rangeDb) noexcept
    {
        if (! analog::sameBits (rangeDb, rngDb) || exposure.snap) exposure.set (rangeDb, fs);
        if (! analog::sameBits (rangeDb, rngDb) || range.snap) range.set (rangeDb, fs);
        if (limit != lim || ! analog::sameBits (thresholdDb, thrDb) || ! analog::sameBits (rangeDb, rngDb))
        {
            lim = limit; thrDb = thresholdDb; rngDb = rangeDb;
            dirty = true;
        }
    }

    double effectiveRangeDb() const noexcept { return range.value(); }

    double reductionDb() const noexcept { return g; }
    double memory() const noexcept { return m; }
    /** The reduction the optical state holds, max(fast lane, slow part), not capped by Range
        (test hook, SPEC 10.1). */
    double modelReductionDb() const noexcept
    {
        const double vSlow = kSlowShare * vs;
        return std::max (gf, vSlow > 0.0 ? analog::vToDb (vSlow) : 0.0);
    }
    double slowCharge() const noexcept { return vs; }
    bool isFinite() const noexcept { return std::isfinite (gf) && std::isfinite (vs) && std::isfinite (m) && std::isfinite (g); }

    double tick (double level) noexcept
    {
        if (dirty) update();

        // Effective Range (SPEC 9.1). It caps the fast lane and the output; the slow charge vs and
        // the exposure memory are not capped, so they keep recovering (and keep their history)
        // while a low Range holds the output at 0.
        const double rngEff = range.advance (rngDb);
        if (gf > rngEff) { gf = rngEff; vf = analog::dbToV (gf); }
        // Applied-gain exposure (SPEC 10.1, C8): the output's cap follows the effective Range down
        // but rises to a raised Range over the same 20 ms, so reduction the optical state kept while
        // Range was low comes back as a ramp, not a step. The optical state itself is not capped by it.
        const double expEff = diag.instantRangeRaise ? rngEff : exposure.advance (rngDb);

        // Fast exit: at rest (both lanes exactly 0) and below the knee start only the exposure
        // memory decays. Same result as the full path there; skips its logs while m runs down.
        // The test is on the lanes, not on G: a Range of 0 holds G at 0 while v_s still recovers
        // (review correction R1).
        if (analog::isZero (vf) && analog::isZero (vs) && level < kneeStartLin)
        {
            if (! diag.disableOpticalHistory)
            {
                m -= memDecayB * m;
                if (m < 1.0e-6) m = 0.0;
            }
            return 0.0;
        }

        const double q = analog::linToDb (level) - thrDb;
        // The slow part in dB, only when it can matter: it exceeds the fast part exactly when its
        // divider value does (the log is skipped otherwise; see the attack branch).
        const double vSlowNow = kSlowShare * vs;
        const bool slowDominates = vs > 0.0 && vSlowNow > vf;
        double gs = slowDominates ? analog::vToDb (vSlowNow) : -1.0;
        const auto slowDb = [&]() noexcept { if (gs < 0.0) gs = vs > 0.0 ? analog::vToDb (vSlowNow) : 0.0; return gs; };

        // Fast component. The output-referred level includes whichever part dominates.
        const double fbNow = diag.feedForward ? 0.0 : (slowDominates ? gs : gf);
        const double kGain = diag.feedForward ? (1.0 - 1.0 / (k + 1.0)) : k;
        const double target = std::min (kGain * analog::softKnee (q - fbNow, knee), rngEff);

        if (target > gf)
        {
            double next = 0.0;
            if (diag.feedForward)
                next = gf + alpha * (target - gf);
            else
            {
                next = analog::implicitAttack ((1.0 - alpha) * gf, alpha, k, q, knee);
                if (slowDominates ? next < gs : (next < gf && next < slowDb()))   // the slow part dominates: constant feedback level
                    next = (1.0 - alpha) * gf + alpha * std::min (k * analog::softKnee (q - gs, knee), rngEff);
            }
            const double gn = std::min (std::max (next, gf), rngEff);
            if (! analog::sameBits (gn, gf)) { gf = gn; vf = analog::dbToV (gf); }
        }
        else
        {
            // vf is dbToV (gf), kept with gf.
            const double vt = target > 0.0 ? analog::dbToV (target) : 0.0;
            const double vn = vf + fastReleaseB * (vt - vf);
            if (vn < analog::kNeutralV) { gf = 0.0; vf = 0.0; }
            else { vf = vn; gf = analog::vToDb (vn); }
        }

        if (! diag.disableOpticalHistory)
        {
            // Slow cell charge: follows v_f up slowly, recovers more slowly after deep or long reduction.
            if (vf > vs)
                vs += slowChargeB * (vf - vs);
            else
            {
                const double tau = kSlowReleaseSeconds * (1.0 + kMemorySlowdown * m)
                                   * (1.0 + kDepthSlowdown * std::min (1.0, vs / kVRef));
                vs += (1.0 / (tau * fs)) * (vf - vs);
            }

            // Exposure memory of the applied reduction.
            const double e = std::min (1.0, g / kMemoryFullDb);
            m += (e > m ? memChargeB : memDecayB) * (e - m);
        }

        const double vSlow = kSlowShare * vs;
        if (std::max (vf, vSlow) < analog::kNeutralV && vs < analog::kNeutralV)
        {
            g = 0.0;
            gf = 0.0;
            vf = 0.0;
            vs = 0.0;
            if (m < 1.0e-6) m = 0.0;
        }
        else
            g = std::min (vf >= vSlow ? gf : gs1 (vSlow), std::min (rngEff, expEff));   // gf is already vToDb (vf)

        return g;
    }

    ModelDiagnostics diag;

private:
    void update() noexcept
    {
        dirty = false;
        k = (lim ? kLimitRatio : kCompressRatio) - 1.0;
        knee = lim ? kLimitKneeDb : kCompressKneeDb;
        kneeStartLin = std::pow (10.0, (thrDb - 0.5 * knee) / 20.0);
        alpha = analog::poleStep (kAttackSeconds, fs);
        fastReleaseB = analog::poleStep (kFastReleaseSeconds, fs);
        slowChargeB = analog::poleStep (kSlowChargeSeconds, fs);
        memChargeB = analog::poleStep (kMemoryChargeSeconds, fs);
        memDecayB = analog::poleStep (kMemoryDecaySeconds, fs);
    }

    double fs = 48000.0;
    bool dirty = true;
    bool lim = false;
    double thrDb = -18.0, rngDb = 24.0;
    analog::RangeFollower range;
    analog::RangeFollower exposure { true };
    double k = 2.0, knee = 10.0, kneeStartLin = 0.0;
    double alpha = 1.0, fastReleaseB = 1.0, slowChargeB = 1.0, memChargeB = 1.0, memDecayB = 1.0;
    static double gs1 (double v) noexcept { return analog::vToDb (v); }

    double gf = 0.0, vf = 0.0, vs = 0.0, m = 0.0, g = 0.0;
};

// ============================================================================================
/** Model colour curve f(u) = tanh(ku)/k + e tanh^2(ku)/k; the residue f(u) - u and its
    antiderivative H (H' = f - id) for first-order ADAA. */
struct ModelColourCurve
{
    double kappa = 1.0, even = 0.0;

    static double logCosh (double z) noexcept
    {
        const double a = std::abs (z);
        return a + std::log1p (std::exp (-2.0 * a)) - 0.69314718055994530942;
    }
    double residue (double u) const noexcept
    {
        const double t = std::tanh (kappa * u);
        return t / kappa + even * t * t / kappa - u;
    }
    double antiderivative (double u) const noexcept
    {
        // One exp serves both tanh and ln cosh: with e = exp(-2|z|), tanh|z| = (1 - e) / (1 + e)
        // and ln cosh z = |z| + ln(1 + e) - ln 2.
        const double z = kappa * u, a = std::abs (z), e = std::exp (-2.0 * a);
        const double t = std::copysign ((1.0 - e) / (1.0 + e), z);
        const double lc = a + std::log (1.0 + e) - 0.69314718055994530942;
        return lc / (kappa * kappa) + (even / kappa) * (u - t / kappa) - 0.5 * u * u;
    }
    /** ADAA residue between the previous and the current input (with the previous H supplied). */
    double adaa (double x, double xPrev, double h, double hPrev) const noexcept
    {
        const double d = x - xPrev;
        if (std::abs (d) > 1.0e-6 * (1.0 + std::abs (x)))
            return (h - hPrev) / d;
        return residue (0.5 * (x + xPrev));
    }
};

inline ModelColourCurve colourCurveFor (BandModel m) noexcept
{
    switch (m)
    {
        case BandModel::FetClassic:  return { 1.2, 0.05 };   // tunable
        case BandModel::OptoLeveler: return { 0.8, 0.06 };   // tunable
        case BandModel::Precision:
        default:                     return { 1.0, 0.0 };
    }
}

/** FET colour drive from the reduction depth (0..1 before colour amount, activity and mix). */
inline float fetColourDepth (double grDb) noexcept
{
    return (float) (0.15 + 0.85 * std::min (1.0, grDb / 20.0));   // tunable
}
} // namespace tl::dsp
