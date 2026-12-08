// M3-A review corrections (docs/dsp/m3-analog/SPEC.md section 9), core level: Range lifecycle of
// the FET and Opto cores with established compression, Range reduction and restoration, and
// silence. The expectations were frozen before the fix; the reviewed candidate (619daac) fails
// R1 and R2 (EVIDENCE.md keeps that output).

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

#include "dsp/AnalogModels.h"

using tl::dsp::FetCore;
using tl::dsp::OptoCore;

namespace
{
double dbToLin (double db) { return std::pow (10.0, db / 20.0); }
constexpr double kRates[] { 44100.0, 48000.0, 96000.0 };
constexpr double kRangeRampSeconds = 0.020;   // SPEC 9.1: a lowered Range is reached within 20 ms

struct Fet
{
    FetCore core;
    explicit Fet (double fs, double range = 24.0) { core.prepare (fs); set (range); }
    void set (double range) { core.setParameters (0, 250.0, 250.0, -30.0, range); }   // 4:1, 250 us, 250 ms, -30 dB
};

struct Opto
{
    OptoCore core;
    explicit Opto (double fs, double range = 24.0) { core.prepare (fs); set (range); }
    void set (double range) { core.setParameters (false, -30.0, range); }              // Compress, -30 dB
};

template <typename Core>
double run (Core& c, double levelDb, double seconds, double fs)
{
    const double lin = std::isfinite (levelDb) ? dbToLin (levelDb) : 0.0;
    double g = 0.0;
    for (long i = 0, n = std::lround (seconds * fs); i < n; ++i) g = c.core.tick (lin);
    return g;
}

/** After a Range decrease to `to` with the level held: the reduction within `to` by the end of the
    ramp (+1 ms), and the largest per-sample change of the reduction during it. */
template <typename Core>
void checkLoweredRange (Core& c, double levelDb, double to, double fs, double& atEnd, double& worstStep, double& firstSample)
{
    const double lin = dbToLin (levelDb);
    double prev = c.core.reductionDb();
    c.set (to);
    worstStep = 0.0;
    const long n = std::lround ((kRangeRampSeconds + 0.001) * fs);
    for (long i = 0; i < n; ++i)
    {
        const double g = c.core.tick (lin);
        if (i == 0) firstSample = g;
        worstStep = std::max (worstStep, std::abs (g - prev));
        prev = g;
    }
    atEnd = prev;
}
} // namespace

TEST_CASE ("M3-A correction R2: a lowered Range bounds the FET reduction within 20 ms, without a step", "[m3a][core][correction]")
{
    for (const double fs : kRates)
    {
        Fet f (fs);
        const double warm = run (f, -6.0, 3.0, fs);
        double atEnd = 0.0, worst = 0.0, first = 0.0;
        checkLoweredRange (f, -6.0, 0.0, fs, atEnd, worst, first);
        const double after1s = run (f, -6.0, 1.0, fs);
        WARN ("FET " << fs << " Hz: warm " << warm << " dB; Range 24 -> 0: first sample " << first << " dB, at 21 ms "
              << atEnd << " dB, largest per-sample change " << worst << " dB, after 1 s " << after1s << " dB");
        CHECK (warm > 17.0);
        CHECK (atEnd <= 1.0e-6);
        CHECK (after1s <= 1.0e-6);
        CHECK (worst <= 24.0 / (kRangeRampSeconds * fs) + 0.005);   // a ramp, not a jump

        // Partial decrease, then restoration with the level still there.
        Fet p (fs);
        run (p, -6.0, 3.0, fs);
        checkLoweredRange (p, -6.0, 10.0, fs, atEnd, worst, first);
        const double held = run (p, -6.0, 0.5, fs);
        CHECK (atEnd <= 10.0 + 1.0e-9);
        CHECK (held <= 10.0 + 1.0e-9);
        CHECK (held > 9.9);
        p.set (24.0);
        const double restored = run (p, -6.0, 0.05, fs);
        CHECK (std::abs (restored - warm) < 0.1);   // the model's own attack takes it back

        // Silence with the Range unchanged still returns a warm core to rest.
        Fet s (fs);
        run (s, -6.0, 3.0, fs);
        CHECK (run (s, -INFINITY, 10.0, fs) == 0.0);
    }
}

TEST_CASE ("M3-A correction R1: Opto hidden states recover while Range holds the applied reduction at 0", "[m3a][core][correction]")
{
    for (const double fs : kRates)
    {
        // Reviewer's sequence: warm, Range 0, 120 s of silence, Range 24, one -20 dB sample.
        Opto o (fs);
        const double warm = run (o, -6.0, 3.0, fs);
        double atEnd = 0.0, worst = 0.0, first = 0.0;
        checkLoweredRange (o, -200.0, 0.0, fs, atEnd, worst, first);   // silence from the change on
        run (o, -INFINITY, 120.0, fs);
        o.set (24.0);
        const double returning = o.core.tick (dbToLin (-20.0));

        Opto fresh (fs);
        const double control = fresh.core.tick (dbToLin (-20.0));
        WARN ("Opto " << fs << " Hz: warm " << warm << " dB; Range 0: at 21 ms " << atEnd << " dB, largest per-sample change "
              << worst << " dB; after 120 s of silence and Range 24, a -20 dB sample gets " << returning
              << " dB (fresh core " << control << " dB); slow charge left " << o.core.slowCharge());
        CHECK (warm > 15.0);
        CHECK (atEnd <= 1.0e-6);
        CHECK (worst <= 24.0 / (kRangeRampSeconds * fs) + 0.005);
        CHECK (std::abs (returning - control) < 0.05);

        // History is kept through a short Range dip: 50 ms at Range 0 in silence leaves most of
        // the slow charge. Round 2 (SPEC 10.1 item 5): the returning sample no longer meets the held
        // reduction at once; it rises within the 20 ms ramp (round-2 C8.2 checks it is reached).
        Opto h (fs);
        run (h, -6.0, 3.0, fs);
        const double chargeBefore = h.core.slowCharge();
        h.set (0.0);
        run (h, -INFINITY, 0.05, fs);
        const double chargeAfter = h.core.slowCharge();
        h.set (24.0);
        const double held = h.core.tick (dbToLin (-20.0));
        WARN ("Opto " << fs << " Hz: 50 ms Range dip keeps " << 100.0 * chargeAfter / chargeBefore << " % of the slow charge; "
              << "returning sample " << held << " dB");
        CHECK (chargeAfter > 0.8 * chargeBefore);
        CHECK (held <= 24.0 / (kRangeRampSeconds * fs) + 0.005);

        // Range lowered while the signal continues: applied reduction bounded, no step.
        Opto l (fs);
        run (l, -6.0, 3.0, fs);
        checkLoweredRange (l, -6.0, 6.0, fs, atEnd, worst, first);
        const double heldLow = run (l, -6.0, 1.0, fs);
        CHECK (atEnd <= 6.0 + 1.0e-9);
        CHECK (heldLow <= 6.0 + 1.0e-9);
        CHECK (worst <= 24.0 / (kRangeRampSeconds * fs) + 0.005);
    }
}
