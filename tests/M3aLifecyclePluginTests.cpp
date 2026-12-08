// M3-A review corrections, round 2, through the band and the plugin (docs/dsp/m3-analog/SPEC.md
// 10.1 item 7 and 10.2): Opto Range restoration through the band (C8) and the model-switch / Range
// lifecycle (C9). Expectations frozen in SPEC 10 before these ran; the output on a6f79be is kept in
// evidence/round2_old_a6f79be.txt.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "ParameterSchema.h"
#include "dsp/AnalogModels.h"
#include "dsp/DynamicsCore.h"
#include "dsp/GrSmoother.h"
#include "support/DspTestSupport.h"
#include "support/OfflineRenderer.h"

using namespace tl;
using namespace tl::test;
using tl::dsp::BandModel;

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kRates[] { 44100.0, 48000.0, 96000.0, 192000.0 };
constexpr int kBlockSizes[] { 1, 37, 128, 512 };

struct Event
{
    long at;              // sample; applied before the block starting at the first block start >= at
    std::string suffix;
    float value;
};

struct Rig
{
    Rig (double rate, int channels, int bands) : fs (rate), ch (channels)
    {
        for (int i = 0; i < bands; ++i) proc->getBandSlots().createBand();
    }
    void band (int slot, const char* suffix, float v) { setBand (*proc, slot, suffix, v); }

    /** Renders `in` with fixed blocks; returns band 1 lane 0's requested gain trace. `level`, if
        given, receives band 1 lane 0's model input (detector level, or Precision's target in dB). */
    std::vector<float> render (const juce::AudioBuffer<float>& in, int block, const std::vector<Event>& events,
                               std::vector<float>* level = nullptr)
    {
        REQUIRE (renderer.prepare (fs, block, Layout { ch, 0 }));
        const int n = in.getNumSamples();
        std::vector<float> req ((size_t) n, 1.0f);
        dsp::GainTrace tr, lv;
        tr.data[0][0] = req.data();
        tr.capacity = n;
        proc->getEngine().setGainTrace (&tr);
        if (level != nullptr)
        {
            level->assign ((size_t) n, 0.0f);
            lv.data[0][0] = level->data();
            lv.capacity = n;
            proc->getEngine().setModelLevelTrace (&lv);
        }
        auto ev = events;
        // Stable: events that land on the same block start apply in the order given (L5 at large blocks).
        std::stable_sort (ev.begin(), ev.end(), [] (const Event& a, const Event& b) { return a.at < b.at; });
        size_t next = 0;
        long start = 0;
        const OfflineRenderer::BlockHook hook = [&] (int, PluginProcessor& p)
        {
            while (next < ev.size() && ev[next].at <= start) { setBand (p, 1, ev[next].suffix.c_str(), ev[next].value); ++next; }
            start += block;
        };
        renderer.render (in, nullptr, { block }, false, hook);
        proc->getEngine().setGainTrace (nullptr);
        proc->getEngine().setModelLevelTrace (nullptr);
        return req;
    }

    double fs;
    int ch;
    std::unique_ptr<PluginProcessor> proc = std::make_unique<PluginProcessor>();
    OfflineRenderer renderer { *proc };
};

juce::AudioBuffer<float> toneBuf (double fs, int ch, double seconds, double db)
{
    const int n = (int) std::lround (seconds * fs);
    juce::AudioBuffer<float> b (ch, n);
    const double a = std::pow (10.0, db / 20.0);
    for (int i = 0; i < n; ++i)
    {
        const double x = a * std::sin (2.0 * kPi * 1000.0 * (double) i / fs);
        b.setSample (0, i, (float) x);
        if (ch == 2) b.setSample (1, i, (float) (0.7 * x + 0.3 * a * std::sin (2.0 * kPi * 1500.0 * (double) i / fs)));
    }
    return b;
}

long snapToBlock (long at, int block) { return ((at + block - 1) / block) * block; }

double maxStep (const std::vector<double>& v, long from, long to)
{
    double m = 0.0;
    for (long i = std::max (0L, from); i < to && i + 1 < (long) v.size(); ++i) m = std::max (m, std::abs (v[(size_t) i + 1] - v[(size_t) i]));
    return m;
}

double mean (const std::vector<double>& v, long from, long to)
{
    double s = 0.0;
    for (long i = from; i < to; ++i) s += v[(size_t) i];
    return s / (double) (to - from);
}

/** The band's wet compression gain in dB from the requested trace (activity 1): requested =
    1 + mix (wet * makeup - 1). */
std::vector<double> wetDb (const std::vector<float>& req, double mix, double makeupDb)
{
    const double mk = std::pow (10.0, makeupDb / 20.0);
    std::vector<double> r (req.size());
    for (size_t i = 0; i < req.size(); ++i)
    {
        const double v = (double) req[i];
        r[i] = std::isfinite (v) ? 20.0 * std::log10 (std::max ((v - 1.0) / mix + 1.0, 1.0e-9) / mk) : std::numeric_limits<double>::quiet_NaN();
    }
    return r;
}

const char* modelName (BandModel m)
{
    return m == BandModel::FetClassic ? "FET" : m == BandModel::OptoLeveler ? "Opto" : "Precision";
}
} // namespace

// ================================================================================================
// C8 item 7: Opto Range dip and restore through the band
// ================================================================================================

TEST_CASE ("M3-A round 2 C8.7 band: Opto Range dip and restore through the plugin", "[m3a][plugin][correction][round2]")
{
    for (const double fs : kRates)
        for (const int block : kBlockSizes)
        {
            Rig r (fs, 1, 1);
            r.band (1, "fLo", 40.0f);
            r.band (1, "fHi", 16000.0f);
            r.band (1, schema::band::model, (float) BandModel::OptoLeveler);
            r.band (1, "thresh", -30.0f);
            r.band (1, "range", 24.0f);
            r.band (1, schema::band::modelColour, 0.0f);
            const long dip = snapToBlock (std::lround (2.0 * fs), block);
            const long back = snapToBlock (dip + std::lround (0.05 * fs), block);
            const auto in = toneBuf (fs, 1, 2.3, -6.0);
            const auto g = wetDb (r.render (in, block, { { dip, "range", 0.0f }, { back, "range", 24.0f } }), 1.0, 0.0);
            const double ripple = maxStep (g, dip - std::lround (0.1 * fs), dip - 1);
            const double worst = maxStep (g, back - 1, back + std::lround (0.1 * fs));
            const double bound = 24.0 / (0.020 * fs) + ripple + 0.005;
            WARN ("C8.7 " << fs << " Hz, block " << block << ": before the dip " << -g[(size_t) dip - 1] << " dB; largest step in 100 ms after the restore "
                  << worst << " dB (bound " << bound << ", ripple " << ripple << ")");
            CHECK (-g[(size_t) dip - 1] > 10.0);
            CHECK (worst <= bound);
        }
}

// ================================================================================================
// C9: model switch and Range lifecycle (SPEC 10.2)
// ================================================================================================

namespace
{
struct Pair
{
    BandModel from, to;
    bool precisionUp;   // Direction Up on the Precision side (source or destination)
};

constexpr Pair kPairs[] {
    { BandModel::Precision, BandModel::FetClassic, false },  { BandModel::Precision, BandModel::OptoLeveler, false },
    { BandModel::Precision, BandModel::FetClassic, true },   { BandModel::Precision, BandModel::OptoLeveler, true },
    { BandModel::FetClassic, BandModel::OptoLeveler, false }, { BandModel::OptoLeveler, BandModel::FetClassic, false },
    { BandModel::FetClassic, BandModel::Precision, false },  { BandModel::FetClassic, BandModel::Precision, true },
    { BandModel::OptoLeveler, BandModel::Precision, false }, { BandModel::OptoLeveler, BandModel::Precision, true },
};

struct Options
{
    int overlap;      // 0 Stack, 1 Blend (second, overlapping band)
    double mix;       // 0..1
    float makeup;     // dB
    int layout;       // 0 mono, 1 stereo (Stereo mode), 2 stereo (Mid/Side)
};

Options optionsFor (int k)
{
    return { k % 2, (k / 2) % 2 == 0 ? 1.0 : 0.5, (k / 4) % 2 == 0 ? 0.0f : 6.0f, (k / 8) % 3 };
}

struct Outcome
{
    std::vector<double> g;    // wet gain dB
    long first = 0, last = 0;
    std::vector<float> level;                       // model input, band 1 lane 0
    std::vector<std::pair<long, BandModel>> switches;   // sample, destination
    std::vector<std::pair<long, double>> ranges;        // sample, Range dB
};

Outcome runLifecycle (const Pair& pr, int scenario, const Options& o, double fs, int block, bool control)
{
    Rig r (fs, o.layout == 0 ? 1 : 2, o.overlap == 1 ? 2 : 1);
    r.proc->getState().getParameter (schema::global::overlapMode)->setValueNotifyingHost ((float) o.overlap / 2.0f);
    r.band (1, "fLo", 40.0f);
    r.band (1, "fHi", 16000.0f);
    r.band (1, schema::band::model, (float) (control ? pr.to : pr.from));
    r.band (1, "thresh", -30.0f);
    r.band (1, "range", 24.0f);
    r.band (1, "ratio", 8.0f);
    r.band (1, "attack", 1.0f);
    r.band (1, "release", 50.0f);
    r.band (1, schema::band::dynDir, pr.precisionUp ? 1.0f : 0.0f);
    r.band (1, schema::band::fetRatio, 0.0f);
    r.band (1, schema::band::fetAttack, 250.0f);
    r.band (1, schema::band::fetRelease, 250.0f);
    r.band (1, schema::band::modelColour, 0.0f);
    r.band (1, "makeup", o.makeup);
    r.band (1, "mix", (float) (o.mix * 100.0));
    if (o.layout != 0) r.band (1, schema::band::stereoMode, o.layout == 1 ? 0.0f : 4.0f);
    if (o.overlap == 1)
    {
        r.band (2, "fLo", 300.0f);
        r.band (2, "fHi", 3000.0f);
        r.band (2, "thresh", -40.0f);
        r.band (2, "ratio", 4.0f);
    }

    const long t0 = snapToBlock (std::lround (1.0 * fs), block);   // SPEC 10.2: events from 1 s
    const long ms5 = std::lround (0.005 * fs);
    std::vector<Event> ev;
    const float to = (float) pr.to, from = (float) pr.from;
    Outcome out;
    switch (scenario)
    {
        case 1:   // L1: the switch alone
            if (! control) ev.push_back ({ t0, schema::band::model, to });
            out.first = out.last = t0;
            break;
        case 2:   // L2: switch and Range 24 -> 3 in the same block
            if (! control) ev.push_back ({ t0, schema::band::model, to });
            ev.push_back ({ t0, "range", 3.0f });
            out.first = out.last = t0;
            break;
        case 3:   // L3: Range 24 -> 3, the switch 5 ms later
        {
            const long ts = snapToBlock (t0 + ms5, block);
            ev.push_back ({ t0, "range", 3.0f });
            if (! control) ev.push_back ({ ts, schema::band::model, to });
            out.first = t0; out.last = ts;
            break;
        }
        case 4:   // L4: Range changed 0.1 s before the switch (destination inactive)
        {
            const long tr = snapToBlock (t0 - std::lround (0.1 * fs), block);
            ev.push_back ({ tr, "range", 3.0f });
            if (! control) ev.push_back ({ t0, schema::band::model, to });
            out.first = control ? t0 : t0; out.last = t0;
            break;
        }
        case 5:   // L5: five switches 5 ms apart, ending on the destination
        default:
        {
            long t = t0;
            for (int k = 0; k < 5; ++k)
            {
                t = snapToBlock (t0 + k * ms5, block);
                if (! control) ev.push_back ({ t, schema::band::model, (k % 2 == 0) ? to : from });
            }
            out.first = t0; out.last = t;
            break;
        }
    }
    for (const auto& e : ev)
    {
        if (e.suffix == schema::band::model) out.switches.push_back ({ e.at, (BandModel) (int) e.value });
        else if (e.suffix == "range") out.ranges.push_back ({ e.at, (double) e.value });
    }
    const auto byTime = [] (const auto& a, const auto& b) { return a.first < b.first; };
    std::stable_sort (out.switches.begin(), out.switches.end(), byTime);
    std::stable_sort (out.ranges.begin(), out.ranges.end(), byTime);
    const auto in = toneBuf (fs, r.ch, (double) (out.last + std::lround (0.55 * fs)) / fs, -6.0);
    out.g = wetDb (r.render (in, block, ev, &out.level), o.mix, o.makeup);
    return out;
}

/** Replay (SPEC 10.2, added after the first run; see there): the band's model gain rebuilt from
    standalone cores. Each segment after a switch is a fresh core of the destination model, primed at
    the reduction the switch carries in (as DynamicsCore::switchModel does) and fed the recorded model
    input of band 1 lane 0 with the same Range events. Returns the replayed model gain (dB, NaN
    outside the switches) and, in `ownSteps`, the largest step the destination models take on their
    own: within each segment, and from the primed point to the first sample. The jump between the
    source's and the destination's gain at a switch is not counted: the carry fades it (I3). */
std::vector<double> replayModels (const Outcome& s, const Pair& pr, double fs, int block, long w1, double& ownSteps)
{
    std::vector<double> out (s.g.size(), std::numeric_limits<double>::quiet_NaN());
    ownSteps = 0.0;
    const auto rangeAt = [&] (long i) { double r = 24.0; for (const auto& e : s.ranges) if (e.first <= i) r = e.second; return r; };
    // Events that share a block start apply together: the last one counts, and none if the model
    // is then unchanged.
    std::vector<std::pair<long, BandModel>> sw;
    BandModel current = pr.from;
    for (size_t k = 0; k < s.switches.size(); ++k)
    {
        if (k + 1 < s.switches.size() && s.switches[k + 1].first == s.switches[k].first) continue;
        if (s.switches[k].second == current) { if (! sw.empty() && sw.back().first == s.switches[k].first) sw.pop_back(); continue; }
        sw.push_back (s.switches[k]);
        current = s.switches[k].second;
    }
    if (sw.empty()) return out;
    BandModel source = pr.from;
    double reduction = std::max (0.0, -s.g[(size_t) sw.front().first - 1]);   // the source's reduction
    for (size_t k = 0; k < sw.size(); ++k)
    {
        const long t = sw[k].first;
        const long end = k + 1 < sw.size() ? sw[k + 1].first : std::min (w1, (long) s.g.size());
        const BandModel to = sw[k].second;
        const bool fromUp = source == BandModel::Precision && pr.precisionUp;
        const bool toUp = to == BandModel::Precision && pr.precisionUp;
        const double amount = fromUp ? 0.0 : reduction;
        const double primed = toUp ? 0.0 : amount;
        dsp::FetCore fet;
        dsp::OptoCore opto;
        dsp::GrSmoother sm;
        const auto setRange = [&] (long i)
        {
            fet.setParameters (0, 250.0, 250.0, -30.0, rangeAt (i));
            opto.setParameters (false, -30.0, rangeAt (i));
        };
        fet.prepare (fs);
        opto.prepare (fs);
        setRange (0);
        setRange (t);
        fet.reset(); fet.prime (primed); fet.continueRangeFrom (primed);
        opto.reset(); opto.prime (primed); opto.continueRangeFrom (primed);
        sm.setTimes (1.0, 50.0, fs);
        sm.prime (primed);
        double prev = -primed;
        for (long i = t; i < end; ++i)
        {
            if (i != t && i % block == 0) setRange (i);
            const float lv = s.level[(size_t) i];
            double g = 0.0;
            switch (to)
            {
                case BandModel::FetClassic:  g = -fet.tick ((double) lv); break;
                case BandModel::OptoLeveler: g = -opto.tick ((double) lv); break;
                case BandModel::Precision:
                default:                     g = (toUp ? 1.0 : -1.0) * (double) sm.tick (lv); break;   // Up: mirror image
            }
            out[(size_t) i] = g;
            ownSteps = std::max (ownSteps, std::abs (g - prev));
            prev = g;
        }
        reduction = std::max (0.0, -prev);
        source = to;
    }
    return out;
}
} // namespace

TEST_CASE ("M3-A round 2 C9: model switch and Range lifecycle, every direction", "[m3a][plugin][correction][round2][lifecycle]")
{
    int k = 0, failures = 0, cases = 0, ballistic = 0;
    for (const double fs : kRates)
        for (const int block : kBlockSizes)
            for (const auto& pr : kPairs)
                for (int scenario = 1; scenario <= 5; ++scenario, ++k)
                {
                    const auto o = optionsFor (k);
                    const auto s = runLifecycle (pr, scenario, o, fs, block, false);
                    const auto c = runLifecycle (pr, scenario, o, fs, block, true);
                    ++cases;
                    const long w0 = s.first - std::lround (0.001 * fs), w1 = s.last + std::lround (0.06 * fs);
                    bool finite = true;
                    for (double v : s.g) finite = finite && std::isfinite (v);
                    const double step = maxStep (s.g, w0, w1), cstep = maxStep (c.g, w0, w1);
                    const bool upSide = pr.precisionUp;
                    const double carrySlope = upSide ? 24.0 / (dsp::kDirectionCarrySeconds * fs) : 0.0;
                    const bool i3 = step <= cstep + carrySlope + 0.05;
                    // I3b (post hoc, SPEC 10.2): when I3 fails, the band is replayed from standalone
                    // cores. Valid when the replay matches the band once the carry has ended; then the
                    // step may be as large as the destination models' own steps.
                    double ownSteps = 0.0, residual = 0.0;
                    bool replayValid = false, i3b = false;
                    if (! i3)
                    {
                        const auto rp = replayModels (s, pr, fs, block, w1, ownSteps);
                        const long m0 = s.last + std::lround (dsp::kDirectionCarrySeconds * fs) + block + 2;
                        for (long i = m0; i < w1 && i < (long) rp.size(); ++i)
                            if (std::isfinite (rp[(size_t) i])) residual = std::max (residual, std::abs (rp[(size_t) i] - s.g[(size_t) i]));
                        replayValid = m0 < w1 && residual <= 1.0e-3;
                        i3b = replayValid && step <= std::max (cstep, ownSteps) + carrySlope + 0.05;
                        if (i3b) ++ballistic;
                    }
                    // I2: FET / Opto destination keeps within the Range from 25 ms after the later event.
                    const double rangeNow = (scenario >= 2 && scenario <= 4) ? 3.0 : 24.0;
                    double over = 0.0;
                    if (pr.to != BandModel::Precision)
                        for (long i = s.last + std::lround (0.025 * fs); i < (long) s.g.size(); ++i) over = std::max (over, -s.g[(size_t) i] - rangeNow);
                    const bool i2 = over <= 0.01;
                    const long e0 = s.last + std::lround (0.4 * fs), e1 = s.last + std::lround (0.5 * fs);
                    const double offset = mean (s.g, e0, e1) - mean (c.g, e0, e1);
                    const bool i4 = pr.to == BandModel::OptoLeveler || std::abs (offset) <= 0.05;
                    const bool ok = finite && i2 && (i3 || i3b) && i4;
                    if (! ok || ! i3 || (k % 40) == 0)
                    {
                        ++failures;   // counted only for failures below
                        if (ok) --failures;
                        WARN ((ok ? "C9 " : "C9 FAIL ") << fs << " Hz, block " << block << ", " << modelName (pr.from)
                              << (pr.from == BandModel::Precision && pr.precisionUp ? " Up" : "") << " -> " << modelName (pr.to)
                              << (pr.to == BandModel::Precision && pr.precisionUp ? " Up" : "") << ", L" << scenario << ", "
                              << (o.overlap ? "Blend" : "Stack") << ", mix " << o.mix * 100 << " %, makeup " << o.makeup << " dB, "
                              << (o.layout == 0 ? "mono" : o.layout == 1 ? "stereo" : "M/S") << ": finite " << finite << "; step " << step
                              << " dB (control " << cstep << ", allowed " << cstep + carrySlope + 0.05 << "); over Range " << over
                              << " dB; offset 0.4-0.5 s " << offset << " dB"
                              << (i3 ? "" : (replayValid ? (i3b ? "; I3b: destination's own ballistics" : "; I3b FAIL") : "; replay INVALID"))
                              << (i3 ? "" : "; replay own step ") << (i3 ? std::string() : std::to_string (ownSteps))
                              << (i3 ? "" : ", residual ") << (i3 ? std::string() : std::to_string (residual)));
                    }
                    CHECK (finite);
                    CHECK (i2);
                    CHECK ((i3 || i3b));
                    CHECK (i4);
                }
    WARN ("C9: " << cases << " cases, " << failures << " failing; " << ballistic
          << " fail I3 (frozen control) and are classified by the replay as the destination model's own ballistics (I3b)");
}

TEST_CASE ("M3-A round 2 C9 probe (diagnostic, not a gate)", "[.c9probe]")
{
    const char* env = std::getenv ("TL_C9_PROBE");   // "pair scenario block", e.g. "0 4 1"
    if (env == nullptr) return;
    int pi = 0, sc = 1, block = 1;
    std::sscanf (env, "%d %d %d", &pi, &sc, &block);
    const Options o { 0, 1.0, 0.0f, 0 };
    const double fs = 48000.0;
    const auto s = runLifecycle (kPairs[pi], sc, o, fs, block, false);
    const auto c = runLifecycle (kPairs[pi], sc, o, fs, block, true);
    for (long i = s.first - 10; i < s.last + 60; ++i)
        std::printf ("%ld %.4f %.4f\n", i - s.first, s.g[(size_t) i], c.g[(size_t) i]);
}
