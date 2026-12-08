// M3-A listening kit renderer (hidden test, not run by ctest):
//   TL_RENDER_DIR=/path/to/out ./tests/tl_tests "[.m3a-render]"
// Synthetic stand-ins for the six SPEC sources, each rendered through bypass, Precision, FET Classic
// and Opto Leveler with the same band layout and thresholds, auto-gain off. Every processed render
// is written uncompensated and level-matched (one static gain so its RMS equals the bypass render's).
// Sources are set to -12 dBFS peak. Output: 32-bit float WAV, 48 kHz, stereo, plus manifest.csv. Synthetic material only: real
// recordings are the owner's to supply (HANDOFF.md).

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "ParameterSchema.h"
#include "dsp/AnalogModels.h"
#include "support/DspTestSupport.h"
#include "support/OfflineRenderer.h"

using namespace tl;
using namespace tl::test;

namespace
{
constexpr double kFs = 48000.0;
constexpr double kPi = 3.14159265358979323846;

void writeWav (const std::string& path, const juce::AudioBuffer<float>& b)
{
    std::ofstream f (path, std::ios::binary);
    const auto u32 = [&f] (std::uint32_t v) { f.write (reinterpret_cast<const char*> (&v), 4); };
    const auto u16 = [&f] (std::uint16_t v) { f.write (reinterpret_cast<const char*> (&v), 2); };
    const std::uint32_t ch = (std::uint32_t) b.getNumChannels(), n = (std::uint32_t) b.getNumSamples();
    const std::uint32_t data = n * ch * 4;
    f.write ("RIFF", 4); u32 (36 + data); f.write ("WAVE", 4);
    f.write ("fmt ", 4); u32 (16); u16 (3); u16 ((std::uint16_t) ch); u32 ((std::uint32_t) kFs);
    u32 ((std::uint32_t) kFs * ch * 4); u16 ((std::uint16_t) (ch * 4)); u16 (32);
    f.write ("data", 4); u32 (data);
    for (std::uint32_t i = 0; i < n; ++i)
        for (std::uint32_t c = 0; c < ch; ++c)
        {
            const float v = b.getSample ((int) c, (int) i);
            f.write (reinterpret_cast<const char*> (&v), 4);
        }
}

double rms (const juce::AudioBuffer<float>& b)
{
    double e = 0.0;
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i) e += (double) b.getSample (c, i) * b.getSample (c, i);
    return std::sqrt (e / ((double) b.getNumSamples() * b.getNumChannels()));
}

double peak (const juce::AudioBuffer<float>& b)
{
    double p = 0.0;
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i) p = std::max (p, (double) std::abs (b.getSample (c, i)));
    return p;
}

double db (double x) { return 20.0 * std::log10 (std::max (x, 1.0e-12)); }

struct Synth
{
    std::mt19937 rng { 1234u };
    double noise() { return std::uniform_real_distribution<double> (-1.0, 1.0) (rng); }
};

/** 8 s of each source, stereo. Tempo 150 BPM where rhythmic. */
juce::AudioBuffer<float> makeSource (const std::string& name)
{
    const int n = (int) (8.0 * kFs);
    juce::AudioBuffer<float> b (2, n);
    b.clear();
    Synth s;
    const double beat = 60.0 / 150.0;
    const auto add = [&b] (int i, double l, double r) { b.addSample (0, i, (float) l); b.addSample (1, i, (float) r); };

    if (name == "palm_muted_guitar")
    {
        // Sixteenth-note chugs on E2/F2 power chords: band-limited saw pair, short damped envelope,
        // a pick transient, and an accented open chord every bar.
        double lp1 = 0.0, lp2 = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / kFs, step = beat / 4.0;
            const int k = (int) (t / step);
            const double tl = t - k * step;
            const bool open = k % 16 == 0;
            const double f0 = (k / 8) % 4 == 3 ? 87.31 : 82.41;
            const double env = open ? std::exp (-tl / 0.35) : std::exp (-tl / 0.045);
            double saw = 0.0;
            for (int h = 1; h <= 30; ++h)
                saw += (std::sin (2 * kPi * f0 * h * t) + 0.8 * std::sin (2 * kPi * f0 * 1.4983 * h * t)) / h * (h * f0 < 6000.0 ? 1.0 : 0.0);
            const double pick = tl < 0.003 ? s.noise() * (1.0 - tl / 0.003) : 0.0;
            const double cutoff = open ? 0.25 : 0.08;          // palm mute darkens the chug
            lp1 += cutoff * (std::tanh (2.5 * saw) - lp1);
            lp2 += cutoff * (lp1 - lp2);
            const double v = 0.35 * env * lp2 + 0.15 * pick;
            add (i, v, 0.97 * v);
        }
    }
    else if (name == "double_kick")
    {
        for (int i = 0; i < n; ++i)
        {
            const double t = i / kFs, step = beat / 4.0;
            const int k = (int) (t / step);
            const double tl = t - k * step;
            const double phase = 2 * kPi * (50.0 * tl + 110.0 * 0.025 * (1.0 - std::exp (-tl / 0.025)));
            const double body = std::sin (phase) * std::exp (-tl / 0.12);
            const double click = tl < 0.002 ? s.noise() * (1.0 - tl / 0.002) : 0.0;
            const double v = 0.7 * body * (k % 2 == 0 ? 1.0 : 0.85) + 0.25 * click;
            add (i, v, v);
        }
    }
    else if (name == "snare")
    {
        double hp = 0.0, prev = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / kFs;
            const int k = (int) (t / beat);
            const double tl = t - k * beat;
            const bool hit = k % 2 == 1;
            const double tl2 = std::fmod (t, beat / 4.0);
            const bool ghostHit = ! hit && (int) (t / (beat / 4.0)) % 4 == 3;
            const double nz = s.noise();
            hp = 0.9 * (hp + nz - prev); prev = nz;
            double v = 0.0;
            if (hit)
                v = 0.6 * std::sin (2 * kPi * 190.0 * tl) * std::exp (-tl / 0.05) + 0.45 * hp * std::exp (-tl / 0.12);
            else if (ghostHit)
                v = 0.12 * hp * std::exp (-tl2 / 0.04);
            add (i, v, 0.95 * v);
        }
    }
    else if (name == "bass")
    {
        const double notes[] { 41.20, 41.20, 49.00, 55.00, 41.20, 61.74, 55.00, 49.00 };
        double lp = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / kFs, step = beat / 2.0;
            const int k = (int) (t / step);
            const double tl = t - k * step, f0 = notes[k % 8];
            double saw = 0.0;
            for (int h = 1; h <= 40; ++h) saw += std::sin (2 * kPi * f0 * h * t) / h;
            const double env = (1.0 - std::exp (-tl / 0.004)) * std::exp (-tl / 0.6) * (k % 4 == 0 ? 1.0 : 0.6);
            lp += 0.06 * (saw - lp);
            const double v = 0.5 * env * lp;
            add (i, v, v);
        }
    }
    else if (name == "ambient")
    {
        const double fs[] { 220.0, 277.18, 329.63, 440.0, 554.37 };
        for (int i = 0; i < n; ++i)
        {
            const double t = i / kFs;
            const double swell = 0.5 - 0.5 * std::cos (2 * kPi * t / 4.0);
            double l = 0.0, r = 0.0;
            for (int v = 0; v < 5; ++v)
            {
                l += std::sin (2 * kPi * fs[v] * 1.003 * t + v);
                r += std::sin (2 * kPi * fs[v] * 0.997 * t + 2 * v);
            }
            add (i, 0.08 * swell * l + 0.01 * s.noise(), 0.08 * swell * r + 0.01 * s.noise());
        }
    }
    else if (name == "dense_mix")
    {
        for (auto* part : { "palm_muted_guitar", "double_kick", "snare", "bass", "ambient" })
        {
            const auto p = makeSource (part);
            for (int c = 0; c < 2; ++c) b.addFrom (c, 0, p, c, 0, n, 0.55f);
        }
    }
    return b;
}

/** Three bands for every source: lows 40-180 Hz, mids 180-2500 Hz, highs 2500-14000 Hz. */
void layoutBands (PluginProcessor& p, int model, const std::array<float, 3>& thresholds)
{
    const float edges[3][2] { { 40.0f, 180.0f }, { 180.0f, 2500.0f }, { 2500.0f, 14000.0f } };
    for (int s = 1; s <= 3; ++s)
    {
        setBand (p, s, "fLo", edges[s - 1][0]);
        setBand (p, s, "fHi", edges[s - 1][1]);
        setBand (p, s, "thresh", thresholds[(size_t) s - 1]);
        setBand (p, s, "range", 24.0f);
        setBand (p, s, "ratio", 4.0f);
        setBand (p, s, "knee", 6.0f);
        setBand (p, s, "attack", 5.0f);
        setBand (p, s, "release", 120.0f);
        setBand (p, s, schema::band::model, (float) model);
        setBand (p, s, schema::band::fetRatio, 0.0f);            // 4:1
        setBand (p, s, schema::band::fetAttack, 250.0f);
        setBand (p, s, schema::band::fetRelease, 250.0f);
        setBand (p, s, schema::band::optoMode, 0.0f);            // Compress
        setBand (p, s, schema::band::modelColour, 50.0f);
    }
    setPlain (p, schema::global::autoGain, 0.0f);
}

/** Per-band thresholds: 12 dB under each band's peak level in the source (a moderate-to-heavy
    setting, the same for every model, so the comparison is between models, not settings). */
std::array<float, 3> thresholdsFor (const juce::AudioBuffer<float>& src)
{
    std::array<float, 3> t {};
    const float edges[3][2] { { 40.0f, 180.0f }, { 180.0f, 2500.0f }, { 2500.0f, 14000.0f } };
    for (int s = 0; s < 3; ++s)
    {
        // Peak of a simple 2-pole band-pass estimate of the band.
        const double w0 = 2 * kPi * std::sqrt ((double) edges[s][0] * edges[s][1]) / kFs;
        const double q = std::sqrt ((double) edges[s][0] * edges[s][1]) / (edges[s][1] - edges[s][0]);
        const double alpha = std::sin (w0) / (2 * q), a0 = 1 + alpha;
        const double b0 = alpha / a0, a1 = -2 * std::cos (w0) / a0, a2 = (1 - alpha) / a0;
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0, pk = 0;
        for (int i = 0; i < src.getNumSamples(); ++i)
        {
            const double x = src.getSample (0, i), y = b0 * x - b0 * x2 - a1 * y1 - a2 * y2;
            x2 = x1; x1 = x; y2 = y1; y1 = y;
            pk = std::max (pk, std::abs (y));
        }
        t[(size_t) s] = (float) std::clamp (db (pk) - 12.0, -60.0, 0.0);
    }
    return t;
}
} // namespace

TEST_CASE ("M3-A listening kit render", "[.m3a-render]")
{
    const char* dirEnv = std::getenv ("TL_RENDER_DIR");
    REQUIRE (dirEnv != nullptr);
    const std::string dir = dirEnv;
    juce::File (dir).createDirectory();

    std::ofstream manifest (dir + "/manifest.csv");
    manifest << "file,source,condition,level_matched,match_gain_db,rms_dbfs,peak_dbfs,thresholds_db\n";

    const char* models[] { "precision", "fet_classic", "opto_leveler" };
    for (auto* source : { "palm_muted_guitar", "double_kick", "snare", "bass", "ambient", "dense_mix" })
    {
        // Every source at -12 dBFS peak, so the level-matched renders (whose peaks rise above the
        // bypass peak where transients pass the attack) stay below full scale.
        auto src = makeSource (source);
        src.applyGain ((float) (std::pow (10.0, -12.0 / 20.0) / peak (src)));
        const auto thr = thresholdsFor (src);
        const std::string thrText = std::to_string ((int) std::lround (thr[0])) + "/" + std::to_string ((int) std::lround (thr[1])) + "/"
                                    + std::to_string ((int) std::lround (thr[2]));

        // Bypass: the processor's own bypass (latency-compensated like the processed renders).
        PluginProcessor bp;
        for (int i = 0; i < 3; ++i) bp.getBandSlots().createBand();
        layoutBands (bp, 0, thr);
        OfflineRenderer br (bp);
        REQUIRE (br.prepare (kFs, 512, { 2, 0 }));
        const auto bypassed = br.render (src, nullptr, { 512 }, true);
        const double refRms = rms (bypassed);
        const std::string bypassFile = std::string (source) + "__bypass.wav";
        writeWav (dir + "/" + bypassFile, bypassed);
        manifest << bypassFile << "," << source << ",bypass,n/a,0," << db (refRms) << "," << db (peak (bypassed)) << "," << thrText << "\n";

        for (int m = 0; m < 3; ++m)
        {
            PluginProcessor p;
            for (int i = 0; i < 3; ++i) p.getBandSlots().createBand();
            layoutBands (p, m, thr);
            OfflineRenderer r (p);
            REQUIRE (r.prepare (kFs, 512, { 2, 0 }));
            auto out = r.render (src, nullptr, { 512 });
            for (int c = 0; c < 2; ++c)
                for (int i = 0; i < out.getNumSamples(); ++i) REQUIRE (std::isfinite (out.getSample (c, i)));

            const std::string base = std::string (source) + "__" + models[m];
            writeWav (dir + "/" + base + "__uncomp.wav", out);
            manifest << base << "__uncomp.wav," << source << "," << models[m] << ",no,0," << db (rms (out)) << "," << db (peak (out)) << "," << thrText << "\n";

            const double gain = refRms / std::max (rms (out), 1.0e-12);
            out.applyGain ((float) gain);
            writeWav (dir + "/" + base + "__matched.wav", out);
            manifest << base << "__matched.wav," << source << "," << models[m] << ",yes," << db (gain) << "," << db (rms (out)) << ","
                     << db (peak (out)) << "," << thrText << "\n";
        }
    }
}
