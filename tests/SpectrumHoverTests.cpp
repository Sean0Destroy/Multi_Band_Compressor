// Peak call-out of the spectrum view: the 1 s dwell, jitter, resets, peak finding and placement.
// Deterministic: an injected clock, analyzers fed with known signals, no sleeps.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <memory>
#include <vector>

#include "ui/PeakHover.h"
#include "ui/PluginEditor.h"

using namespace tl;
using Catch::Matchers::WithinRel;

namespace
{
struct EditorCloser
{
    void operator() (juce::AudioProcessorEditor* ed) const
    {
        if (ed == nullptr) return;
        ed->processor.editorBeingDeleted (ed);
        delete ed;
    }
};

constexpr double kFs = 48000.0;

struct HoverRig
{
    PluginProcessor proc;
    std::unique_ptr<juce::AudioProcessorEditor, EditorCloser> holder { proc.createEditorAndMakeActive() };
    ui::PluginEditor* editor = dynamic_cast<ui::PluginEditor*> (holder.get());
    double nowMs = 5000.0;

    HoverRig()
    {
        REQUIRE (editor != nullptr);
        view().setClockForTesting ([this] { return nowMs; });
        view().outputAnalyzerForTesting().setSampleRate (kFs);
    }
    ui::SpectrumView& view() { return editor->getSpectrum(); }

    /** Replaces the output analysis with sines (hz, amplitude); a zero list is silence. */
    void feed (std::vector<std::pair<double, double>> tones)
    {
        auto& a = view().outputAnalyzerForTesting();
        a.reset();
        std::vector<float> block (8192, 0.0f);
        for (size_t i = 0; i < block.size(); ++i)
            for (auto [hz, amp] : tones)
                block[i] += (float) (amp * std::sin (juce::MathConstants<double>::twoPi * hz * (double) i / kFs));
        a.push (block.data(), (int) block.size());
        a.compute (1000.0f);
    }
    juce::Point<float> at (double hz, float dy = 0.0f)
    {
        return { view().xForFrequency (hz), view().plotBounds().getCentreY() + dy };
    }
};
}

TEST_CASE ("PeakHover: dwell boundary, jitter from the anchor, reset", "[ui][spectrum][hover][peakhover]")
{
    ui::PeakHover h;
    const ui::PeakHover::Peak peak { 1000.0, -20.0f };
    CHECK (h.state() == ui::PeakHover::State::Idle);

    h.update (juce::Point<float> (100.0f, 50.0f), 0.0, peak);
    CHECK (h.state() == ui::PeakHover::State::Pending);
    h.update (juce::Point<float> (100.0f, 50.0f), 999.0, peak);
    CHECK_FALSE (h.isVisible());
    h.update (juce::Point<float> (100.0f, 50.0f), 1000.0, peak);
    CHECK (h.isVisible());

    SECTION ("a pointer that leaves restarts from nothing")
    {
        h.update (std::nullopt, 1100.0, peak);
        CHECK (h.state() == ui::PeakHover::State::Idle);
        h.update (juce::Point<float> (100.0f, 50.0f), 1200.0, peak);
        h.update (juce::Point<float> (100.0f, 50.0f), 2199.0, peak);
        CHECK_FALSE (h.isVisible());
        h.update (juce::Point<float> (100.0f, 50.0f), 2200.0, peak);
        CHECK (h.isVisible());
    }
    SECTION ("a vanished peak resets")
    {
        h.update (juce::Point<float> (100.0f, 50.0f), 1100.0, std::nullopt);
        CHECK (h.state() == ui::PeakHover::State::Idle);
    }
    SECTION ("hysteresis: within 1/6 octave keeps the target, beyond it starts over")
    {
        h.update (juce::Point<float> (100.0f, 50.0f), 1100.0, ui::PeakHover::Peak { 1000.0 * std::pow (2.0, 0.15), -20.0f });
        CHECK (h.isVisible());
        CHECK_THAT (h.target().hz, WithinRel (1000.0, 1.0e-9));   // the label does not jump around
        h.update (juce::Point<float> (100.0f, 50.0f), 1200.0, ui::PeakHover::Peak { 1000.0 * std::pow (2.0, 0.2), -20.0f });
        CHECK (h.state() == ui::PeakHover::State::Pending);
        h.update (juce::Point<float> (100.0f, 50.0f), 2199.0, ui::PeakHover::Peak { 1000.0 * std::pow (2.0, 0.2), -20.0f });
        CHECK_FALSE (h.isVisible());
        h.update (juce::Point<float> (100.0f, 50.0f), 2200.0, ui::PeakHover::Peak { 1000.0 * std::pow (2.0, 0.2), -20.0f });
        CHECK (h.isVisible());
    }
}

TEST_CASE ("PeakHover: jitter is measured from the anchor, not accumulated", "[ui][spectrum][hover][peakhover]")
{
    const ui::PeakHover::Peak peak { 1000.0, -20.0f };

    SECTION ("5 px keeps the dwell, 7 px restarts it")
    {
        ui::PeakHover h;
        h.update (juce::Point<float> (100.0f, 50.0f), 0.0, peak);
        h.update (juce::Point<float> (105.0f, 50.0f), 500.0, peak);
        h.update (juce::Point<float> (100.0f, 53.0f), 1000.0, peak);
        CHECK (h.isVisible());

        ui::PeakHover k;
        k.update (juce::Point<float> (100.0f, 50.0f), 0.0, peak);
        k.update (juce::Point<float> (107.0f, 50.0f), 500.0, peak);
        k.update (juce::Point<float> (107.0f, 50.0f), 1000.0, peak);
        CHECK_FALSE (k.isVisible());
        k.update (juce::Point<float> (107.0f, 50.0f), 1500.0, peak);   // 1000 ms after the restart
        CHECK (k.isVisible());
    }
    SECTION ("ten 2 px steps in one direction drift out of the anchor radius")
    {
        ui::PeakHover h;
        h.update (juce::Point<float> (100.0f, 50.0f), 0.0, peak);
        for (int i = 1; i <= 10; ++i)
            h.update (juce::Point<float> (100.0f + 2.0f * (float) i, 50.0f), 100.0 * i, peak);
        // At 1000 ms the pointer is 20 px from the original anchor: no reveal.
        CHECK_FALSE (h.isVisible());
        CHECK (h.anchor().x > 100.0f);
    }
}

TEST_CASE ("Spectrum hover: a fresh view is hidden and silent data shows nothing", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    CHECK_FALSE (v.isPeakCalloutVisible());
    CHECK (v.getPeakCalloutBounds().isEmpty());

    r.feed ({});
    v.hoverAt (r.at (1000.0));
    r.nowMs += 1500.0;
    v.updatePeakHover();
    CHECK_FALSE (v.isPeakCalloutVisible());
    r.nowMs += 5000.0;
    v.updatePeakHover();
    CHECK_FALSE (v.isPeakCalloutVisible());
}

TEST_CASE ("Spectrum hover: reveal exactly at one second", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.feed ({ { 1000.0, 0.5 } });

    v.hoverAt (r.at (1000.0));
    r.nowMs += 999.0;
    v.updatePeakHover();
    CHECK_FALSE (v.isPeakCalloutVisible());
    r.nowMs += 1.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    CHECK_FALSE (v.getPeakCalloutBounds().isEmpty());

    SECTION ("exit hides, and re-entering needs a fresh second")
    {
        v.hoverExit();
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 10.0;
        v.hoverAt (r.at (1000.0));
        r.nowMs += 999.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 1.0;
        v.updatePeakHover();
        CHECK (v.isPeakCalloutVisible());
    }
    SECTION ("resetPeakHover hides and demands a fresh second")
    {
        v.resetPeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        v.updatePeakHover();                 // the same UI tick: a new dwell starts now
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 999.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 1.0;
        v.updatePeakHover();
        CHECK (v.isPeakCalloutVisible());
    }
    SECTION ("a mouse press cancels it until the pointer moves again")
    {
        const auto p = r.at (1000.0);
        v.mouseDown (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &v, &v, juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), 1, false));
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 5000.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        v.endDrag();
    }
    SECTION ("a drag in progress hides it")
    {
        v.beginDrag (r.at (1000.0));
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        v.endDrag();
    }
}

TEST_CASE ("Spectrum hover: jitter on the view", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.feed ({ { 1000.0, 0.5 } });

    SECTION ("5 px keeps the dwell")
    {
        auto p = r.at (1000.0);
        v.hoverAt (p);
        r.nowMs += 500.0;
        v.hoverAt (p + juce::Point<float> (5.0f, 0.0f));
        r.nowMs += 500.0;
        v.updatePeakHover();
        CHECK (v.isPeakCalloutVisible());
    }
    SECTION ("7 px restarts it")
    {
        auto p = r.at (1000.0);
        v.hoverAt (p);
        r.nowMs += 500.0;
        v.hoverAt (p + juce::Point<float> (7.0f, 0.0f));
        r.nowMs += 500.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 500.0;
        v.updatePeakHover();
        CHECK (v.isPeakCalloutVisible());
    }
}

TEST_CASE ("Spectrum hover: a band under the pointer has priority", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.proc.getBandSlots().createBand();      // 20-120 Hz
    r.editor->refreshFromProcessor();
    r.feed ({ { 1000.0, 0.5 } });

    // Away from the band the peak is found as usual.
    v.hoverAt (r.at (1000.0));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());

    // Onto the band's dot: hit-test returns a slot, so the call-out goes and stays away.
    const auto dot = v.dotPosition (1);
    REQUIRE (v.hitTestAt (dot).slot == 1);
    v.hoverAt (dot);
    CHECK_FALSE (v.isPeakCalloutVisible());
    r.nowMs += 5000.0;
    v.updatePeakHover();
    CHECK_FALSE (v.isPeakCalloutVisible());
}

TEST_CASE ("Spectrum hover: peak frequency from the analyzer bins", "[ui][spectrum][hover]")
{
    // 4096-point FFT at 48 kHz: 11.7 Hz bins. A Hann-windowed sine read through a parabola on the
    // dB of three bins lands within a small fraction of a bin; 3 % is far looser than that even
    // at 1 kHz (about 0.12 bin of slack would be 1.4 Hz).
    HoverRig r;
    auto& v = r.view();
    for (double hz : { 1000.0, 6400.0, 235.0 })
    {
        INFO ("tone " << hz);
        r.feed ({ { hz, 0.5 } });
        v.hoverAt (r.at (hz, 0.0f));
        r.nowMs += 1000.0;
        v.updatePeakHover();
        REQUIRE (v.isPeakCalloutVisible());
        CHECK_THAT (v.getPeakCalloutHz(), WithinRel (hz, 0.03));
        v.hoverExit();
    }
}

TEST_CASE ("Spectrum hover: the peak must be near the pointer and stands out", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.feed ({ { 1000.0, 0.5 } });

    SECTION ("far from the peak nothing qualifies")
    {
        v.hoverAt (r.at (4000.0));
        r.nowMs += 2000.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
    }
    SECTION ("within reach it does")
    {
        v.hoverAt ({ v.xForFrequency (1000.0) + 20.0f, v.plotBounds().getCentreY() });
        r.nowMs += 1000.0;
        v.updatePeakHover();
        CHECK (v.isPeakCalloutVisible());
    }
    SECTION ("broadband noise has no peak with 6 dB prominence")
    {
        auto& a = v.outputAnalyzerForTesting();
        a.reset();
        juce::Random rng (7);
        std::vector<float> block (16384);
        for (auto& s : block) s = 0.2f * (rng.nextFloat() * 2.0f - 1.0f);
        a.push (block.data(), (int) block.size());
        a.compute (1000.0f);
        // The 1/6-octave average of white noise is flat to a fraction of a dB above ~1 kHz.
        v.hoverAt (r.at (8000.0));
        r.nowMs += 1000.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
    }
}

TEST_CASE ("Spectrum hover: a peak that moves a little keeps the target, a far one resets", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.feed ({ { 1000.0, 0.5 } });
    v.hoverAt (r.at (1000.0));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    const double before = v.getPeakCalloutHz();

    r.feed ({ { 1000.0 * std::pow (2.0, 0.1), 0.5 } });   // 0.1 octave: about 6 px at this scale
    r.nowMs += 10.0;
    v.updatePeakHover();
    CHECK (v.isPeakCalloutVisible());
    CHECK_THAT (v.getPeakCalloutHz(), WithinRel (before, 1.0e-9));

    r.feed ({ { 1000.0 * std::pow (2.0, 0.3), 0.5 } });   // beyond 1/6 octave
    r.nowMs += 10.0;
    v.updatePeakHover();
    CHECK_FALSE (v.isPeakCalloutVisible());
}

TEST_CASE ("Spectrum hover: the call-out stays inside the plot and off the handles", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    const auto plot = v.plotBounds();

    for (double hz : { 17000.0, 15000.0, 12000.0, 50.0 })
    {
        INFO ("tone " << hz);
        r.feed ({ { hz, 0.9 } });
        v.hoverAt (r.at (hz, 0.0f));
        r.nowMs += 1000.0;
        v.updatePeakHover();
        REQUIRE (v.isPeakCalloutVisible());
        CHECK (plot.contains (v.getPeakCalloutBounds()));
        v.hoverExit();
    }

    // With a band whose dot is where the preferred (up-right) placement would sit, the call-out moves.
    r.proc.getBandSlots().createBand();
    r.proc.getBandSlots().createBand();
    r.editor->refreshFromProcessor();
    r.feed ({ { 1000.0, 0.5 } });
    v.hoverAt (r.at (1000.0));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    for (int slot = 1; slot <= 2; ++slot)
        {
            CHECK_FALSE (v.getPeakCalloutBounds().intersects (juce::Rectangle<float> (14.0f, 14.0f).withCentre (v.dotPosition (slot))));
            CHECK (plot.contains (v.getPeakCalloutBounds()));
        }
}

TEST_CASE ("Spectrum hover: rendering is clean and allocation-free of components", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.feed ({ { 1000.0, 0.5 } });
    v.hoverAt (r.at (1000.0));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    CHECK (v.getNumChildComponents() == 0);    // painted, never a component that could take input

    juce::Image img (juce::Image::ARGB, v.getWidth(), v.getHeight(), true);
    juce::Graphics g (img);
    v.paintEntireComponent (g, false);

    if (auto* dir = std::getenv ("TL_SCREENSHOT_DIR"))
        if (juce::String (dir).isNotEmpty())
        {
            const auto out = juce::File (juce::String (dir));
            out.createDirectory();
            juce::PNGImageFormat png;
            juce::FileOutputStream stream (out.getChildFile ("spectrum-callout.png"));
            if (stream.openedOk()) { stream.setPosition (0); stream.truncate(); png.writeImageToStream (img, stream); }
        }
}

TEST_CASE ("Spectrum hover: a peak inside a band's body is read; its handles still block", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.proc.getBandSlots().createBand();      // 20-120 Hz
    r.proc.getBandSlots().createBand();      // 120-400 Hz
    r.editor->refreshFromProcessor();
    r.editor->selectSlot (2);
    r.feed ({ { 300.0, 0.5 } });

    // Inside band 2's range, away from its dot, arrow and edges: a body hit, which does not block.
    juce::Point<float> p;
    bool found = false;
    for (float dy = -80.0f; dy <= 80.0f && ! found; dy += 4.0f)
    {
        p = r.at (300.0, dy);
        const auto hit = v.hitTestAt (p);
        found = hit.slot == 2 && hit.part == ui::SpectrumView::Part::Body;
    }
    REQUIRE (found);
    v.hoverAt (p);
    r.nowMs += 999.0;
    v.updatePeakHover();
    CHECK_FALSE (v.isPeakCalloutVisible());
    r.nowMs += 1.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    CHECK_THAT (v.getPeakCalloutHz(), WithinRel (300.0, 0.03));

    // Moving onto the band's dot (a handle) hides it again.
    v.hoverAt (v.dotPosition (2));
    CHECK_FALSE (v.isPeakCalloutVisible());
}

TEST_CASE ("Spectrum hover: the editor resets it on tab change, resize, scale change and reopening", "[ui][spectrum][hover][editor]")
{
    HoverRig r;
    auto& v = r.view();
    const auto reveal = [&]
    {
        r.feed ({ { 1000.0, 0.5 } });
        v.hoverAt (r.at (1000.0));
        r.nowMs += 1000.0;
        v.updatePeakHover();
        REQUIRE (v.isPeakCalloutVisible());
    };

    SECTION ("view tab change, and a fresh second when the spectrum returns")
    {
        reveal();
        r.editor->setView (ui::PluginEditor::View::Dynamics);
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.editor->setView (ui::PluginEditor::View::Spectrum);
        r.feed ({ { 1000.0, 0.5 } });
        v.hoverAt (r.at (1000.0));
        r.nowMs += 999.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 1.0;
        v.updatePeakHover();
        CHECK (v.isPeakCalloutVisible());
    }
    SECTION ("window resize")
    {
        reveal();
        r.editor->setSize (r.editor->getWidth() + 40, r.editor->getHeight());
        CHECK_FALSE (v.isPeakCalloutVisible());
    }
    SECTION ("scale change")
    {
        reveal();
        r.editor->setUiScalePercent (125);
        CHECK_FALSE (v.isPeakCalloutVisible());
    }
    SECTION ("a reopened editor starts hidden")
    {
        reveal();
        r.holder.reset();
        r.holder.reset (r.proc.createEditorAndMakeActive());
        r.editor = dynamic_cast<ui::PluginEditor*> (r.holder.get());
        REQUIRE (r.editor != nullptr);
        CHECK_FALSE (r.editor->getSpectrum().isPeakCalloutVisible());
    }
}
