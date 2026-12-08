// M3-A layers 2 and 3: the FET Classic and Opto Leveler models inside a band and inside the plugin
// (docs/dsp/m3-analog/SPEC.md section 8, tests 6-13). Measurements that the SPEC asks to report are
// printed with WARN so they reach the evidence log; the criteria are CHECKs.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <complex>
#include <functional>
#include <memory>
#include <vector>

#include "ParameterSchema.h"
#include "PresetManager.h"
#include "dsp/AnalogModels.h"
#include "support/AllocationCounter.h"
#include "support/DspTestSupport.h"
#include "support/OfflineRenderer.h"

using namespace tl;
using namespace tl::test;
using tl::dsp::BandModel;
using tl::dsp::FetCore;
using tl::dsp::OptoCore;

namespace
{
constexpr double kFs = 48000.0;
constexpr double kPiD = 3.14159265358979323846;

double dbToLin (double db) { return std::pow (10.0, db / 20.0); }

/** One processor with `bands` bands (slot defaults), prepared at 48 kHz. */
struct Rig
{
    std::unique_ptr<PluginProcessor> proc = std::make_unique<PluginProcessor>();
    OfflineRenderer renderer { *proc };
    Layout layout;

    explicit Rig (int bands = 1, Layout l = { 1, 0 }) : layout (l)
    {
        for (int i = 0; i < bands; ++i) proc->getBandSlots().createBand();
    }
    void band (int slot, const char* suffix, float v) { setBand (*proc, slot, suffix, v); }
    void global (const char* id, float v) { setPlain (*proc, id, v); }
    void prepare (int maxBlock = 512) { REQUIRE (renderer.prepare (kFs, maxBlock, layout)); }

    /** Renders `in`; fills `requested` / `applied` (linear gains of band `slot`, lane 0) if given. */
    juce::AudioBuffer<float> render (const juce::AudioBuffer<float>& in, std::vector<float>* requested = nullptr,
                                     std::vector<float>* applied = nullptr, std::vector<int> blocks = { 1, 37, 128, 512 },   // SPEC 8: cycled for plugin-level tests
                                     const OfflineRenderer::BlockHook& hook = {}, int slot = 1)
    {
        const int n = in.getNumSamples();
        dsp::GainTrace tr, ap;
        if (requested != nullptr)
        {
            requested->assign ((size_t) n, 1.0f);
            tr.data[slot - 1][0] = requested->data();
            tr.capacity = n;
            proc->getEngine().setGainTrace (&tr);
        }
        if (applied != nullptr)
        {
            applied->assign ((size_t) n, 1.0f);
            ap.data[slot - 1][0] = applied->data();
            ap.capacity = n;
            proc->getEngine().setAppliedGainTrace (&ap);
        }
        auto out = renderer.render (in, nullptr, blocks, false, hook);
        proc->getEngine().setGainTrace (nullptr);
        proc->getEngine().setAppliedGainTrace (nullptr);
        return out;
    }
};

juce::AudioBuffer<float> tone (double f, const std::vector<std::pair<double, double>>& segs, int channels = 1)
{
    long total = 0;
    for (auto& s : segs) total += std::lround (s.first * kFs);
    juce::AudioBuffer<float> b (channels, (int) total);
    long i = 0;
    for (auto [sec, db] : segs)
    {
        const double a = std::isfinite (db) ? dbToLin (db) : 0.0;
        for (long k = 0; k < std::lround (sec * kFs); ++k, ++i)
            for (int c = 0; c < channels; ++c)
                b.setSample (c, (int) i, (float) (a * std::sin (2.0 * kPiD * f * (double) i / kFs)));
    }
    return b;
}

double rmsDb (const juce::AudioBuffer<float>& b, int ch, int from, int len)
{
    double e = 0.0;
    for (int i = from; i < from + len; ++i) e += (double) b.getSample (ch, i) * b.getSample (ch, i);
    return 10.0 * std::log10 (std::max (e / len, 1.0e-30));
}

std::vector<double> toDb (const std::vector<float>& g)
{
    std::vector<double> r (g.size());
    for (size_t i = 0; i < g.size(); ++i) r[i] = -20.0 * std::log10 (std::max ((double) g[i], 1.0e-9));   // reduction, >= 0
    return r;
}

double mean (const std::vector<double>& v, long from, long len)
{
    double s = 0.0;
    for (long i = from; i < from + len; ++i) s += v[(size_t) i];
    return s / (double) len;
}

/** Static reduction of a feedback stage (as in the core tests). */
double staticReduction (double q, double k, double w)
{
    double lo = 0.0, hi = std::max (0.0, q) + w + 1.0;
    for (int i = 0; i < 200; ++i)
    {
        const double mid = 0.5 * (lo + hi);
        if (k * dsp::analog::softKnee (q - mid, w) - mid > 0.0) lo = mid; else hi = mid;
    }
    return 0.5 * (lo + hi);
}

/** Magnitudes (linear, of a sine of amplitude 1 -> 0.5 bin height with a Hann window) at bins. */
std::vector<double> spectrum (const juce::AudioBuffer<float>& b, int ch, int from, int n)
{
    std::vector<std::complex<double>> a ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPiD * i / n);
        a[(size_t) i] = w * (double) b.getSample (ch, from + i);
    }
    fftInPlace (a);
    std::vector<double> m ((size_t) n / 2);
    for (int i = 0; i < n / 2; ++i) m[(size_t) i] = std::abs (a[(size_t) i]) / (0.25 * n);
    return m;
}

double binDb (const std::vector<double>& m, double f, int n)
{
    const int k = (int) std::lround (f * n / kFs);
    double peak = 0.0;
    for (int i = std::max (0, k - 2); i <= std::min ((int) m.size() - 1, k + 2); ++i) peak = std::max (peak, m[(size_t) i]);
    return 20.0 * std::log10 (std::max (peak, 1.0e-12));
}

/** One wide band (40 Hz - 16 kHz) on model `m` with colour `colour` %; a 1 kHz tone sees ~unity
    band and detector responses there. */
void wideModelBand (Rig& r, BandModel m, float threshold, float colour, int fetRatio = 0)
{
    r.band (1, "fLo", 40.0f);
    r.band (1, "fHi", 16000.0f);
    r.band (1, schema::band::model, (float) m);
    r.band (1, "thresh", threshold);
    r.band (1, "range", 40.0f);
    r.band (1, schema::band::fetRatio, (float) fetRatio);
    r.band (1, schema::band::modelColour, colour);
}

void setAllModelParams (Rig& r, int slot)
{
    r.band (slot, schema::band::fetRatio, 3.0f);
    r.band (slot, schema::band::fetAttack, 20.0f);
    r.band (slot, schema::band::fetRelease, 1100.0f);
    r.band (slot, schema::band::optoMode, 1.0f);
    r.band (slot, schema::band::modelColour, 100.0f);
}
} // namespace

// ================================================================================================
// Layer 2: band adapter
// ================================================================================================

TEST_CASE ("M3-A band 6: integrated FET timing through a 300-3000 Hz band on a 1 kHz tone", "[m3a][band]")
{
    const auto attackT63 = [] (int ratioIndex, float attackUs, float widthPercent)
    {
        Rig r;
        r.band (1, "fLo", 300.0f);
        r.band (1, "fHi", 3000.0f);
        r.band (1, "width", widthPercent);
        r.band (1, schema::band::model, (float) BandModel::FetClassic);
        r.band (1, schema::band::fetRatio, (float) ratioIndex);
        r.band (1, schema::band::fetAttack, attackUs);
        r.band (1, schema::band::modelColour, 0.0f);
        r.band (1, "thresh", -30.0f);
        r.band (1, "range", 40.0f);
        r.prepare();
        std::vector<float> g;
        r.render (tone (1000.0, { { 0.2, -40.0 }, { 0.2, -20.0 } }), &g);
        const auto db = toDb (g);
        const long s0 = std::lround (0.2 * kFs);
        const double fin = mean (db, (long) db.size() - 4800, 4800);
        long t = s0;
        while (t < (long) db.size() && db[(size_t) t] < 0.632 * fin) ++t;
        return std::pair<double, double> { (double) (t - s0 + 1) / kFs * 1000.0, fin };
    };

    double worst20 = 0.0;
    for (int r = 0; r < FetCore::kNumRatios; ++r) worst20 = std::max (worst20, attackT63 (r, 20.0f, 100.0f).first);
    const auto slow4 = attackT63 (0, 800.0f, 100.0f), slow20 = attackT63 (3, 800.0f, 100.0f);
    const auto wide = attackT63 (0, 800.0f, 200.0f);
    WARN ("Band FET attack (1 kHz sine, 300-3000 Hz band): worst t63 at 20 us " << worst20 << " ms; 800 us: 4:1 "
          << slow4.first << " ms (final " << slow4.second << " dB), 20:1 " << slow20.first << " ms (final " << slow20.second
          << " dB), ratio " << slow4.first / slow20.first << "; width 200 %: 4:1 " << wide.first << " ms (final "
          << wide.second << " dB)");
    // SPEC test 6 asks for these to be reported. Test 2's 0.25 ms / 3x-7x criteria are not met here
    // and cannot be on a 1 kHz tone: the instantaneous level of a sine reaches its first peak a
    // quarter period after the step, and the band and detector filters ring up over a similar time,
    // so the waveform (period 1 ms) masks the core's 0.02-0.23 ms times. EVIDENCE.md records that
    // part as a reported measurement. Guards: the band adds no more than one period to the core, and
    // the slow setting is not faster than the fast one.
    CHECK (worst20 <= 0.25 + 1.0);
    CHECK (slow4.first >= worst20);
    CHECK (std::abs (wide.second - slow4.second) < 1.0);

    const auto releaseTime = [] (float knob)
    {
        Rig r;
        r.band (1, "fLo", 300.0f);
        r.band (1, "fHi", 3000.0f);
        r.band (1, schema::band::model, (float) BandModel::FetClassic);
        r.band (1, schema::band::fetAttack, 20.0f);
        r.band (1, schema::band::fetRelease, knob);
        r.band (1, schema::band::modelColour, 0.0f);
        r.band (1, "thresh", -30.0f);
        r.band (1, "range", 40.0f);
        r.prepare();
        // 50 ms at the level that gives about 10 dB at the end of the hit, then silence.
        std::vector<float> g;
        r.render (tone (1000.0, { { 0.2, -100.0 }, { 0.05, -16.5 }, { 2.0, -INFINITY } }), &g);
        const auto db = toDb (g);
        const long s0 = std::lround (0.25 * kFs);
        const double start = db[(size_t) s0 - 1];
        long a = s0; while (db[(size_t) a] > start) ++a;
        const double target = start * 0.37;
        long b = a; while (b < (long) db.size() && db[(size_t) b] > target) ++b;
        return std::pair<double, double> { (double) (b - a) / kFs * 1000.0, start };
    };
    for (float knob : { 50.0f, 250.0f, 1100.0f })
    {
        const auto [ms, start] = releaseTime (knob);
        WARN ("Band FET release knob " << knob << " ms: from " << start << " dB to 37 % of it in " << ms << " ms");
        CHECK (ms >= 0.98 * knob);     // SPEC test 3, unpinned: within +5 % of the knob
        CHECK (ms <= 1.05 * knob);
    }
}

TEST_CASE ("M3-A band 7: requested and applied gains under Stack and Blend", "[m3a][band]")
{
    for (int overlap : { 0, 1 })
    {
        Rig r (2);
        r.band (1, "fLo", 200.0f);  r.band (1, "fHi", 2000.0f);
        r.band (2, "fLo", 800.0f);  r.band (2, "fHi", 6000.0f);
        r.band (1, schema::band::model, (float) BandModel::FetClassic);
        r.band (2, schema::band::model, (float) BandModel::OptoLeveler);
        for (int s : { 1, 2 }) { r.band (s, "thresh", -36.0f); r.band (s, schema::band::modelColour, 0.0f); }
        r.global (schema::global::overlapMode, (float) overlap);
        r.prepare();
        std::vector<float> req, app;
        const auto in = tone (1200.0, { { 1.5, -12.0 } });
        auto out = r.render (in, &req, &app);
        const auto rq = toDb (req), ap = toDb (app);
        const long from = std::lround (1.0 * kFs), len = std::lround (0.5 * kFs);
        WARN ((overlap == 0 ? "Stack" : "Blend") << ": FET band requested " << mean (rq, from, len) << " dB, applied "
                                                  << mean (ap, from, len) << " dB");
        if (overlap == 0)
            for (long i = 0; i < (long) rq.size(); ++i) REQUIRE (req[(size_t) i] == app[(size_t) i]);
        else
        {
            CHECK (mean (ap, from, len) <= mean (rq, from, len) + 1.0e-6);   // Blend only ever takes away reduction
            CHECK (mean (ap, from, len) > 0.0);
        }
        for (int i = 0; i < out.getNumSamples(); ++i) REQUIRE (std::isfinite (out.getSample (0, i)));
    }
}

// ================================================================================================
// Layer 3: plugin
// ================================================================================================

TEST_CASE ("M3-A plugin 8: Precision output is bit-identical whatever the model parameters hold", "[m3a][plugin]")
{
    const auto renderPrecision = [] (bool touchModelParams, Layout layout)
    {
        Rig r (3, layout);
        r.band (1, "thresh", -30.0f); r.band (2, "thresh", -36.0f); r.band (3, "thresh", -24.0f);
        r.band (2, "character", 40.0f);
        r.band (3, "lookahead", 3.0f);
        if (touchModelParams)
            for (int s : { 1, 2, 3 }) setAllModelParams (r, s);
        r.prepare();
        const auto in = makeNoise (layout.mainChannels, 96000, 7u, 0.5f);
        return r.render (in, nullptr, nullptr, { 128, 37, 512, 1, 300 });
    };
    for (auto layout : { Layout { 1, 0 }, Layout { 2, 0 } })
        CHECK (bitIdentical (renderPrecision (false, layout), renderPrecision (true, layout)));
}

TEST_CASE ("M3-A plugin 9: state migration, round trip, unknown fields and undo of a model change", "[m3a][plugin][state]")
{
    // A state written before M3-A (no model fields): every band loads as Precision, new fields at default.
    juce::MemoryBlock legacy;
    {
        PluginProcessor p;
        p.getBandSlots().createBand();
        setBand (p, 1, schema::band::model, (float) BandModel::OptoLeveler);   // must NOT survive the stripping below
        juce::MemoryBlock mb;
        p.getStateInformation (mb);
        auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        REQUIRE (xml != nullptr);
        for (int i = xml->getNumChildElements(); --i >= 0;)
        {
            auto* e = xml->getChildElement (i);
            const auto id = e->getStringAttribute ("id");
            for (auto* suffix : { "_model", "_fetRatio", "_fetAttack", "_fetRelease", "_optoMode", "_modelColour" })
                if (id.endsWith (suffix)) { xml->removeChildElement (e, true); break; }
        }
        juce::AudioProcessor::copyXmlToBinary (*xml, legacy);
    }
    PluginProcessor q;
    setBand (q, 1, schema::band::model, (float) BandModel::FetClassic);        // stale value in the instance
    q.setStateInformation (legacy.getData(), (int) legacy.getSize());
    for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
    {
        const auto raw = [&q, slot] (const char* s) { return q.getState().getRawParameterValue (schema::bandParamId (slot, s))->load(); };
        CHECK (raw (schema::band::model) == 0.0f);
        CHECK (raw (schema::band::fetRatio) == 0.0f);
        CHECK_THAT (raw (schema::band::fetAttack), Catch::Matchers::WithinRel (250.0f, 1e-5f));
        CHECK_THAT (raw (schema::band::fetRelease), Catch::Matchers::WithinRel (250.0f, 1e-5f));
        CHECK (raw (schema::band::optoMode) == 0.0f);
        CHECK_THAT (raw (schema::band::modelColour), Catch::Matchers::WithinRel (50.0f, 1e-5f));
    }

    // With the fields: a round trip keeps them, and an unknown future field is kept.
    {
        PluginProcessor p;
        p.getBandSlots().createBand();
        setBand (p, 1, schema::band::model, (float) BandModel::OptoLeveler);
        setBand (p, 1, schema::band::optoMode, 1.0f);
        setBand (p, 1, schema::band::fetAttack, 120.0f);
        juce::MemoryBlock mb;
        p.getStateInformation (mb);
        auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        auto* future = xml->createNewChildElement ("PARAM");
        future->setAttribute ("id", "b1_modelFuture");
        future->setAttribute ("value", "0.5");
        juce::MemoryBlock withFuture;
        juce::AudioProcessor::copyXmlToBinary (*xml, withFuture);

        PluginProcessor r;
        r.setStateInformation (withFuture.getData(), (int) withFuture.getSize());
        CHECK (r.getState().getRawParameterValue ("b1_model")->load() == 2.0f);
        CHECK (r.getState().getRawParameterValue ("b1_optoMode")->load() == 1.0f);
        CHECK_THAT (r.getState().getRawParameterValue ("b1_fetAttack")->load(), Catch::Matchers::WithinRel (120.0f, 1e-4f));
        juce::MemoryBlock again;
        r.getStateInformation (again);
        CHECK (juce::AudioProcessor::getXmlFromBinary (again.getData(), (int) again.getSize())->toString().contains ("b1_modelFuture"));
    }

    // Undo / redo of a model change (one gesture, as the inspector's combo makes).
    {
        PluginProcessor p;
        auto& slots = p.getBandSlots();
        REQUIRE (slots.createBand() == 1);
        auto* prm = p.getState().getParameter ("b1_model");
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 ((float) BandModel::FetClassic));
        prm->endChangeGesture();
        CHECK (p.getState().getRawParameterValue ("b1_model")->load() == 1.0f);
        REQUIRE (slots.undoLast());
        CHECK (p.getState().getRawParameterValue ("b1_model")->load() == 0.0f);
        REQUIRE (slots.redoLast());
        CHECK (p.getState().getRawParameterValue ("b1_model")->load() == 1.0f);
    }
}

TEST_CASE ("M3-A plugin 10: model switches are click-free and nothing allocates", "[m3a][plugin][allocation]")
{
    // A steady tone held in compression while the model changes every 0.5 s. Settings where the
    // three models' static curves are close (Precision 4:1 / 6 dB knee, FET 4:1, Opto Compress), so
    // what is measured is the switch itself, not a new target being reached.
    Rig r;
    wideModelBand (r, BandModel::Precision, -30.0f, 50.0f);
    r.band (1, "ratio", 4.0f);
    r.band (1, "knee", 6.0f);
    r.band (1, "attack", 5.0f);
    r.band (1, "release", 150.0f);
    r.band (1, schema::band::fetAttack, 800.0f);
    r.prepare();

    const auto in = tone (1000.0, { { 4.0, -18.0 } });
    std::vector<float> g;
    int block = 0;
    const int perSwitch = (int) (0.5 * kFs / 128);
    const BandModel sequence[] { BandModel::Precision, BandModel::FetClassic, BandModel::OptoLeveler, BandModel::Precision,
                                 BandModel::OptoLeveler, BandModel::FetClassic, BandModel::Precision, BandModel::FetClassic };
    resetAllocationCount();
    r.render (in, &g, nullptr, { 128 }, [&] (int index, PluginProcessor& p)
    {
        block = index;
        if (index % perSwitch == 0)
            setBand (p, 1, schema::band::model, (float) sequence[(index / perSwitch) % 8]);
    });
    (void) block;
#if TL_TEST_MALLOC_INTERPOSED
    CHECK (allocationCount() == 0);
#endif
    double worstStep = 0.0;
    const auto db = toDb (g);
    for (size_t i = (size_t) (0.3 * kFs); i + 1 < db.size(); ++i) worstStep = std::max (worstStep, std::abs (db[i + 1] - db[i]));
    WARN ("Model switching on a steady -18 dBFS tone: largest sample-to-sample band gain step " << worstStep << " dB");
    CHECK (worstStep < 0.5);

    // 8 model bands, automated, no allocation.
    Rig eight (8, { 2, 0 });
    for (int s = 1; s <= 8; ++s)
    {
        eight.band (s, schema::band::model, (float) (s % 2 == 0 ? BandModel::FetClassic : BandModel::OptoLeveler));
        eight.band (s, "thresh", -40.0f);
    }
    eight.prepare();
    resetAllocationCount();
    const auto noise = makeNoise (2, 48000, 3u, 0.5f);
    auto out = eight.render (noise, nullptr, nullptr, { 128, 37, 512, 1 }, [] (int index, PluginProcessor& p)
    {
        setBand (p, 1 + index % 8, schema::band::fetRelease, (float) (50 + (index * 37) % 1000));
        setBand (p, 1 + (index + 3) % 8, schema::band::modelColour, (float) ((index * 13) % 100));
        if (index % 50 == 0) setBand (p, 1 + (index / 50) % 8, schema::band::model, (float) ((index / 50) % 3));
    });
#if TL_TEST_MALLOC_INTERPOSED
    CHECK (allocationCount() == 0);
#endif
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < out.getNumSamples(); ++i) REQUIRE (std::isfinite (out.getSample (c, i)));
}

TEST_CASE ("M3-A plugin 11: model colour harmonics, IMD, aliasing, DC and silence", "[m3a][plugin][colour]")
{
    constexpr int kN = 32768;
    const auto hd = [] (BandModel m, double levelDb, float threshold, float makeup, float colour, double f = 1000.0)
    {
        Rig r;
        wideModelBand (r, m, threshold, colour);
        r.band (1, "makeup", makeup);
        r.prepare();
        const auto out = r.render (tone (f, { { 1.5, levelDb } }));
        return spectrum (out, 0, out.getNumSamples() - kN, kN);
    };
    const auto thd = [&] (const std::vector<double>& m, double f)
    {
        double e = 0.0;
        for (int h = 2; h <= 5; ++h) e += std::pow (dbToLin (binDb (m, f * h, kN)), 2.0);
        return 10.0 * std::log10 (std::max (e, 1.0e-24)) - binDb (m, f, kN);
    };

    // Harmonics rise with level (threshold high so the reduction does not change much).
    for (auto m : { BandModel::FetClassic, BandModel::OptoLeveler })
    {
        const double low = thd (hd (m, -24.0, -30.0, 0.0f, 100.0f), 1000.0);
        const double high = thd (hd (m, -3.0, -30.0, 0.0f, 100.0f), 1000.0);
        WARN ((m == BandModel::FetClassic ? "FET" : "Opto") << " colour 100 %: THD (H2..H5) at -24 dBFS " << low
                                                             << " dB, at -3 dBFS " << high << " dB");
        CHECK (high > low + 6.0);
    }
    // FET: with the band level held the same (makeup), deeper reduction drives more colour.
    {
        const double shallow = thd (hd (BandModel::FetClassic, -6.0, -12.0, 3.0f, 100.0f), 1000.0);
        const double deep = thd (hd (BandModel::FetClassic, -6.0, -36.0, 15.0f, 100.0f), 1000.0);
        WARN ("FET colour 100 %, -6 dBFS: THD with shallow reduction " << shallow << " dB, deep " << deep << " dB");
        CHECK (deep > shallow);
    }
    // Colour 0 %: no harmonics added beyond what the gain modulation makes (reported).
    WARN ("FET colour 0 %, -3 dBFS: THD " << thd (hd (BandModel::FetClassic, -3.0, -30.0, 0.0f, 0.0f), 1000.0) << " dB");

    // Two-tone IMD (1 k + 1.2 k, -12 dBFS each), reported.
    for (auto m : { BandModel::FetClassic, BandModel::OptoLeveler })
    {
        Rig r;
        wideModelBand (r, m, -30.0f, 100.0f);
        r.prepare();
        juce::AudioBuffer<float> in (1, std::lround (1.5 * kFs));
        for (int i = 0; i < in.getNumSamples(); ++i)
            in.setSample (0, i, (float) (dbToLin (-12.0) * (std::sin (2.0 * kPiD * 1000.0 * i / kFs) + std::sin (2.0 * kPiD * 1200.0 * i / kFs))));
        const auto out = r.render (in);
        const auto s = spectrum (out, 0, out.getNumSamples() - kN, kN);
        const double imd = 20.0 * std::log10 (dbToLin (binDb (s, 200.0, kN)) + dbToLin (binDb (s, 800.0, kN)) + dbToLin (binDb (s, 1400.0, kN)))
                           - binDb (s, 1000.0, kN);
        WARN ((m == BandModel::FetClassic ? "FET" : "Opto") << " two-tone IMD (200 + 800 + 1400 Hz products re 1 kHz): " << imd << " dB");
    }

    // Aliasing of a 7 kHz tone at -6 dBFS, colour 100 %: the largest component that is not a
    // harmonic (or DC), reported for the plugin.
    for (auto m : { BandModel::FetClassic, BandModel::OptoLeveler })
    {
        const auto s = hd (m, -6.0, -30.0, 0.0f, 100.0f, 7000.0);
        double worst = -300.0;
        for (int k = 20; k < kN / 2; ++k)
        {
            const double f = k * kFs / kN;
            bool harmonic = false;
            for (int h = 1; h <= 3; ++h) harmonic = harmonic || std::abs (f - 7000.0 * h) < 40.0;
            if (! harmonic) worst = std::max (worst, 20.0 * std::log10 (std::max (s[(size_t) k], 1.0e-12)));
        }
        WARN ((m == BandModel::FetClassic ? "FET" : "Opto") << " 7 kHz at -6 dBFS, colour 100 %: largest non-harmonic "
                                                             << worst - binDb (s, 7000.0, kN) << " dB re the tone");
    }

    // ADAA against the same curve without it, on the curve alone at drive 1 (the engine scales the
    // residue by the drive after the ADAA stage), in double precision so the float noise floor does
    // not hide the comparison. Levels: the SPEC's -6 dBFS and full scale.
    for (auto m : { BandModel::FetClassic, BandModel::OptoLeveler })
        for (double peakDb : { -6.0, 0.0 })
        {
            const auto curve = dsp::colourCurveFor (m);
            std::vector<std::complex<double>> with ((size_t) kN), without ((size_t) kN);
            double xPrev = 0.0, hPrev = curve.antiderivative (0.0);
            for (int i = 0; i < kN; ++i)
            {
                const double x = dbToLin (peakDb) * std::sin (2.0 * kPiD * 7000.0 * i / kFs);
                const double h = curve.antiderivative (x);
                const double w = 0.5 - 0.5 * std::cos (2.0 * kPiD * i / kN);
                with[(size_t) i] = w * (x + curve.adaa (x, xPrev, h, hPrev));
                without[(size_t) i] = w * (x + curve.residue (x));
                xPrev = x; hPrev = h;
            }
            const auto nonHarmonic = [&] (std::vector<std::complex<double>> a)
            {
                fftInPlace (a);
                double worst = -400.0, tone = 0.0;
                for (int k = 20; k < kN / 2; ++k)
                {
                    const double f = k * kFs / kN, mag = std::abs (a[(size_t) k]) / (0.25 * kN);
                    if (std::abs (f - 7000.0) < 40.0) tone = std::max (tone, mag);
                    bool harmonic = false;
                    for (int h = 1; h <= 3; ++h) harmonic = harmonic || std::abs (f - 7000.0 * h) < 40.0;
                    if (! harmonic) worst = std::max (worst, 20.0 * std::log10 (std::max (mag, 1.0e-20)));
                }
                return worst - 20.0 * std::log10 (tone);
            };
            const double a = nonHarmonic (with), b = nonHarmonic (without);
            WARN ((m == BandModel::FetClassic ? "FET" : "Opto") << " curve at " << peakDb << " dBFS, 7 kHz: largest non-harmonic with ADAA "
                                                                 << a << " dB, without " << b << " dB (re the tone)");
            CHECK (a <= b - 6.0);
        }

    // DC after the blocker, and silence in -> silence out exactly.
    for (auto m : { BandModel::FetClassic, BandModel::OptoLeveler })
    {
        Rig r;
        wideModelBand (r, m, -30.0f, 100.0f);
        r.prepare();
        const auto out = r.render (tone (220.0, { { 4.0, -3.0 } }));
        double dc = 0.0;
        const int from = out.getNumSamples() - 96000;
        for (int i = from; i < out.getNumSamples(); ++i) dc += out.getSample (0, i);
        dc = std::abs (dc / 96000.0);
        WARN ((m == BandModel::FetClassic ? "FET" : "Opto") << " DC after 4 s of 220 Hz at -3 dBFS: " << 20.0 * std::log10 (std::max (dc, 1.0e-12)) << " dBFS");
        CHECK (dc < dbToLin (-80.0));

        Rig z;
        wideModelBand (z, m, -60.0f, 100.0f);
        z.prepare();
        juce::AudioBuffer<float> silence (1, 48000);
        silence.clear();
        const auto o = z.render (silence);
        for (int i = 0; i < o.getNumSamples(); ++i) REQUIRE (o.getSample (0, i) == 0.0f);
    }
}

TEST_CASE ("M3-A plugin 12: static transfer through the plugin, and the integration matrix", "[m3a][plugin]")
{
    // One wide band, colour 0 %, a steady 1 kHz tone: output level against the core's static curve.
    const auto measure = [] (BandModel m, int fetRatio, bool limit, double levelDb)
    {
        Rig r;
        wideModelBand (r, m, -30.0f, 0.0f, fetRatio);
        r.band (1, schema::band::optoMode, limit ? 1.0f : 0.0f);
        r.band (1, schema::band::fetRelease, 250.0f);
        r.prepare();
        const auto in = tone (1000.0, { { 4.0, levelDb } });
        const auto out = r.render (in);
        const int from = in.getNumSamples() - 48000;
        return rmsDb (out, 0, from, 48000) - rmsDb (in, 0, from, 48000);
    };
    const double detDb = 20.0 * std::log10 (detectorGain (1000.0, 40.0, 16000.0, kFs));
    for (int ri = 0; ri < FetCore::kNumRatios; ++ri)
    {
        const double R = FetCore::kRatios[ri], W = FetCore::kKneeDb[ri], TR = -30.0 + FetCore::kThresholdOffsetDb[ri];
        for (double level : { TR + R * W / 2.0 + 6.0 - 20.0, -12.0 })
        {
            const double predicted = -staticReduction (level + detDb - TR, R - 1.0, W);
            const double got = measure (BandModel::FetClassic, ri, false, level);
            INFO ("FET ratio index " << ri << " level " << level << " predicted " << predicted << " got " << got);
            CHECK (std::abs (got - predicted) <= 1.0);
        }
        CHECK (std::abs (measure (BandModel::FetClassic, ri, false, TR - W / 2.0 - 3.0)) <= 0.01);
    }
    for (bool limit : { false, true })
    {
        const double R = limit ? OptoCore::kLimitRatio : OptoCore::kCompressRatio, W = limit ? OptoCore::kLimitKneeDb : OptoCore::kCompressKneeDb;
        const double predicted = -staticReduction (-12.0 + detDb + 30.0, R - 1.0, W);
        const double got = measure (BandModel::OptoLeveler, 0, limit, -12.0);
        INFO ("Opto " << (limit ? "Limit" : "Compress") << " predicted " << predicted << " got " << got);
        CHECK (std::abs (got - predicted) <= 1.0);
        CHECK (std::abs (measure (BandModel::OptoLeveler, 0, limit, -30.0 - W / 2.0 - 3.0)) <= 0.01);
    }

    // Integration matrix: finite, bounded, in-band reduction of at least half the predicted.
    struct Config { const char* name; int bands; bool overlap; bool blend; bool lowBand; float mix; int stereo; bool external; Layout layout; };
    const Config configs[] {
        { "1 band FET",                 1, false, false, false, 100.0f, 0, false, { 1, 0 } },
        { "8 adjacent mixed",           8, false, false, false, 100.0f, 0, false, { 2, 0 } },
        { "8 overlapping Stack",        8, true,  false, false, 100.0f, 0, false, { 2, 0 } },
        { "8 overlapping Blend",        8, true,  true,  false, 100.0f, 0, false, { 2, 0 } },
        { "40-120 Hz band",             1, false, false, true,  100.0f, 0, false, { 1, 0 } },
        { "mix 50 %",                   3, false, false, false, 50.0f,  0, false, { 2, 0 } },
        { "Mid/Side",                   3, false, false, false, 100.0f, 4, false, { 2, 0 } },
        { "Left/Right",                 3, false, false, false, 100.0f, 1, false, { 2, 0 } },
        { "external sidechain (forced Main)", 3, false, false, false, 100.0f, 0, true, { 2, 2 } },
    };
    for (const auto& cfg : configs)
    {
        INFO (cfg.name);
        Rig r (cfg.bands, cfg.layout);
        r.global (schema::global::overlapMode, cfg.blend ? 1.0f : 0.0f);
        for (int s = 1; s <= cfg.bands; ++s)
        {
            const float lo = cfg.lowBand ? 40.0f : (cfg.bands == 1 ? 300.0f : 60.0f * std::pow (2.0f, (float) (s - 1)));
            const float hi = cfg.lowBand ? 120.0f : (cfg.bands == 1 ? 3000.0f : lo * (cfg.overlap ? 3.0f : 2.0f));
            r.band (s, "fLo", lo);
            r.band (s, "fHi", hi);
            r.band (s, schema::band::model, (float) (s % 2 == 1 ? BandModel::FetClassic : BandModel::OptoLeveler));
            r.band (s, "thresh", -30.0f);
            r.band (s, "range", 40.0f);
            r.band (s, "mix", cfg.mix);
            r.band (s, "stereoMode", (float) cfg.stereo);
            r.band (s, "scSource", cfg.external ? 1.0f : 0.0f);
        }
        r.prepare();
        const double f = cfg.lowBand ? 70.0 : (cfg.bands == 1 ? 1000.0 : 85.0);   // inside band 1 (FET)
        const auto in = tone (f, { { 2.0, -10.0 } }, cfg.layout.mainChannels);
        juce::AudioBuffer<float> sc;
        const auto out = cfg.external ? [&]
        {
            sc.setSize (cfg.layout.sidechainChannels, in.getNumSamples());
            sc.clear();                                       // a silent sidechain: forced Main must still compress
            return r.renderer.render (in, &sc, { 128, 37, 512 });
        }() : r.render (in, nullptr, nullptr, { 128, 37, 512 });

        double peakIn = 0.0, peakOut = 0.0;
        for (int c = 0; c < out.getNumChannels(); ++c)
            for (int i = 0; i < out.getNumSamples(); ++i)
            {
                REQUIRE (std::isfinite (out.getSample (c, i)));
                peakOut = std::max (peakOut, (double) std::abs (out.getSample (c, i)));
                peakIn = std::max (peakIn, (double) std::abs (in.getSample (c, i)));
            }
        CHECK (peakOut <= peakIn * dbToLin (6.0));

        // Predicted reduction of the FET band 1 at 4:1 (offset 0, knee 6) with the band-filtered level.
        // Mix is linear: the wet share is reduced, the dry share is not.
        const double wet = cfg.mix / 100.0, full = staticReduction (-10.0 + 30.0, 3.0, 6.0);
        const double predicted = -20.0 * std::log10 ((1.0 - wet) + wet * dbToLin (-full));
        const int from = in.getNumSamples() - 24000;
        const double reduction = rmsDb (in, 0, from, 24000) - rmsDb (out, 0, from, 24000);
        WARN (cfg.name << ": in-band reduction " << reduction << " dB (static prediction " << predicted << " dB)");
        CHECK (reduction >= 0.5 * predicted * (cfg.stereo == 4 ? 0.5 : 1.0));
    }
}

TEST_CASE ("M3-A plugin 13: latency does not depend on the model, and model gains stay aligned", "[m3a][plugin]")
{
    const auto latencyFor = [] (BandModel m)
    {
        Rig r (2);
        r.band (1, "lookahead", 5.0f);
        r.band (2, "lookahead", 2.0f);
        r.band (1, schema::band::model, (float) m);
        r.prepare();
        return r.proc->getLatencySamples();
    };
    const int precision = latencyFor (BandModel::Precision);
    CHECK (precision > 0);
    CHECK (latencyFor (BandModel::FetClassic) == precision);
    CHECK (latencyFor (BandModel::OptoLeveler) == precision);

    // Alignment: band 1 on FET with 5 ms lookahead set. The reduction must not start before the
    // delayed burst reaches the band (no lead), and must start within 1 ms of it.
    Rig r;
    wideModelBand (r, BandModel::FetClassic, -30.0f, 0.0f);
    r.band (1, "lookahead", 5.0f);
    r.band (1, schema::band::fetAttack, 20.0f);
    r.prepare();
    const int latency = r.proc->getLatencySamples();
    std::vector<float> g;
    r.render (tone (1000.0, { { 0.5, -INFINITY }, { 0.2, -6.0 } }), &g);
    const long onset = std::lround (0.5 * kFs) + latency;
    long first = 0;
    while (first < (long) g.size() && g[(size_t) first] >= 1.0f) ++first;
    WARN ("FET band with 5 ms lookahead set: latency " << latency << " samples, reduction starts at " << first
                                                       << " (delayed onset " << onset << ")");
    CHECK (first >= onset);
    CHECK (first <= onset + 48);
}

TEST_CASE ("M3-A plugin: presets, deterministic start, bypass and other sample rates", "[m3a][plugin][state]")
{
    // Starter presets predate the model fields: loading one over a FET band restores Precision.
    {
        PluginProcessor p;
        p.getBandSlots().createBand();
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("tl_m3a_presets");
        dir.deleteRecursively();
        PresetManager presets (p, dir);
        setBand (p, 1, schema::band::model, (float) BandModel::FetClassic);
        setBand (p, 1, schema::band::modelColour, 90.0f);
        REQUIRE (presets.saveUser ("m3a model").wasOk());

        const auto list = presets.list();
        REQUIRE (! list.empty());
        REQUIRE (list.front().builtIn);
        REQUIRE (presets.load (list.front()).wasOk());
        for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
            CHECK (p.getState().getRawParameterValue (schema::bandParamId (slot, schema::band::model))->load() == 0.0f);

        REQUIRE (presets.loadByName ("m3a model").wasOk());
        CHECK (p.getState().getRawParameterValue ("b1_model")->load() == 1.0f);
        CHECK_THAT (p.getState().getRawParameterValue ("b1_modelColour")->load(), Catch::Matchers::WithinRel (90.0f, 1e-4f));
        dir.deleteRecursively();
    }

    // Two fresh instances with the same model settings render identically (deterministic start).
    const auto renderModels = []
    {
        Rig r (3, { 2, 0 });
        r.band (1, schema::band::model, (float) BandModel::FetClassic);
        r.band (2, schema::band::model, (float) BandModel::OptoLeveler);
        for (int s = 1; s <= 3; ++s) r.band (s, "thresh", -36.0f);
        r.prepare();
        return r.render (makeNoise (2, 48000, 11u, 0.5f));
    };
    CHECK (bitIdentical (renderModels(), renderModels()));

    // Bypass with model bands: the dry signal, delayed by the reported latency.
    {
        Rig r (2, { 1, 0 });
        r.band (1, schema::band::model, (float) BandModel::FetClassic);
        r.band (2, schema::band::model, (float) BandModel::OptoLeveler);
        r.band (1, "lookahead", 2.0f);
        r.prepare();
        const auto in = makeNoise (1, 24000, 5u, 0.5f);
        const auto out = r.renderer.render (in, nullptr, { 128 }, true);
        const int lat = r.proc->getLatencySamples();
        for (int i = lat; i < in.getNumSamples(); ++i) REQUIRE (out.getSample (0, i) == in.getSample (0, i - lat));
    }

    // 44.1 and 96 kHz: static reduction at the band centre and the FET release time follow the
    // same calibration as at 48 kHz.
    for (double fs : { 44100.0, 96000.0 })
    {
        INFO ("fs " << fs);
        const auto sine = [fs] (double f, double seconds, double peakDb)
        {
            juce::AudioBuffer<float> b (1, (int) std::lround (seconds * fs));
            for (int i = 0; i < b.getNumSamples(); ++i) b.setSample (0, i, (float) (dbToLin (peakDb) * std::sin (2.0 * kPiD * f * i / fs)));
            return b;
        };
        for (auto m : { BandModel::FetClassic, BandModel::OptoLeveler })
        {
            Rig r;
            wideModelBand (r, m, -30.0f, 0.0f);
            REQUIRE (r.renderer.prepare (fs, 512, r.layout));
            const auto in = sine (1000.0, 4.0, -12.0);
            const auto out = r.renderer.render (in, nullptr, { 1, 37, 128, 512 });
            const int len = (int) fs, from = in.getNumSamples() - len;
            double ei = 0.0, eo = 0.0;
            for (int i = from; i < from + len; ++i) { ei += (double) in.getSample (0, i) * in.getSample (0, i); eo += (double) out.getSample (0, i) * out.getSample (0, i); }
            const double got = 10.0 * std::log10 (eo / ei);
            const double detDb = 20.0 * std::log10 (detectorGain (1000.0, 40.0, 16000.0, fs));
            const double R = m == BandModel::FetClassic ? FetCore::kRatios[0] : OptoCore::kCompressRatio;
            const double W = m == BandModel::FetClassic ? FetCore::kKneeDb[0] : OptoCore::kCompressKneeDb;
            const double predicted = -staticReduction (-12.0 + detDb + 30.0, R - 1.0, W);
            WARN ((m == BandModel::FetClassic ? "FET" : "Opto") << " at " << fs << " Hz: static " << got << " dB, predicted " << predicted << " dB");
            CHECK (std::abs (got - predicted) <= 1.0);
        }
        {
            Rig r;
            wideModelBand (r, BandModel::FetClassic, -30.0f, 0.0f);
            r.band (1, schema::band::fetAttack, 20.0f);
            r.band (1, schema::band::fetRelease, 250.0f);
            REQUIRE (r.renderer.prepare (fs, 512, r.layout));
            auto in = sine (1000.0, 2.25, -16.5);
            const int hitStart = (int) std::lround (0.2 * fs), hitEnd = (int) std::lround (0.25 * fs);
            for (int i = 0; i < in.getNumSamples(); ++i) if (i < hitStart || i >= hitEnd) in.setSample (0, i, 0.0f);
            std::vector<float> g ((size_t) in.getNumSamples(), 1.0f);
            dsp::GainTrace tr;
            tr.data[0][0] = g.data();
            tr.capacity = in.getNumSamples();
            r.proc->getEngine().setGainTrace (&tr);
            r.renderer.render (in, nullptr, { 128 });
            r.proc->getEngine().setGainTrace (nullptr);
            const auto dbv = toDb (g);
            const double start = dbv[(size_t) hitEnd - 1];
            long a = hitEnd; while (dbv[(size_t) a] > start) ++a;
            long b = a; while (b < (long) dbv.size() && dbv[(size_t) b] > 0.37 * start) ++b;
            const double ms = (double) (b - a) / fs * 1000.0;
            WARN ("FET release 250 ms knob at " << fs << " Hz: " << ms << " ms from " << start << " dB");
            CHECK (ms >= 0.98 * 250.0);
            CHECK (ms <= 1.05 * 250.0);
        }
    }
}

TEST_CASE ("M3-A plugin 10b: a switch from Precision continues from the reduction it applied", "[m3a][plugin]")
{
    // Same-family review finding: with Adaptive Release the applied reduction is the adaptive
    // floor, not the smoother's amount; the model must start from the floor.
    const auto worstStepAfterSwitch = [] (bool up)
    {
        Rig r;
        r.band (1, "fLo", 40.0f);
        r.band (1, "fHi", 16000.0f);
        r.band (1, "thresh", -30.0f);
        r.band (1, "ratio", 8.0f);
        r.band (1, "attack", 1.0f);
        r.band (1, "release", 50.0f);
        r.band (1, schema::band::adaptRel, 100.0f);
        if (up) r.band (1, schema::band::dynDir, 1.0f);
        r.band (1, schema::band::modelColour, 0.0f);
        r.prepare();
        const auto in = tone (1000.0, { { 3.0, up ? -20.0 : -6.0 }, { 2.0, up ? -20.0 : -INFINITY } });
        std::vector<float> g;
        const int switchBlock = (int) (3.2 * kFs / 128);
        r.render (in, &g, nullptr, { 128 }, [switchBlock] (int index, PluginProcessor& p)
        {
            if (index == switchBlock) setBand (p, 1, schema::band::model, (float) BandModel::FetClassic);
        });
        double worst = 0.0;
        const size_t from = (size_t) (3.1 * kFs);
        for (size_t i = from; i + 1 < g.size(); ++i)
            worst = std::max (worst, std::abs (20.0 * std::log10 ((double) g[i + 1] / (double) g[i])));
        return worst;
    };
    const double adaptive = worstStepAfterSwitch (false);
    WARN ("Precision (adaptive release 100 %) -> FET in the release tail: largest gain step " << adaptive << " dB");
    CHECK (adaptive < 0.5);
    // Direction Up boosts; models only cut. The switch starts the model neutral, so the step is the
    // boost itself (reported, a known limitation in SPEC section 7).
    WARN ("Precision Direction Up -> FET: largest gain step " << worstStepAfterSwitch (true) << " dB (known limitation)");
}
