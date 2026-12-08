// M3-A layer 1: the FET Classic and Opto Leveler cores on their own (docs/dsp/m3-analog/SPEC.md
// section 8, tests 1-5 and the negative controls). The cores are driven by a level sequence (the
// linked detector level |d|), so every result here is the model's, with no band filter in the way.

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <limits>
#include <vector>

#include "dsp/AnalogModels.h"

using namespace tl::dsp;

namespace
{
constexpr double kFs = 48000.0;

double dbToLin (double db) { return std::pow (10.0, db / 20.0); }

/** A level sequence: (seconds, level in dBFS; -inf for silence). */
using Segments = std::vector<std::pair<double, double>>;

template <class Core>
std::vector<double> run (Core& c, const Segments& segs, double fs = kFs)
{
    std::vector<double> g;
    for (auto [seconds, db] : segs)
    {
        const long n = std::lround (seconds * fs);
        const double level = std::isfinite (db) ? dbToLin (db) : 0.0;
        for (long i = 0; i < n; ++i)
            g.push_back (c.tick (level));
    }
    return g;
}

/** The same with the level of a 1 kHz sine at the given peak (SPEC section 8: levels are sine peaks
    unless a test asks for constant-level steps). */
template <class Core>
std::vector<double> runSine (Core& c, const Segments& segs, double fs = kFs)
{
    std::vector<double> g;
    long n0 = 0;
    for (auto [seconds, db] : segs)
    {
        const long n = std::lround (seconds * fs);
        const double a = std::isfinite (db) ? dbToLin (db) : 0.0;
        for (long i = 0; i < n; ++i, ++n0)
            g.push_back (c.tick (std::abs (a * std::sin (2.0 * 3.14159265358979323846 * 1000.0 * (double) n0 / fs))));
    }
    return g;
}

double tailMean (const std::vector<double>& g, long len)
{
    double s = 0.0;
    for (long i = (long) g.size() - len; i < (long) g.size(); ++i) s += g[(size_t) i];
    return s / (double) len;
}

long firstAtOrBelow (const std::vector<double>& g, long from, double v)
{
    for (long i = from; i < (long) g.size(); ++i)
        if (g[(size_t) i] <= v) return i;
    return -1;
}

long firstAtOrAbove (const std::vector<double>& g, long from, double v)
{
    for (long i = from; i < (long) g.size(); ++i)
        if (g[(size_t) i] >= v) return i;
    return -1;
}

/** The static reduction of a feedback stage: G = k * softKnee (q - G, W), solved by bisection. */
double staticReduction (double q, double k, double w, double range = 60.0)
{
    double lo = 0.0, hi = std::max (0.0, q) + w + 1.0;
    for (int i = 0; i < 200; ++i)
    {
        const double mid = 0.5 * (lo + hi);
        if (std::min (k * analog::softKnee (q - mid, w), range) - mid > 0.0) lo = mid; else hi = mid;
    }
    return std::min (0.5 * (lo + hi), range);
}

constexpr double kT = -30.0;

FetCore makeFet (int ratio, double attackUs, double releaseMs, ModelDiagnostics d = {})
{
    FetCore f;
    f.prepare (kFs);
    f.setParameters (ratio, attackUs, releaseMs, kT, 60.0);
    f.diag = d;
    return f;
}

OptoCore makeOpto (bool limit, ModelDiagnostics d = {}, double range = 60.0)
{
    OptoCore o;
    o.prepare (kFs);
    o.setParameters (limit, kT, range);
    o.diag = d;
    return o;
}

// ---- Test 2 measurement: 63 % time of a constant-level step -40 -> -20 dBFS -------------------
struct AttackResult { double t63Ms; double finalDb; double predictedDb; };

AttackResult fetAttack (int ratio, double attackUs, int phase, ModelDiagnostics d = {})
{
    auto f = makeFet (ratio, attackUs, 250.0, d);
    const long pre = 4800 + phase;                       // the step lands at this phase of a 16-sample grid
    std::vector<double> g;
    for (long i = 0; i < pre; ++i) g.push_back (f.tick (dbToLin (-40.0)));
    for (long i = 0; i < 9600; ++i) g.push_back (f.tick (dbToLin (-20.0)));
    const double fin = tailMean (g, 480);
    const long t = firstAtOrAbove (g, pre, 0.632 * fin);
    const double q = -20.0 - (kT + FetCore::kThresholdOffsetDb[ratio]);
    return { t < 0 ? 1.0e9 : (double) (t - pre + 1) / kFs * 1000.0, fin,
             staticReduction (q, FetCore::kRatios[ratio] - 1.0, FetCore::kKneeDb[ratio]) };
}

bool attackPhaseSweepPasses (ModelDiagnostics d)
{
    for (int r = 0; r < FetCore::kNumRatios; ++r)
        for (int phase = 0; phase < 16; ++phase)
            if (fetAttack (r, 20.0, phase, d).t63Ms > 0.25) return false;
    return true;
}

double closedLoopRatio (ModelDiagnostics d)
{
    return fetAttack (0, 800.0, 0, d).t63Ms / fetAttack (3, 800.0, 0, d).t63Ms;
}

// ---- Test 4 measurement: opto release after three histories -----------------------------------
struct OptoHistory { double releaseMs; double endDb; double after300msDb; };

Segments optoHistory (int kind, double levelDb)
{
    if (kind == 0) return { { 0.05, levelDb } };
    if (kind == 1) return { { 3.0, levelDb } };
    Segments s;
    for (int i = 0; i < 10; ++i)
    {
        s.push_back ({ 0.05, levelDb });
        if (i < 9) s.push_back ({ 1.0 / 3.0 - 0.05, -INFINITY });
    }
    return s;
}

OptoHistory optoRelease (int kind, ModelDiagnostics d = {})
{
    // The level that ends the history at 6 dB of reduction.
    double lo = -40.0, hi = 20.0;
    for (int i = 0; i < 40; ++i)
    {
        const double mid = 0.5 * (lo + hi);
        auto o = makeOpto (false, d);
        const auto g = runSine (o, optoHistory (kind, mid));
        (g.back() < 6.0 ? lo : hi) = mid;
    }
    auto o = makeOpto (false, d);
    auto segs = optoHistory (kind, 0.5 * (lo + hi));
    long s0 = 0;
    for (auto& [sec, db] : segs) s0 += std::lround (sec * kFs);
    segs.push_back ({ 10.0, -INFINITY });
    const auto g = runSine (o, segs);
    const long a = firstAtOrBelow (g, s0, 6.0), b = firstAtOrBelow (g, s0, 1.0);
    return { (double) (b - a) / kFs * 1000.0, g[(size_t) s0 - 1], g[(size_t) (s0 + std::lround (0.3 * kFs))] };
}

bool optoHistoryPasses (ModelDiagnostics d)
{
    const auto shortH = optoRelease (0, d), sustained = optoRelease (1, d), repeated = optoRelease (2, d);
    return sustained.releaseMs >= 3.0 * shortH.releaseMs && repeated.releaseMs >= 1.5 * shortH.releaseMs
           && sustained.after300msDb > shortH.after300msDb;
}
} // namespace

// ================================================================================================

TEST_CASE ("M3-A core 1: static curves have slope 1/R above the knee and exactly 0 below it", "[m3a][core]")
{
    // Output level against the static prediction is checked too, so a muted or wrong-level output fails.
    for (int r = 0; r < FetCore::kNumRatios; ++r)
    {
        INFO ("FET ratio index " << r);
        const double R = FetCore::kRatios[r], W = FetCore::kKneeDb[r], TR = kT + FetCore::kThresholdOffsetDb[r];
        const double x1 = TR + R * W / 2.0 + 6.0, x2 = x1 + 10.0;
        double y[2] {};
        for (int i = 0; i < 2; ++i)
        {
            const double x = i == 0 ? x1 : x2;
            ModelDiagnostics d; d.pinSustain = true;
            auto f = makeFet (r, 250.0, 250.0, d);
            const auto g = run (f, { { 1.0, x } });
            y[i] = x - tailMean (g, 4800);
            CHECK (std::abs (y[i] - (x - staticReduction (x - TR, R - 1.0, W))) <= 1.0);
        }
        const double slope = (y[1] - y[0]) / 10.0;
        CHECK (std::abs (slope - 1.0 / R) <= 0.03 / R);

        auto f = makeFet (r, 250.0, 250.0);
        const auto g = run (f, { { 1.0, TR - W / 2.0 - 3.0 } });
        for (double v : g) REQUIRE (v == 0.0);
    }

    for (bool limit : { false, true })
    {
        INFO ("Opto " << (limit ? "Limit" : "Compress"));
        const double R = limit ? OptoCore::kLimitRatio : OptoCore::kCompressRatio;
        const double W = limit ? OptoCore::kLimitKneeDb : OptoCore::kCompressKneeDb;
        const double x1 = kT + R * W / 2.0 + 6.0, x2 = x1 + 10.0;
        double y[2] {};
        for (int i = 0; i < 2; ++i)
        {
            const double x = i == 0 ? x1 : x2;
            // Range wide enough that the measurement window (up to 76 dB above threshold for Limit)
            // is not clipped by it.
            auto o = makeOpto (limit, {}, 120.0);
            const auto g = run (o, { { 3.0, x } });
            y[i] = x - tailMean (g, 4800);
            CHECK (std::abs (y[i] - (x - staticReduction (x - kT, R - 1.0, W, 120.0))) <= 1.0);
        }
        CHECK (std::abs ((y[1] - y[0]) / 10.0 - 1.0 / R) <= 0.03 / R);

        auto o = makeOpto (limit);
        const auto g = run (o, { { 3.0, kT - W / 2.0 - 3.0 } });
        for (double v : g) REQUIRE (v == 0.0);
    }
}

TEST_CASE ("M3-A core 2: FET attack is fast at every grid phase and scales with the ratio (feedback)", "[m3a][core]")
{
    for (int r = 0; r < FetCore::kNumRatios; ++r)
        for (int phase = 0; phase < 16; ++phase)
        {
            const auto a = fetAttack (r, 20.0, phase);
            INFO ("ratio index " << r << " phase " << phase << " t63 " << a.t63Ms << " ms");
            CHECK (a.t63Ms <= 0.25);
            CHECK (std::abs (a.finalDb - a.predictedDb) <= 1.0);
        }

    double worst = 0.0;
    for (int r = 0; r < FetCore::kNumRatios; ++r)
        for (int phase = 0; phase < 16; ++phase) worst = std::max (worst, fetAttack (r, 20.0, phase).t63Ms);
    const double ratio = closedLoopRatio ({});
    WARN ("FET attack 20 us: worst t63 over ratios and 16 phases " << worst << " ms; at 800 us t63(4:1) "
          << fetAttack (0, 800.0, 0).t63Ms << " ms, t63(20:1) " << fetAttack (3, 800.0, 0).t63Ms << " ms, ratio " << ratio);
    INFO ("t63(4:1) / t63(20:1) at 800 us = " << ratio);
    CHECK (ratio >= 3.0);
    CHECK (ratio <= 7.0);
}

TEST_CASE ("M3-A core 3: FET release follows the knob, and slows after a sustained hold", "[m3a][core]")
{
    for (double knob : { 50.0, 250.0, 1100.0 })
    {
        const auto releaseTime = [knob] (bool pin, double holdSeconds, double& endDb, bool constantLevel = false)
        {
            const auto drive = [constantLevel] (FetCore& c, const Segments& segs) { return constantLevel ? run (c, segs) : runSine (c, segs); };
            ModelDiagnostics d; d.pinSustain = pin;
            // The constant level that ends a 50 ms hit at 10 dB of reduction (20 us attack).
            double lo = -30.0, hi = 20.0;
            for (int i = 0; i < 40; ++i)
            {
                const double mid = 0.5 * (lo + hi);
                auto f = makeFet (0, 20.0, knob, d);
                const auto g = drive (f, { { 0.05, mid } });
                (g.back() < 10.0 ? lo : hi) = mid;
            }
            auto f = makeFet (0, 20.0, knob, d);
            const auto g = drive (f, { { holdSeconds, lo }, { 8.0, -INFINITY } });
            const long s0 = std::lround (holdSeconds * kFs);
            endDb = g[(size_t) s0 - 1];
            const long a = firstAtOrBelow (g, s0, 10.0), b = firstAtOrBelow (g, s0, 3.7);
            return (double) (b - a) / kFs * 1000.0;
        };

        INFO ("knob " << knob << " ms");
        double endDb = 0.0;
        const double pinned = releaseTime (true, 0.05, endDb);
        CHECK (std::abs (endDb - 10.0) < 0.05);
        CHECK (std::abs (pinned / knob - 1.0) <= 0.02);

        const double single = releaseTime (false, 0.05, endDb);
        CHECK (single >= knob * 0.98);
        CHECK (single <= knob * 1.05);

        // Reported (not a criterion): with a constant-level hit the follower sees "holding" for the
        // whole 50 ms, so the release is a little slower than with a sine's ripple.
        double constEnd = 0.0;
        const double singleConstant = releaseTime (false, 0.05, constEnd, true);
        WARN ("FET release knob " << knob << " ms: single hit (sine) " << single << " ms, constant-level hit "
              << singleConstant << " ms");

        const double held = releaseTime (false, 3.0, endDb);
        INFO ("single " << single << " ms, after 3 s hold " << held << " ms");
        CHECK (held >= 1.3 * single);
        // The hold level is the static level for 10 dB from the 50 ms hit; the held reduction must be
        // at least that reached by the hit (the output is not muted or stuck).
        CHECK (endDb >= 9.0);
    }
}

TEST_CASE ("M3-A core 4: Opto release depends on its history (short, sustained, repeated)", "[m3a][core]")
{
    const auto shortH = optoRelease (0), sustained = optoRelease (1), repeated = optoRelease (2);
    WARN ("Opto 6->1 dB: short " << shortH.releaseMs << " ms, sustained " << sustained.releaseMs << " ms, repeated "
          << repeated.releaseMs << " ms; reduction 0.3 s after: short " << shortH.after300msDb << " dB, sustained "
          << sustained.after300msDb << " dB");
    INFO ("6->1 dB: short " << shortH.releaseMs << " ms, sustained " << sustained.releaseMs << " ms, repeated "
                            << repeated.releaseMs << " ms");
    for (auto* h : { &shortH, &sustained, &repeated })
        CHECK (std::abs (h->endDb - 6.0) <= 0.5);
    CHECK (sustained.releaseMs >= 3.0 * shortH.releaseMs);
    CHECK (repeated.releaseMs >= 1.5 * shortH.releaseMs);
    CHECK (sustained.after300msDb > shortH.after300msDb);
    CHECK (optoHistoryPasses ({}));
}

TEST_CASE ("M3-A core 5: return to exactly neutral, extreme and denormal input, parameter extremes", "[m3a][core]")
{
    {
        auto f = makeFet (0, 250.0, 250.0);
        const auto g = run (f, { { 0.5, -10.0 }, { 10.0, -INFINITY } });
        CHECK (g[(size_t) std::lround (0.5 * kFs) - 1] >= 10.0);
        CHECK (g.back() == 0.0);
        CHECK (f.reductionDb() == 0.0);
    }
    {
        auto o = makeOpto (false);
        const auto g = run (o, { { 3.0, -5.0 }, { 60.0, -INFINITY } });
        CHECK (g[(size_t) std::lround (3.0 * kFs) - 1] >= 10.0);
        CHECK (g.back() == 0.0);
        CHECK (o.reductionDb() == 0.0);
    }

    const std::vector<double> nasty { 1.0e6, 0.0, 1.0e6, 1.0e-320, 1.0e-40, std::numeric_limits<double>::denorm_min(), 1.0e6 };
    for (int r = 0; r < FetCore::kNumRatios; ++r)
        for (double att : { 20.0, 800.0 })
            for (double rel : { 50.0, 1100.0 })
                for (double thr : { -60.0, 0.0 })
                    for (double range : { 0.0, 60.0 })
                    {
                        FetCore f; f.prepare (kFs); f.setParameters (r, att, rel, thr, range);
                        for (int rep = 0; rep < 2000; ++rep)
                            for (double x : nasty) { const double g = f.tick (x); REQUIRE (std::isfinite (g)); REQUIRE (g >= 0.0); }
                        REQUIRE (f.isFinite());
                    }
    for (bool limit : { false, true })
        for (double thr : { -60.0, 0.0 })
            for (double range : { 0.0, 60.0 })
            {
                OptoCore o; o.prepare (kFs); o.setParameters (limit, thr, range);
                for (int rep = 0; rep < 2000; ++rep)
                    for (double x : nasty) { const double g = o.tick (x); REQUIRE (std::isfinite (g)); REQUIRE (g >= 0.0); }
                REQUIRE (o.isFinite());
            }

    // Other sample rates: the static curve and the release convention do not depend on the rate.
    for (double fs : { 44100.0, 96000.0 })
    {
        FetCore f; f.prepare (fs); f.setParameters (0, 20.0, 250.0, kT, 60.0); f.diag.pinSustain = true;
        const auto g = run (f, { { 1.0, kT + 18.0 } }, fs);
        CHECK (std::abs (tailMean (g, 480) - staticReduction (18.0, 3.0, 6.0)) <= 0.1);
    }
}

TEST_CASE ("M3-A negative controls: each broken variant fails the test meant to catch it", "[m3a][core][negative]")
{
    // Wrong detector placement: feed-forward on the input level fails the closed-loop scaling.
    {
        ModelDiagnostics ff; ff.feedForward = true;
        const double ratio = closedLoopRatio (ff);
        WARN ("Negative control feed-forward: t63 ratio " << ratio << " (pass band 3..7)");
        CHECK_FALSE ((ratio >= 3.0 && ratio <= 7.0));
    }
    // Coarse FET envelope updates (every 16 samples): the 16-phase sweep fails.
    {
        ModelDiagnostics coarse; coarse.coarseUpdate = 16;
        double worst = 0.0;
        for (int phase = 0; phase < 16; ++phase) worst = std::max (worst, fetAttack (0, 20.0, phase, coarse).t63Ms);
        WARN ("Negative control coarse 16-sample updates: worst t63 at 4:1 " << worst << " ms (limit 0.25 ms)");
        CHECK_FALSE (attackPhaseSweepPasses (coarse));
        CHECK (attackPhaseSweepPasses ({}));
    }
    // Optical history disabled: the history test fails.
    {
        ModelDiagnostics noHistory; noHistory.disableOpticalHistory = true;
        WARN ("Negative control no optical history: 6->1 dB short " << optoRelease (0, noHistory).releaseMs << " ms, sustained "
              << optoRelease (1, noHistory).releaseMs << " ms, repeated " << optoRelease (2, noHistory).releaseMs << " ms");
        CHECK_FALSE (optoHistoryPasses (noHistory));
    }
    // A muted core (no reduction, as if bypassed): the static-level check of test 1 fails.
    {
        auto f = makeFet (0, 250.0, 250.0);
        f.setParameters (0, 250.0, 250.0, kT, 0.0);      // range 0: never reduces
        const double x = kT + 4.0 * 6.0 / 2.0 + 6.0;
        const auto g = run (f, { { 1.0, x } });
        CHECK_FALSE (std::abs (tailMean (g, 4800) - staticReduction (x - kT, 3.0, 6.0)) <= 1.0);
    }
}

TEST_CASE ("M3-A core 5b: at rest the FET sustain and the Opto memory keep decaying", "[m3a][core]")
{
    // Same-family review finding: the at-rest fast exit used to skip these followers, so a FET
    // stayed slower than its knob after a long hold, and an Opto lane did the full work for
    // minutes in silence.
    auto f = makeFet (0, 20.0, 250.0);
    run (f, { { 3.0, -10.0 } });
    const double sAfterHold = f.sustain();
    run (f, { { 30.0, -INFINITY } });
    INFO ("FET sustain after a 3 s hold " << sAfterHold << ", after 30 s of silence " << f.sustain());
    CHECK (sAfterHold > 0.1);
    CHECK (f.sustain() < 1.0e-3);

    auto o = makeOpto (false);
    run (o, { { 3.0, -10.0 } });
    const double mAfterHold = o.memory();
    run (o, { { 10.0, -INFINITY } });
    const double m10 = o.memory();
    run (o, { { 110.0, -INFINITY } });
    INFO ("Opto memory after the hold " << mAfterHold << ", 10 s later " << m10 << ", 120 s later " << o.memory());
    CHECK (mAfterHold > 0.1);
    CHECK (o.reductionDb() == 0.0);
    // 40 s time constant: 110 s more of silence leaves exp(-110/40) ~ 6 % of it.
    CHECK (std::abs (o.memory() / m10 / std::exp (-110.0 / OptoCore::kMemoryDecaySeconds) - 1.0) < 0.02);
}
