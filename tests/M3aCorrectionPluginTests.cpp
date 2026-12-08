// M3-A review corrections through the band and the plugin (docs/dsp/m3-analog/SPEC.md section 9).
// R1/R2: Range lifecycle; D1: Direction Up model switches. Every test here failed on the reviewed
// candidate 8d3eab3 (evidence/corrections_old_8d3eab3.txt) except where noted. All measurements are
// on the band's gain traces (gain domain, lane 0): `requested` is the band's own gain, `applied` the
// gain after the overlap mode; the audio's own oscillation does not enter them, and the steady
// per-sample ripple of the trace before and after the event is measured as the reference.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <vector>

#include "ParameterSchema.h"
#include "dsp/AnalogModels.h"
#include "dsp/DynamicsCore.h"
#include "support/DspTestSupport.h"
#include "support/OfflineRenderer.h"

using namespace tl;
using namespace tl::test;
using tl::dsp::BandModel;
using tl::dsp::ModelDiagnostics;

namespace
{
constexpr double kPi = 3.14159265358979323846;
constexpr double kRates[] { 44100.0, 48000.0, 96000.0 };
const std::vector<int> kBlocks { 1, 37, 128, 512 };   // SPEC 8: cycled for plugin-level tests

/** One processor at any rate; band slots 1..bands. */
struct FsRig
{
    explicit FsRig (double rate, int bands = 1) : fs (rate)
    {
        for (int i = 0; i < bands; ++i) proc->getBandSlots().createBand();
    }
    void band (int slot, const char* suffix, float v) { setBand (*proc, slot, suffix, v); }
    void global (const char* id, float v) { setPlain (*proc, id, v); }
    void prepare (int maxBlock = 512) { REQUIRE (renderer.prepare (fs, maxBlock, Layout { 1, 0 })); }

    void render (const juce::AudioBuffer<float>& in, std::vector<float>* requested, std::vector<float>* applied,
                 const std::vector<int>& blocks, const OfflineRenderer::BlockHook& hook, int slot = 1,
                 std::vector<float>* modelLevel = nullptr)
    {
        const int n = in.getNumSamples();
        dsp::GainTrace tr, ap, lv;
        if (modelLevel != nullptr)
        {
            modelLevel->assign ((size_t) n, 0.0f);
            lv.data[slot - 1][0] = modelLevel->data();
            lv.capacity = n;
            proc->getEngine().setModelLevelTrace (&lv);
        }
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
        renderer.render (in, nullptr, blocks, false, hook);
        proc->getEngine().setGainTrace (nullptr);
        proc->getEngine().setAppliedGainTrace (nullptr);
        proc->getEngine().setModelLevelTrace (nullptr);
    }

    double fs;
    std::unique_ptr<PluginProcessor> proc = std::make_unique<PluginProcessor>();
    OfflineRenderer renderer { *proc };
};

juce::AudioBuffer<float> tone (double fs, double f, const std::vector<std::pair<double, double>>& segs)
{
    long total = 0;
    for (auto& s : segs) total += std::lround (s.first * fs);
    juce::AudioBuffer<float> b (1, (int) total);
    long i = 0;
    for (auto [sec, db] : segs)
    {
        const double a = std::isfinite (db) ? std::pow (10.0, db / 20.0) : 0.0;
        for (long k = 0; k < std::lround (sec * fs); ++k, ++i)
            b.setSample (0, (int) i, (float) (a * std::sin (2.0 * kPi * f * (double) i / fs)));
    }
    return b;
}

/** Gain in dB (positive = boost). */
std::vector<double> gainDb (const std::vector<float>& g)
{
    std::vector<double> r (g.size());
    for (size_t i = 0; i < g.size(); ++i) r[i] = 20.0 * std::log10 (std::max ((double) g[i], 1.0e-9));
    return r;
}

double mean (const std::vector<double>& v, long from, long len)
{
    double s = 0.0;
    for (long i = from; i < from + len; ++i) s += v[(size_t) i];
    return s / (double) len;
}

/** Largest |v[i+1] - v[i]| for i in [from, to). */
double maxStep (const std::vector<double>& v, long from, long to)
{
    double m = 0.0;
    for (long i = std::max (0L, from); i < to && i + 1 < (long) v.size(); ++i) m = std::max (m, std::abs (v[(size_t) i + 1] - v[(size_t) i]));
    return m;
}

/** First block start at or after `at` for the cycled block sizes. */
long blockStartAtOrAfter (long at, const std::vector<int>& blocks)
{
    long s = 0;
    for (int i = 0; s < at; ++i) s += blocks[(size_t) i % blocks.size()];
    return s;
}

/** A hook that sets band 1's `suffix` to `v` before the block starting at the first block start at
    or after `at`. */
OfflineRenderer::BlockHook setAt (long at, const char* suffix, float v, const std::vector<int>& blocks)
{
    return [=, start = 0L, done = false] (int index, PluginProcessor& p) mutable
    {
        if (! done && start >= at) { setBand (p, 1, suffix, v); done = true; }
        start += blocks[(size_t) index % blocks.size()];
    };
}

void wideBand (FsRig& r, BandModel m, float threshold)
{
    r.band (1, "fLo", 40.0f);
    r.band (1, "fHi", 16000.0f);
    r.band (1, schema::band::model, (float) m);
    r.band (1, "thresh", threshold);
    r.band (1, schema::band::modelColour, 0.0f);
}
} // namespace

// ================================================================================================
// R1 / R2 through the band (SPEC 9.1)
// ================================================================================================

TEST_CASE ("M3-A correction R2 band: FET reaches a lowered Range within 20 ms without a step", "[m3a][plugin][correction]")
{
    for (double fs : kRates)
    {
        FsRig r (fs);
        wideBand (r, BandModel::FetClassic, -30.0f);
        r.band (1, "range", 24.0f);
        r.band (1, schema::band::fetAttack, 250.0f);
        r.band (1, schema::band::fetRelease, 250.0f);
        r.prepare();
        const auto in = tone (fs, 1000.0, { { 4.0, -6.0 } });
        const long at = blockStartAtOrAfter (std::lround (3.0 * fs), kBlocks);
        std::vector<float> g;
        r.render (in, &g, nullptr, kBlocks, setAt (at, "range", 0.0f, kBlocks));
        const auto db = gainDb (g);
        const double ripple = maxStep (db, at - (long) (0.5 * fs), at - 1);
        const double worst = maxStep (db, at - 1, at + (long) (0.03 * fs));
        const double before = -mean (db, at - (long) (0.1 * fs), (long) (0.1 * fs));
        const double at21 = -db[(size_t) (at + (long) (0.021 * fs))];
        const double late = -mean (db, at + (long) (0.5 * fs), (long) (0.1 * fs));
        const double slope = 24.0 / (dsp::analog::RangeFollower::kRangeRampSeconds * fs);
        WARN ("Band FET " << fs << " Hz, Range 24 -> 0: reduction " << before << " dB before, " << at21 << " dB 21 ms after, "
              << late << " dB 0.5 s after; largest step " << worst << " dB (ramp slope " << slope << ", ripple " << ripple << ")");
        CHECK (before > 15.0);
        CHECK (std::abs (at21) < 0.01);
        CHECK (std::abs (late) < 0.01);
        CHECK (worst <= slope + ripple + 0.005);
    }
}

TEST_CASE ("M3-A correction R1 band: Opto under Range 0 recovers like a band that had only silence", "[m3a][plugin][correction]")
{
    for (double fs : kRates)
    {
        const auto returning = [fs] (bool warm)
        {
            FsRig r (fs);
            wideBand (r, BandModel::OptoLeveler, -30.0f);
            r.band (1, "range", 24.0f);
            r.prepare();
            // The control has had only silence for as long (a band started into the tone measures its
            // own start-up, not the core). Range 0 is set in the silence after the warm tone; Range 24
            // returns just before the -20 dBFS tone.
            const auto in = tone (fs, 1000.0, { { warm ? 3.0 : 0.0, -6.0 }, { warm ? 120.0 : 123.0, -INFINITY }, { 0.2, -20.0 } });
            std::vector<float> g;
            const long down = blockStartAtOrAfter (std::lround (3.01 * fs), kBlocks);
            long up = 0;
            for (long s = 0, i = 0; ; s += kBlocks[(size_t) i++ % kBlocks.size()])
            {
                if (s > std::lround (123.0 * fs)) break;
                up = s;
            }
            r.render (in, &g, nullptr, kBlocks, [=, start = 0L] (int index, PluginProcessor& p) mutable
            {
                if (warm && start == down) setBand (p, 1, "range", 0.0f);
                if (warm && start == up) setBand (p, 1, "range", 24.0f);
                start += kBlocks[(size_t) index % kBlocks.size()];
            });
            const auto db = gainDb (g);
            return -mean (db, std::lround (123.0 * fs), (long) (0.01 * fs));
        };
        const double warmGr = returning (true), freshGr = returning (false);
        WARN ("Band Opto " << fs << " Hz: first 10 ms of a -20 dBFS tone after Range 0 and 120 s of silence: "
              << warmGr << " dB (band that had only silence: " << freshGr << " dB)");
        CHECK (std::abs (warmGr - freshGr) < 0.1);
    }
}

// ================================================================================================
// D1: switches between a model and a Precision band set to Direction Up (SPEC 9.2)
// ================================================================================================

namespace
{
struct SwitchCase
{
    BandModel model;       // the model side of the switch
    bool intoUp;           // false: Precision Up -> model; true: model -> Precision Up
    float makeup, mix;     // dB, %
    int overlap;           // 0 Stack, 1 Blend (a second, overlapping band is added)
    double fs;
};

struct SwitchResult
{
    std::vector<double> wetDb;    // the band's compression gain in dB, recovered from the requested trace
    double worstReq = 0, worstApp = 0, stepReq = 0, endReq = 0;
    long at = 0;
};

/** The switch, or its control: the band set to the destination from the start with Range 0, and
    Range raised to 40 dB at the same instant. Raising Range moves no gain, so the control shows the
    destination's own movement from rest on the same, already running signal (its attack); what
    the switch adds beyond that is the switch's own discontinuity. */
SwitchResult runSwitch (const SwitchCase& sc, bool control)
{
    FsRig r (sc.fs, sc.overlap == 1 ? 2 : 1);
    r.global (schema::global::overlapMode, (float) sc.overlap);
    const BandModel from = sc.intoUp ? sc.model : BandModel::Precision;
    const BandModel to = sc.intoUp ? BandModel::Precision : sc.model;
    wideBand (r, control ? to : from, -30.0f);
    r.band (1, "range", control ? 0.0f : 40.0f);
    r.band (1, "ratio", 8.0f);
    r.band (1, "attack", 1.0f);
    r.band (1, "release", 50.0f);
    r.band (1, schema::band::dynDir, 1.0f);              // Up: in effect for Precision, kept for the model
    r.band (1, schema::band::fetAttack, 800.0f);
    r.band (1, "makeup", sc.makeup);
    r.band (1, "mix", sc.mix);
    if (sc.overlap == 1)
    {
        r.band (2, "fLo", 300.0f);
        r.band (2, "fHi", 3000.0f);
        r.band (2, "thresh", -40.0f);
        r.band (2, "ratio", 4.0f);
    }
    r.prepare();
    const auto in = tone (sc.fs, 1000.0, { { 2.0, -20.0 } });
    const long at = blockStartAtOrAfter (std::lround (1.0 * sc.fs), kBlocks);
    std::vector<float> req, app;
    const auto latencyBefore = r.proc->getLatencySamples();
    r.render (in, &req, &app, kBlocks, control ? setAt (at, "range", 40.0f, kBlocks) : setAt (at, schema::band::model, (float) to, kBlocks));
    CHECK (r.proc->getLatencySamples() == latencyBefore);
    CHECK (r.proc->getState().getRawParameterValue ("b1_dynDir")->load() == 1.0f);   // the saved Direction is kept
    const auto dr = gainDb (req), da = gainDb (app);
    SwitchResult res;
    res.at = at;
    res.worstReq = maxStep (dr, at - 1, at + (long) (0.1 * sc.fs));
    res.worstApp = maxStep (da, at - 1, at + (long) (0.1 * sc.fs));
    res.stepReq = std::abs (dr[(size_t) at] - dr[(size_t) at - 1]);
    res.endReq = mean (dr, at + (long) (0.8 * sc.fs), (long) (0.1 * sc.fs));
    // requested = 1 + mix (wet * makeup - 1) with the band fully active (activity 1 after 1 s):
    // the wet compression gain is recovered exactly, and makeup and mix drop out.
    const double m = sc.mix / 100.0, mk = std::pow (10.0, sc.makeup / 20.0);
    res.wetDb.resize (req.size());
    for (size_t i = 0; i < req.size(); ++i)
        res.wetDb[i] = 20.0 * std::log10 (std::max (((double) req[i] - 1.0) / m + 1.0, 1.0e-9) / mk);
    return res;
}
} // namespace

TEST_CASE ("M3-A correction D1: switching to or from Direction Up adds only the 20 ms carry fade", "[m3a][plugin][correction]")
{
    std::vector<SwitchCase> cases;
    for (auto model : { BandModel::FetClassic, BandModel::OptoLeveler })
        for (bool intoUp : { false, true })
        {
            for (int overlap : { 0, 1 })
                for (auto [mk, mx] : { std::pair { 0.0f, 100.0f }, std::pair { 6.0f, 50.0f } })
                    cases.push_back ({ model, intoUp, mk, mx, overlap, 48000.0 });
            cases.push_back ({ model, intoUp, 6.0f, 50.0f, 0, 44100.0 });
            cases.push_back ({ model, intoUp, 6.0f, 50.0f, 0, 96000.0 });
        }

    for (const auto& sc : cases)
    {
        const auto s = runSwitch (sc, false);
        const auto c = runSwitch (sc, true);
        const long at = s.at;
        REQUIRE (c.at == at);

        // What the switch adds: d = wet(switch) - wet(control). The destination moves the same way in
        // both renders (it starts from rest on the same running signal), so d is the carry alone.
        std::vector<double> d (s.wetDb.size());
        for (size_t i = 0; i < d.size(); ++i) d[i] = s.wetDb[i] - c.wetDb[i];
        const double carry0 = d[(size_t) at - 1];                      // the old side's gain
        const long rampLen = std::lround (dsp::kDirectionCarrySeconds * sc.fs);
        const double slope = std::abs (carry0) / (double) rampLen;
        const double jump = std::abs (d[(size_t) at] - d[(size_t) at - 1]);
        const double rampStep = maxStep (d, at - 1, at + rampLen + 2);
        double residual = 0.0;
        for (long i = at + rampLen + 1; i < at + (long) (0.1 * sc.fs); ++i) residual = std::max (residual, std::abs (d[(size_t) i]));

        const char* name = sc.model == BandModel::FetClassic ? "FET" : "Opto";
        WARN ((sc.intoUp ? std::string (name) + " -> Precision Up" : std::string ("Precision Up -> ") + name)
              << ", makeup " << sc.makeup << " dB, mix " << sc.mix << " %, " << (sc.overlap == 1 ? "Blend" : "Stack") << ", " << sc.fs
              << " Hz: carried " << carry0 << " dB; carry step at the switch " << jump << " dB, largest carry step " << rampStep
              << " dB (slope " << slope << "), left after 20 ms " << residual << " dB. Band gain: largest step in 100 ms "
              << s.worstReq << " dB requested, " << s.worstApp << " dB applied (destination's own movement, control: "
              << c.worstReq << " / " << c.worstApp << " dB); 0.8 s after " << s.endReq << " dB (control " << c.endReq << " dB)");
        CHECK (std::abs (carry0) > 1.0);                       // the case does carry a gain
        CHECK (jump <= slope + 1.0e-3);                        // continuous at the switch
        CHECK (rampStep <= slope + 1.0e-3);                    // a linear fade, no step
        CHECK (residual <= 1.0e-3);                            // gone after kDirectionCarrySeconds
        // The band gain's own largest step is the destination's attack from rest (control), scaled by
        // the wet share under makeup and mix; it is reported, not bounded here. Blend re-solves its
        // correction when a band's command changes sign (Up boost fading into a cut): allowed 0.2 dB
        // over the larger of the band's own step and the control's applied step (set after the first
        // measurement in this round, see SPEC 9.2).
        CHECK (s.worstApp <= std::max (s.worstReq, c.worstApp) + 0.2);
        CHECK (std::abs (s.endReq - c.endReq) < 0.01);
    }
}

// ================================================================================================
// C1: parameter enumeration and host contracts (SPEC 9.3). The released order itself is frozen in
// ParameterIdTests ("The released enumeration ... frozen prefix"); these are the four host cases.
// ================================================================================================

namespace
{
juce::MemoryBlock stateOf (PluginProcessor& p)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    return mb;
}

/** A state as a pre-M3-A build wrote it: the v3 fields removed. */
juce::MemoryBlock withoutModelFields (const juce::MemoryBlock& mb)
{
    auto xml = juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
    REQUIRE (xml != nullptr);
    for (int i = xml->getNumChildElements(); --i >= 0;)
    {
        auto* e = xml->getChildElement (i);
        const auto id = e->getStringAttribute ("id");
        for (auto* suffix : { "_model", "_fetRatio", "_fetAttack", "_fetRelease", "_optoMode", "_modelColour" })
            if (id.endsWith (suffix)) { xml->removeChildElement (e, true); break; }
    }
    juce::MemoryBlock out;
    juce::AudioProcessor::copyXmlToBinary (*xml, out);
    return out;
}

juce::AudioBuffer<float> renderTone (PluginProcessor& p, const OfflineRenderer::BlockHook& hook = {})
{
    OfflineRenderer r (p);
    REQUIRE (r.prepare (48000.0, 512, Layout { 1, 0 }));
    const auto in = tone (48000.0, 1000.0, { { 0.5, -6.0 }, { 0.5, -24.0 } });
    return r.render (in, nullptr, kBlocks, false, hook);
}

void threeBandSession (PluginProcessor& p)
{
    for (int i = 0; i < 3; ++i) p.getBandSlots().createBand();
    setBand (p, 1, "thresh", -30.0f);
    setBand (p, 2, "thresh", -24.0f);
    setBand (p, 2, "ratio", 6.0f);
    setBand (p, 3, "makeup", 3.0f);
}

int indexOf (PluginProcessor& p, const std::string& id) { return p.getState().getParameter (id)->getParameterIndex(); }
} // namespace

TEST_CASE ("M3-A correction C1: old state over an analog instance, saved model state, undo/redo, host automation", "[m3a][plugin][state][correction]")
{
    SECTION ("A pre-M3-A state loaded over an instance already running models plays as Precision")
    {
        PluginProcessor src;
        threeBandSession (src);
        const auto legacy = withoutModelFields (stateOf (src));

        PluginProcessor fresh;
        fresh.setStateInformation (legacy.getData(), (int) legacy.getSize());
        PluginProcessor analog;
        threeBandSession (analog);
        for (int s = 1; s <= schema::kActiveSlots; ++s)
        {
            setBand (analog, s, schema::band::model, (float) (s % 2 == 0 ? BandModel::OptoLeveler : BandModel::FetClassic));
            setBand (analog, s, schema::band::modelColour, 100.0f);
        }
        (void) renderTone (analog);                       // the instance has run its models
        analog.setStateInformation (legacy.getData(), (int) legacy.getSize());
        for (int s = 1; s <= schema::kActiveSlots; ++s)
            CHECK (analog.getState().getRawParameterValue (schema::bandParamId (s, schema::band::model))->load() == 0.0f);
        CHECK (bitIdentical (renderTone (analog), renderTone (fresh)));
    }

    SECTION ("A saved model state reloads into any instance and plays identically")
    {
        PluginProcessor src;
        threeBandSession (src);
        setBand (src, 1, schema::band::model, (float) BandModel::FetClassic);
        setBand (src, 1, schema::band::fetRatio, 2.0f);
        setBand (src, 1, schema::band::fetAttack, 120.0f);
        setBand (src, 2, schema::band::model, (float) BandModel::OptoLeveler);
        setBand (src, 2, schema::band::optoMode, 1.0f);
        setBand (src, 3, schema::band::modelColour, 80.0f);
        const auto saved = stateOf (src);

        PluginProcessor a, b;
        a.setStateInformation (saved.getData(), (int) saved.getSize());
        threeBandSession (b);
        setBand (b, 1, schema::band::model, (float) BandModel::OptoLeveler);   // different values before the load
        b.setStateInformation (saved.getData(), (int) saved.getSize());
        // The loader settles each value to a fixed point of the parameter's own plain -> normalised
        // -> plain mapping (StateSerialization, unchanged from main). A value set once through the
        // host path need not be such a point: on macOS a fresh band's default threshold reads
        // -17.9999990 and loads as -18 exactly (found by the macOS CI run; SPEC 9.3 amended).
        // So: every loaded value must be the settled form of the source's value, the two loaded
        // instances must play bit-identically, and so must the source once its own state has been
        // loaded back into it.
        for (auto* prm : src.getParameters())
        {
            auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (prm);
            const auto id = ranged->getParameterID();
            float v = src.getState().getRawParameterValue (id)->load();
            for (int i = 0; i < 4; ++i)
            {
                const float next = ranged->convertFrom0to1 (ranged->convertTo0to1 (v));
                if (juce::exactlyEqual (next, v)) break;
                v = next;
            }
            const float settled = ranged->convertFrom0to1 (ranged->convertTo0to1 (v));
            const float va = a.getState().getRawParameterValue (id)->load();
            const float vb = b.getState().getRawParameterValue (id)->load();
            if (std::bit_cast<std::uint32_t> (va) != std::bit_cast<std::uint32_t> (settled)
                || std::bit_cast<std::uint32_t> (vb) != std::bit_cast<std::uint32_t> (settled))
                FAIL_CHECK (id << ": source " << src.getState().getRawParameterValue (id)->load() << " settles to " << settled
                            << ", loaded " << va << " / " << vb);
        }
        const auto ra = renderTone (a), rb = renderTone (b);
        src.setStateInformation (saved.getData(), (int) saved.getSize());
        const auto rs = renderTone (src);
        CHECK (bitIdentical (ra, rb));
        CHECK (bitIdentical (ra, rs));
        CHECK (a.getState().getRawParameterValue ("b2_optoMode")->load() == 1.0f);
    }

    SECTION ("Undo and redo of one gesture across released and appended parameters")
    {
        PluginProcessor p;
        auto& slots = p.getBandSlots();
        REQUIRE (slots.createBand() == 1);
        auto* thresh = p.getState().getParameter ("b1_thresh");
        auto* model = p.getState().getParameter ("b1_model");
        const float t0 = thresh->getValue(), m0 = model->getValue();
        thresh->beginChangeGesture();
        model->beginChangeGesture();
        thresh->setValueNotifyingHost (0.25f);
        model->setValueNotifyingHost (model->convertTo0to1 ((float) BandModel::OptoLeveler));
        model->endChangeGesture();
        thresh->endChangeGesture();
        REQUIRE (slots.undoLast());
        CHECK (juce::exactlyEqual (thresh->getValue(), t0));
        CHECK (juce::exactlyEqual (model->getValue(), m0));
        REQUIRE (slots.redoLast());
        CHECK (juce::exactlyEqual (thresh->getValue(), 0.25f));
        CHECK (p.getState().getRawParameterValue ("b1_model")->load() == 2.0f);
    }

    SECTION ("Host automation by index reaches the same parameters as before M3-A, and the new ones")
    {
        // Released indices (parameter_ids_v2_released.txt): b1_thresh 3, b2_bypass 29, inGain 232,
        // bypass 247; the new b1_model follows them at 248.
        PluginProcessor probe;
        CHECK (indexOf (probe, "b1_thresh") == 3);
        CHECK (indexOf (probe, "b2_bypass") == 29);
        CHECK (indexOf (probe, "inGain") == 232);
        CHECK (indexOf (probe, "bypass") == 247);
        CHECK (indexOf (probe, "b1_model") == 248);

        const auto automate = [] (bool byIndex)
        {
            PluginProcessor p;
            threeBandSession (p);
            return renderTone (p, [byIndex] (int block, PluginProcessor& q)
            {
                const auto set = [&] (const char* id, int index, float norm)
                {
                    auto* prm = byIndex ? q.getParameters()[index] : q.getState().getParameter (id);
                    prm->setValueNotifyingHost (norm);
                };
                if (block == 20) set ("b1_thresh", 3, 0.3f);
                if (block == 40) set ("b1_model", 248, 0.5f);      // FET Classic
                if (block == 60) set ("inGain", 232, 0.55f);
            });
        };
        CHECK (bitIdentical (automate (true), automate (false)));
    }
}

// ================================================================================================
// Integrated FET attack, replacement method (SPEC 9.4). Written to the frozen text of 9.4; the
// earlier band attack result (SPEC 8 test 6) stays INVALID. Implementation choices 9.4 leaves open,
// fixed here before the first run: Part 2 (b) is checked at every step phase (not on an average),
// and a negative control "fails" when the criterion it targets is violated in at least one case.
// ================================================================================================

namespace
{
constexpr double kAttackFs = 48000.0;
constexpr double kStepAtSec = 0.2;
constexpr double kHoldSec = 0.4;

struct AttackRun
{
    std::vector<float> level, applied;
    long step = 0;
};

/** One FET band, colour 0, makeup 0, mix 100, Stack, mono, 48 kHz; tone step -40 -> -20 dBFS. */
AttackRun runAttack (double toneHz, float fLo, float fHi, int ratioIndex, float attackUs, int phase,
                     const ModelDiagnostics& diag)
{
    FsRig r (kAttackFs);
    r.band (1, "fLo", fLo);
    r.band (1, "fHi", fHi);
    r.band (1, schema::band::model, (float) BandModel::FetClassic);
    r.band (1, schema::band::modelColour, 0.0f);
    r.band (1, "thresh", -30.0f);
    r.band (1, "range", 40.0f);
    r.band (1, schema::band::fetRatio, (float) ratioIndex);
    r.band (1, schema::band::fetAttack, attackUs);
    r.band (1, schema::band::fetRelease, 250.0f);
    r.global ("overlapMode", 0.0f);
    r.prepare();
    r.proc->getEngine().setModelDiagnostics (diag);

    AttackRun run;
    run.step = std::lround (kStepAtSec * kAttackFs) + phase;
    const long total = run.step + std::lround (kHoldSec * kAttackFs);
    juce::AudioBuffer<float> in (1, (int) total);
    for (long i = 0; i < total; ++i)
    {
        const double a = std::pow (10.0, (i < run.step ? -40.0 : -20.0) / 20.0);
        in.setSample (0, (int) i, (float) (a * std::sin (2.0 * kPi * toneHz * (double) i / kAttackFs)));
    }
    r.render (in, nullptr, &run.applied, kBlocks, {}, 1, &run.level);
    return run;
}

/** Reduction (dB, positive) per sample of the applied gain. */
std::vector<double> reductionDb (const std::vector<float>& applied)
{
    auto d = gainDb (applied);
    for (auto& x : d) x = -x;
    return d;
}

/** First sample at or after `step` whose value reaches 63.2 % of the mean of the last 100 ms. */
long t63 (const std::vector<double>& red, long step)
{
    const long n = (long) red.size();
    const long win = std::lround (0.1 * kAttackFs);
    const double target = 0.632 * mean (red, n - win, win);
    for (long i = step; i < n; ++i)
        if (red[(size_t) i] >= target) return i - step;
    return -1;
}

/** Standalone FET core ticked on the recorded level: the reference reduction (dB). */
std::vector<double> referenceReduction (const std::vector<float>& level, int ratioIndex, float attackUs)
{
    dsp::FetCore core;
    core.prepare (kAttackFs);
    core.setParameters (ratioIndex, (double) attackUs, 250.0, -30.0, 40.0);
    std::vector<double> ref (level.size());
    for (size_t i = 0; i < level.size(); ++i)
        ref[i] = -20.0 * std::log10 ((double) dsp::GrSmoother::gainFromAmount ((float) core.tick ((double) level[i])));
    return ref;
}

double worstDiff (const std::vector<double>& a, const std::vector<double>& b, long from, long to, int shiftB = 0)
{
    double m = 0.0;
    for (long i = from; i < to; ++i) m = std::max (m, std::abs (a[(size_t) i] - b[(size_t) (i - shiftB)]));
    return m;
}

struct BandConfig { double tone; float fLo, fHi; const char* name; };
constexpr BandConfig kAttackConfigs[] { { 1000.0, 300.0f, 3000.0f, "1 kHz / 300-3000 Hz" },
                                        { 8000.0, 2000.0f, 16000.0f, "8 kHz / 2-16 kHz" } };
} // namespace

TEST_CASE ("M3-A correction A1 part 1: the band's FET gain equals a standalone core on the level it receives", "[m3a][plugin][correction][attack]")
{
    const long span = std::lround (0.05 * kAttackFs);
    for (const auto& cfg : kAttackConfigs)
        for (int ratio : { 0, 3 })
            for (float attack : { 20.0f, 800.0f })
            {
                const auto run = runAttack (cfg.tone, cfg.fLo, cfg.fHi, ratio, attack, 0, {});
                const auto red = reductionDb (run.applied);
                const auto ref = referenceReduction (run.level, ratio, attack);
                const double diff = worstDiff (red, ref, run.step, run.step + span);
                const double shifted = worstDiff (red, ref, run.step, run.step + span, 1);
                const long tBand = t63 (red, run.step), tRef = t63 (ref, run.step);
                WARN ("A1-1 " << cfg.name << ", ratio index " << ratio << ", attack " << attack << " us: worst |band - reference| "
                      << diff << " dB (shifted reference " << shifted << " dB); t63 band " << tBand << ", reference " << tRef << " samples");
                CHECK (diff <= 0.001);
                CHECK (tBand == tRef);
                CHECK (tBand > 0);
                CHECK (shifted > 0.001);   // method sensitivity: a 1-sample misalignment must show

                ModelDiagnostics coarse;
                coarse.coarseUpdate = 16;
                const auto runC = runAttack (cfg.tone, cfg.fLo, cfg.fHi, ratio, attack, 0, coarse);
                const auto redC = reductionDb (runC.applied);
                const auto refC = referenceReduction (runC.level, ratio, attack);
                const double diffC = worstDiff (redC, refC, runC.step, runC.step + span);
                WARN ("A1-1 sensitivity, band coarse updates (16): worst |band - reference| " << diffC << " dB");
                CHECK (diffC > 0.001);
            }
}

namespace
{
struct LoopResult { long worstT63 = 0; double meanT63 = 0.0; double meanBuild = 0.0; std::vector<long> perPhase; };

LoopResult loopTiming (int ratioIndex, float attackUs, const ModelDiagnostics& diag)
{
    LoopResult res;
    double sum = 0.0, build = 0.0;
    for (int phase = 0; phase < 16; ++phase)
    {
        const auto run = runAttack (8000.0, 2000.0f, 16000.0f, ratioIndex, attackUs, phase, diag);
        const long t = t63 (reductionDb (run.applied), run.step);
        // Detector build-up: first sample after the step where the recorded level reaches 63.2 %
        // of its peak over the last 100 ms.
        const long n = (long) run.level.size(), win = std::lround (0.1 * kAttackFs);
        float peak = 0.0f;
        for (long i = n - win; i < n; ++i) peak = std::max (peak, run.level[(size_t) i]);
        long b = -1;
        for (long i = run.step; i < n && b < 0; ++i)
            if (run.level[(size_t) i] >= 0.632f * peak) b = i - run.step;
        res.perPhase.push_back (t);
        res.worstT63 = std::max (res.worstT63, t < 0 ? std::numeric_limits<long>::max() : t);
        sum += (double) t;
        build += (double) b;
    }
    res.meanT63 = sum / 16.0;
    res.meanBuild = build / 16.0;
    return res;
}

/** (b): every phase's t63 at 4:1 is 3x to 7x its t63 at 20:1. Returns the worst-placed ratio. */
std::pair<double, double> scalingRange (const LoopResult& r4, const LoopResult& r20)
{
    double lo = 1.0e9, hi = 0.0;
    for (size_t p = 0; p < r4.perPhase.size(); ++p)
    {
        const double q = (double) r4.perPhase[p] / std::max (1.0, (double) r20.perPhase[p]);
        lo = std::min (lo, q);
        hi = std::max (hi, q);
    }
    return { lo, hi };
}
} // namespace

TEST_CASE ("M3-A correction A1 part 2: FET loop timing through the band (8 kHz carrier)", "[m3a][plugin][correction][attack]")
{
    const double ms = 1000.0 / kAttackFs;
    const long bound = (long) std::floor (0.25e-3 * kAttackFs + 1.0e-9);   // 12 samples

    SECTION ("(a) attack 20 us: worst t63 <= 0.25 ms at every ratio")
    {
        for (int ratio = 0; ratio < 4; ++ratio)
        {
            const auto res = loopTiming (ratio, 20.0f, {});
            WARN ("A1-2a ratio index " << ratio << ": worst t63 " << res.worstT63 * ms << " ms, mean " << res.meanT63 * ms
                  << " ms, detector build-up " << res.meanBuild * ms << " ms, mean t63 minus build-up " << (res.meanT63 - res.meanBuild) * ms << " ms");
            CHECK (res.worstT63 <= bound);
        }
        ModelDiagnostics coarse;
        coarse.coarseUpdate = 16;
        bool controlFails = false;
        for (int ratio = 0; ratio < 4; ++ratio)
        {
            const auto res = loopTiming (ratio, 20.0f, coarse);
            WARN ("A1-2a negative control (coarse 16), ratio index " << ratio << ": worst t63 " << res.worstT63 * ms << " ms");
            controlFails = controlFails || res.worstT63 > bound;
        }
        CHECK (controlFails);
    }

    SECTION ("(b) attack 800 us: t63 at 4:1 is 3x to 7x t63 at 20:1 at every phase")
    {
        const auto r4 = loopTiming (0, 800.0f, {});
        const auto r20 = loopTiming (3, 800.0f, {});
        const auto [lo, hi] = scalingRange (r4, r20);
        WARN ("A1-2b 4:1 mean t63 " << r4.meanT63 * ms << " ms, 20:1 mean t63 " << r20.meanT63 * ms << " ms, build-up "
              << r4.meanBuild * ms << " ms; per-phase ratio " << lo << " .. " << hi
              << "; minus build-up " << (r4.meanT63 - r4.meanBuild) / std::max (1.0, r20.meanT63 - r20.meanBuild));
        CHECK (lo >= 3.0);
        CHECK (hi <= 7.0);

        ModelDiagnostics ff;
        ff.feedForward = true;
        const auto f4 = loopTiming (0, 800.0f, ff);
        const auto f20 = loopTiming (3, 800.0f, ff);
        const auto [flo, fhi] = scalingRange (f4, f20);
        WARN ("A1-2b negative control (feed-forward): per-phase ratio " << flo << " .. " << fhi);
        CHECK ((flo < 3.0 || fhi > 7.0));
    }
}
