// CPU benchmark (NOT a test; not registered with ctest).
// Reports ns per sample frame and % of real time for the processor and the bare engine.
// Numbers from shared / virtualised machines are indicative only.
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "PluginProcessor.h"
#include "dsp/A3RegionEngine.h"

namespace
{
struct Result { double nsPerFrame, percentRealtime; };

void fillNoise (juce::AudioBuffer<float>& b, float amplitude, std::uint32_t seed)
{
    std::uint32_t s = seed * 2654435761u + 1u;
    for (int c = 0; c < b.getNumChannels(); ++c)
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            s ^= s << 13; s ^= s >> 17; s ^= s << 5;
            b.setSample (c, i, amplitude * ((float) s / 2147483648.0f - 1.0f));
        }
}

void setBand (tl::PluginProcessor& p, int slot, const char* suffix, float plain)
{
    auto* prm = p.getState().getParameter (tl::schema::bandParamId (slot, suffix));
    prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
}

void setGlobal (tl::PluginProcessor& p, const char* id, float plain)
{
    auto* prm = p.getState().getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (plain));
}

/** Median of `repeats` runs over `seconds` of audio, processed in place block by block. */
template <typename ProcessFn>
Result measure (ProcessFn&& process, double fs, int block, int channels, double seconds, int repeats)
{
    const int total = (int) (seconds * fs);
    juce::AudioBuffer<float> source (channels, total);
    fillNoise (source, 0.5f, 7u);
    juce::AudioBuffer<float> work (channels, block);

    std::vector<double> runs;
    volatile float sink = 0.0f;
    for (int r = 0; r < repeats; ++r)
    {
        const auto t0 = std::chrono::steady_clock::now();
        for (int pos = 0; pos + block <= total; pos += block)
        {
            for (int c = 0; c < channels; ++c) work.copyFrom (c, 0, source, c, pos, block);
            process (work);
            sink = sink + work.getSample (0, block - 1);
        }
        const auto t1 = std::chrono::steady_clock::now();
        runs.push_back (std::chrono::duration<double> (t1 - t0).count());
    }
    std::sort (runs.begin(), runs.end());
    const double t = runs[runs.size() / 2];
    const double frames = (double) (total / block * block);
    return { t / frames * 1e9, t / (frames / fs) * 100.0 };
}

void report (const char* name, Result r)
{
    std::printf ("%-58s %9.1f ns/frame  %6.2f %% realtime\n", name, r.nsPerFrame, r.percentRealtime);
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInit;
    const double fs = 48000.0;
    const int block = 128;
    const double seconds = argc > 1 ? std::atof (argv[1]) : 10.0;
    const int repeats = 5;

    std::printf ("Tone Legion Multiband benchmark: fs %.0f Hz, block %d, stereo, %.1f s audio x %d (median)\n", fs, block, seconds, repeats);
    std::printf ("Indicative only on shared or virtualised machines.\n\n");

    struct Scenario { const char* name; int bands; float thresh; int detMode; bool linkHalf; bool overlapBlend = false; float character = 0.0f;
                     int model = 0; float modelColour = 50.0f; };   // model: 0 Precision, 1 FET, 2 Opto, 3 alternating FET/Opto
    for (auto sc : { Scenario { "processor, 8 bands, compressing (peak)", 8, -30.0f, 0, false },
                     Scenario { "processor, 8 bands, compressing (peak), overlap Blend", 8, -30.0f, 0, false, true },
                     Scenario { "processor, 8 bands, compressing (peak), character 50%", 8, -30.0f, 0, false, false, 50.0f },
                     Scenario { "processor, 8 bands, compressing (blend, link 50%)", 8, -30.0f, 2, true },
                     Scenario { "processor, 8 bands, below threshold", 8, 12.0f, 0, false },
                     Scenario { "processor, 1 band, compressing (peak)", 1, -30.0f, 0, false },
                     Scenario { "processor, 0 bands (pass-through)", 0, 0.0f, 0, false },
                     Scenario { "processor, 8 bands FET Classic, colour 0%", 8, -30.0f, 0, false, false, 0.0f, 1, 0.0f },
                     Scenario { "processor, 8 bands FET Classic, colour 50%", 8, -30.0f, 0, false, false, 0.0f, 1, 50.0f },
                     Scenario { "processor, 8 bands Opto Leveler, colour 0%", 8, -30.0f, 0, false, false, 0.0f, 2, 0.0f },
                     Scenario { "processor, 8 bands Opto Leveler, colour 50%", 8, -30.0f, 0, false, false, 0.0f, 2, 50.0f },
                     Scenario { "processor, 8 bands FET/Opto mixed, colour 50%, Blend", 8, -30.0f, 0, false, true, 0.0f, 3, 50.0f },
                     Scenario { "processor, 8 bands FET, colour 50%, character 50%", 8, -30.0f, 0, false, false, 50.0f, 1, 50.0f } })
    {
        tl::PluginProcessor p;
        for (int i = 0; i < sc.bands; ++i) p.getBandSlots().createBand();
        for (int s = 1; s <= sc.bands; ++s)
        {
            setBand (p, s, "thresh", sc.thresh);
            setBand (p, s, "detMode", (float) sc.detMode);
            if (sc.linkHalf) setBand (p, s, "link", 50.0f);
            if (sc.character > 0.0f) setBand (p, s, "character", sc.character);
            if (sc.model > 0)
            {
                setBand (p, s, "model", (float) (sc.model == 3 ? 1 + (s % 2) : sc.model));
                setBand (p, s, "modelColour", sc.modelColour);
            }
        }
        if (sc.overlapBlend) setGlobal (p, "overlapMode", 1.0f);
        p.setRateAndBufferSizeDetails (fs, block);
        p.prepareToPlay (fs, block);
        juce::MidiBuffer midi;
        report (sc.name, measure ([&] (juce::AudioBuffer<float>& b) { p.processBlock (b, midi); }, fs, block, 2, seconds, repeats));
    }

    // Oversampling: the colour stage and the output clipper, no bands, at each factor.
    for (int stages = 1; stages <= 3; ++stages)
        for (const bool clipper : { false, true })
        {
            tl::PluginProcessor p;
            if (clipper)
            {
                setGlobal (p, "clipMode", 2.0f);
                setGlobal (p, "clipCeiling", -6.0f);
                setGlobal (p, "clipOversampling", (float) stages);
            }
            else
            {
                setGlobal (p, "charModel", 1.0f);
                setGlobal (p, "charDrive", 50.0f);
                setGlobal (p, "oversampling", (float) stages);
            }
            p.setRateAndBufferSizeDetails (fs, block);
            p.prepareToPlay (fs, block);
            juce::MidiBuffer midi;
            const auto name = juce::String ("processor, 0 bands, ") + (clipper ? "hard clipper" : "warm FET colour")
                              + " at " + juce::String (1 << stages) + "x";
            report (name.toRawUTF8(), measure ([&] (juce::AudioBuffer<float>& b) { p.processBlock (b, midi); }, fs, block, 2, seconds, repeats));
        }

    {
        tl::dsp::A3RegionEngine e;
        e.prepare (fs, block);
        tl::dsp::EngineSettings s;
        for (int i = 0; i < tl::dsp::kMaxBands; ++i)
        {
            s.usedMask |= 1u << i;
            s.bands[(size_t) i].fLoHz = tl::schema::slotDefaultLo (i + 1);
            s.bands[(size_t) i].fHiHz = tl::schema::slotDefaultHi (i + 1);
            s.bands[(size_t) i].thresholdDb = -30.0f;
        }
        report ("engine only, 8 bands, compressing (peak)", measure ([&] (juce::AudioBuffer<float>& b)
        {
            e.setSettings (s);
            e.process (b.getArrayOfWritePointers(), 2, b.getNumSamples());
        }, fs, block, 2, seconds, repeats));
    }
    return 0;
}
