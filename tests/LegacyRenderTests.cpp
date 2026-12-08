// Legacy render fixture (M3-A). Renders a fixed set of Precision-only sessions through the whole
// plugin and fingerprints the output bits. It never runs by default (hidden tag): it is run by hand
// on one platform/compiler against two builds, the pinned baseline and the candidate, to prove
// that sessions which never select an analog model render bit-identically.
//
//   TL_LEGACY_OUT=<file>   write "<scenario> <hash> <samples>" lines (and <file>.<scenario>.f32)
//   TL_LEGACY_REF=<file>   compare every scenario's hash with that file (REQUIRE equality)
//
// Only the public plugin API that existed at the baseline is used, so the same file builds there.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "support/DspTestSupport.h"
#include "support/OfflineRenderer.h"

using namespace tl;
using namespace tl::test;

namespace
{
constexpr double kFs = 48000.0;

std::uint64_t fnv1a (const juce::AudioBuffer<float>& b)
{
    std::uint64_t h = 1469598103934665603ull;
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        const auto* bytes = reinterpret_cast<const unsigned char*> (b.getReadPointer (c));
        for (size_t i = 0; i < (size_t) b.getNumSamples() * sizeof (float); ++i)
        {
            h ^= bytes[i];
            h *= 1099511628211ull;
        }
    }
    return h;
}

/** Programme-like test signal: noise bursts with a slow level envelope plus a low tone and a kick-like decay. */
juce::AudioBuffer<float> programme (int channels, int n, std::uint32_t seed)
{
    auto b = makeNoise (channels, n, seed, 0.5f);
    for (int c = 0; c < channels; ++c)
    {
        auto* x = b.getWritePointer (c);
        for (int i = 0; i < n; ++i)
        {
            const double t = (double) i / kFs;
            const double env = 0.15 + 0.85 * (0.5 + 0.5 * std::sin (2.0 * 3.141592653589793 * 1.3 * t + 0.7 * c));
            const double hit = std::exp (-40.0 * std::fmod (t, 0.375));
            x[i] = (float) (env * x[i] + 0.4 * std::sin (2.0 * 3.141592653589793 * 82.0 * t) + 0.6 * hit * std::sin (2.0 * 3.141592653589793 * 55.0 * t));
        }
    }
    return b;
}

struct Scenario
{
    std::string name;
    int channels = 2;
    int sidechain = 0;
    std::function<void (PluginProcessor&)> setup;
};

std::vector<Scenario> scenarios()
{
    std::vector<Scenario> s;

    s.push_back ({ "one_band_default", 2, 0, [] (PluginProcessor& p) {
        p.getBandSlots().createBand();
        setBand (p, 1, "thresh", -30.0f);
    } });

    s.push_back ({ "three_bands_mixed", 2, 0, [] (PluginProcessor& p) {
        for (int i = 0; i < 3; ++i) p.getBandSlots().createBand();
        setBand (p, 1, "fLo", 40.0f);   setBand (p, 1, "fHi", 180.0f);  setBand (p, 1, "thresh", -28.0f);
        setBand (p, 1, "ratio", 4.0f);  setBand (p, 1, "attack", 3.0f); setBand (p, 1, "release", 80.0f);
        setBand (p, 1, "link", 50.0f);  setBand (p, 1, "character", 40.0f);
        setBand (p, 2, "fLo", 150.0f);  setBand (p, 2, "fHi", 1200.0f); setBand (p, 2, "thresh", -24.0f);
        setBand (p, 2, "stereoMode", 4.0f); setBand (p, 2, "width", 150.0f); setBand (p, 2, "makeup", 3.0f);
        setBand (p, 2, "mix", 70.0f);
        setBand (p, 3, "fLo", 1000.0f); setBand (p, 3, "fHi", 9000.0f); setBand (p, 3, "thresh", -35.0f);
        setBand (p, 3, "ratio", 100.0f); setBand (p, 3, "knee", 0.0f); setBand (p, 3, "range", 12.0f);
    } });

    s.push_back ({ "lookahead_os_clip", 2, 0, [] (PluginProcessor& p) {
        for (int i = 0; i < 2; ++i) p.getBandSlots().createBand();
        setBand (p, 1, "fLo", 60.0f);  setBand (p, 1, "fHi", 400.0f); setBand (p, 1, "thresh", -30.0f);
        setBand (p, 1, "lookahead", 5.0f);
        setBand (p, 2, "fLo", 2000.0f); setBand (p, 2, "fHi", 8000.0f); setBand (p, 2, "thresh", -30.0f);
        setPlain (p, "oversampling", 1.0f);
        setPlain (p, "charModel", 1.0f);
        setPlain (p, "charDrive", 35.0f);
        setPlain (p, "clipMode", 1.0f);
        setPlain (p, "inGain", 6.0f);
    } });

    s.push_back ({ "blend_up_timing_rms_sidechain", 2, 2, [] (PluginProcessor& p) {
        for (int i = 0; i < 3; ++i) p.getBandSlots().createBand();
        setPlain (p, "overlapMode", 1.0f);
        setBand (p, 1, "fLo", 80.0f);   setBand (p, 1, "fHi", 600.0f);  setBand (p, 1, "thresh", -26.0f);
        setBand (p, 1, "adaptRel", 60.0f); setBand (p, 1, "freqRel", 40.0f); setBand (p, 1, "transient", 50.0f);
        setBand (p, 2, "fLo", 400.0f);  setBand (p, 2, "fHi", 3000.0f); setBand (p, 2, "thresh", -40.0f);
        setBand (p, 2, "dynDir", 1.0f); setBand (p, 2, "detMode", 1.0f); setBand (p, 2, "rmsTime", 20.0f);
        setBand (p, 3, "fLo", 2500.0f); setBand (p, 3, "fHi", 12000.0f); setBand (p, 3, "thresh", -30.0f);
        setBand (p, 3, "scSource", 1.0f); setBand (p, 3, "scChan", 1.0f); setBand (p, 3, "detMode", 2.0f);
    } });

    s.push_back ({ "low_latency_mono", 1, 0, [] (PluginProcessor& p) {
        for (int i = 0; i < 2; ++i) p.getBandSlots().createBand();
        setBand (p, 1, "thresh", -30.0f); setBand (p, 1, "lookahead", 3.0f);
        setBand (p, 2, "fLo", 500.0f); setBand (p, 2, "fHi", 5000.0f); setBand (p, 2, "thresh", -25.0f);
        setPlain (p, "oversampling", 2.0f);
        setPlain (p, "lowLatency", 1.0f);
    } });

    s.push_back ({ "a3_engine", 2, 0, [] (PluginProcessor& p) {
        for (int i = 0; i < 2; ++i) p.getBandSlots().createBand();
        p.setEngineKind (dsp::EngineKind::A3);
        setBand (p, 1, "fLo", 100.0f); setBand (p, 1, "fHi", 800.0f); setBand (p, 1, "thresh", -30.0f);
        setBand (p, 2, "fLo", 600.0f); setBand (p, 2, "fHi", 6000.0f); setBand (p, 2, "thresh", -30.0f);
        setBand (p, 2, "stereoMode", 2.0f);
    } });

    return s;
}

std::map<std::string, std::string> readRef (const std::string& path)
{
    std::map<std::string, std::string> m;
    std::ifstream f (path);
    std::string name, hash, count;
    while (f >> name >> hash >> count)
        m[name] = hash;
    return m;
}
} // namespace

TEST_CASE ("Legacy Precision renders (baseline fingerprint)", "[.][legacy]")
{
    const char* out = std::getenv ("TL_LEGACY_OUT");
    const char* ref = std::getenv ("TL_LEGACY_REF");
    REQUIRE ((out != nullptr || ref != nullptr));

    std::ofstream outFile;
    if (out != nullptr) outFile.open (out);
    const auto expected = ref != nullptr ? readRef (ref) : std::map<std::string, std::string> {};

    const int n = (int) (4.0 * kFs);
    for (const auto& sc : scenarios())
    {
        auto proc = std::make_unique<PluginProcessor>();
        OfflineRenderer renderer { *proc };
        sc.setup (*proc);
        REQUIRE (renderer.prepare (kFs, 512, { sc.channels, sc.sidechain }));
        const auto in = programme (sc.channels, n, 7u);
        const auto side = programme (std::max (1, sc.sidechain), n, 11u);
        const auto y = renderer.render (in, sc.sidechain > 0 ? &side : nullptr, { 128, 37, 512, 1, 300 });

        std::ostringstream hex;
        hex << std::hex << fnv1a (y);
        INFO (sc.name);

        if (out != nullptr)
        {
            outFile << sc.name << ' ' << hex.str() << ' ' << y.getNumSamples() * y.getNumChannels() << '\n';
            std::ofstream raw (std::string (out) + "." + sc.name + ".f32", std::ios::binary);
            for (int c = 0; c < y.getNumChannels(); ++c)
                raw.write (reinterpret_cast<const char*> (y.getReadPointer (c)), (std::streamsize) (sizeof (float) * (size_t) y.getNumSamples()));
        }
        if (ref != nullptr)
        {
            REQUIRE (expected.count (sc.name) == 1);
            CHECK (expected.at (sc.name) == hex.str());
        }
    }
}
