// Peak call-out of the spectrum view: the 1 s dwell, jitter, resets, peak finding and placement.
// Deterministic: an injected clock, analyzers fed with known signals, no sleeps.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <memory>
#include <vector>

#include "ParameterSchema.h"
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
    SECTION ("hysteresis: within 1/6 octave keeps the dwell and follows the peak, beyond it starts over")
    {
        h.update (juce::Point<float> (100.0f, 50.0f), 1100.0, ui::PeakHover::Peak { 1000.0 * std::pow (2.0, 0.15), -20.0f });
        CHECK (h.isVisible());
        CHECK_THAT (h.target().hz, WithinRel (1000.0 * std::pow (2.0, 0.15), 1.0e-9));   // the current measurement
        CHECK_THAT (h.identityHz(), WithinRel (1000.0, 1.0e-9));                          // the identity stays
        h.update (juce::Point<float> (100.0f, 50.0f), 1200.0, ui::PeakHover::Peak { 1000.0 * std::pow (2.0, 0.2), -20.0f });
        CHECK (h.state() == ui::PeakHover::State::Pending);
        h.update (juce::Point<float> (100.0f, 50.0f), 2199.0, ui::PeakHover::Peak { 1000.0 * std::pow (2.0, 0.2), -20.0f });
        CHECK_FALSE (h.isVisible());
        h.update (juce::Point<float> (100.0f, 50.0f), 2200.0, ui::PeakHover::Peak { 1000.0 * std::pow (2.0, 0.2), -20.0f });
        CHECK (h.isVisible());
    }
}

TEST_CASE ("PeakHover: a moving peak updates the measurement, the identity stays", "[ui][spectrum][hover][peakhover]")
{
    const juce::Point<float> p (100.0f, 50.0f);

    SECTION ("1000 Hz to 1050 Hz while pending and visible")
    {
        ui::PeakHover h;
        h.update (p, 0.0, ui::PeakHover::Peak { 1000.0, -20.0f });
        h.update (p, 500.0, ui::PeakHover::Peak { 1050.0, -18.0f });
        CHECK (h.state() == ui::PeakHover::State::Pending);
        CHECK_THAT (h.target().hz, WithinRel (1050.0, 1.0e-12));
        CHECK (h.target().db == -18.0f);
        h.update (p, 1000.0, ui::PeakHover::Peak { 1060.0, -19.0f });
        CHECK (h.isVisible());
        CHECK_THAT (h.target().hz, WithinRel (1060.0, 1.0e-12));
        CHECK_THAT (h.identityHz(), WithinRel (1000.0, 1.0e-12));
    }
    SECTION ("a chain of small moves cannot carry the target past 1/6 octave from where it began")
    {
        ui::PeakHover h;
        double hz = 1000.0;
        h.update (p, 0.0, ui::PeakHover::Peak { hz, -20.0f });
        for (int i = 1; i <= 3; ++i)          // each step 0.06 oct; 0.18 total > 1/6
        {
            hz *= std::pow (2.0, 0.06);
            h.update (p, 100.0 * i, ui::PeakHover::Peak { hz, -20.0f });
            if (i < 3) CHECK_THAT (h.identityHz(), WithinRel (1000.0, 1.0e-12));
        }
        CHECK (h.state() == ui::PeakHover::State::Pending);
        CHECK_THAT (h.identityHz(), WithinRel (hz, 1.0e-12));   // a fresh dwell began at step 3
        h.update (p, 1299.0, ui::PeakHover::Peak { hz, -20.0f });
        CHECK_FALSE (h.isVisible());                            // 1000 ms from step 3 (t = 300) is t = 1300
        h.update (p, 1300.0, ui::PeakHover::Peak { hz, -20.0f });
        CHECK (h.isVisible());
    }
    SECTION ("target loss and invalid data reset")
    {
        ui::PeakHover h;
        h.update (p, 0.0, ui::PeakHover::Peak { 1000.0, -20.0f });
        h.update (p, 1000.0, ui::PeakHover::Peak { 1000.0, -20.0f });
        REQUIRE (h.isVisible());
        h.update (p, 1100.0, std::nullopt);
        CHECK (h.state() == ui::PeakHover::State::Idle);
        CHECK_FALSE (h.isVisible());

        h.update (p, 1200.0, ui::PeakHover::Peak { 1000.0, -20.0f });
        REQUIRE (h.state() == ui::PeakHover::State::Pending);
        h.update (p, 1300.0, ui::PeakHover::Peak { std::nan (""), -20.0f });
        CHECK (h.state() == ui::PeakHover::State::Idle);
        h.update (p, 1400.0, ui::PeakHover::Peak { 1000.0, -20.0f });
        h.update (p, 1500.0, ui::PeakHover::Peak { 1000.0, std::nanf ("") });
        CHECK (h.state() == ui::PeakHover::State::Idle);
        h.update (p, 1600.0, ui::PeakHover::Peak { 1000.0, -20.0f });
        h.update (p, std::nan (""), ui::PeakHover::Peak { 1000.0, -20.0f });
        CHECK (h.state() == ui::PeakHover::State::Idle);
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

    const double moved = 1000.0 * std::pow (2.0, 0.1);
    r.feed ({ { moved, 0.5 } });   // 0.1 octave: about 6 px at this scale
    r.nowMs += 10.0;
    v.updatePeakHover();
    CHECK (v.isPeakCalloutVisible());
    CHECK (v.getPeakCalloutHz() != before);                      // follows the peak, no stale frequency
    CHECK_THAT (v.getPeakCalloutHz(), WithinRel (moved, 0.03));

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

TEST_CASE ("Spectrum hover: a moving peak is followed within the hysteresis, a chain of moves is not", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.feed ({ { 1000.0, 0.5 } });
    const auto p = r.at (1000.0);
    v.hoverAt (p);
    r.nowMs += 500.0;
    v.updatePeakHover();

    const double moved = 1050.0;                       // 0.07 octave
    r.feed ({ { moved, 0.5 } });
    r.nowMs += 500.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    CHECK_THAT (v.getPeakCalloutHz(), WithinRel (moved, 0.03));
    CHECK (v.getPeakCalloutHz() > 1020.0);             // not the stale 1000 Hz

    // Chain: 1050 -> 1100 -> 1150 Hz; 1150 is 0.2 octave from where the dwell began.
    for (double hz : { 1100.0, 1150.0 })
    {
        r.feed ({ { hz, 0.5 } });
        r.nowMs += 10.0;
        v.updatePeakHover();
    }
    CHECK_FALSE (v.isPeakCalloutVisible());            // beyond 1/6 octave: a fresh, hidden dwell
}

TEST_CASE ("Spectrum hover: losing the peak or invalid data hides the call-out", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.feed ({ { 1000.0, 0.5 } });
    v.hoverAt (r.at (1000.0));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());

    SECTION ("silence")
    {
        r.feed ({});
        r.nowMs += 10.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        CHECK (v.getPeakCalloutBounds().isEmpty());
        CHECK_FALSE (v.isPeakCalloutSuppressed());
        // The peak returns: a fresh full second is needed.
        r.feed ({ { 1000.0, 0.5 } });
        r.nowMs += 10.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 1000.0;
        v.updatePeakHover();
        CHECK (v.isPeakCalloutVisible());
    }
    SECTION ("NaN data")
    {
        auto& a = v.outputAnalyzerForTesting();
        a.reset();
        std::vector<float> block (8192, std::nanf (""));
        a.push (block.data(), (int) block.size());
        a.compute (1000.0f);
        r.nowMs += 10.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
        r.nowMs += 5000.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
    }
}

TEST_CASE ("Spectrum hover: the nearest peak under the pointer is picked and is not stolen", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    // 1000 Hz (weak) and 1320 Hz (loud): 0.4 octave apart, both within the 24 px reach of a
    // pointer between them, each a separate local maximum with > 6 dB prominence.
    const double weak = 1000.0, loud = 1320.0;
    r.feed ({ { weak, 0.05 }, { loud, 0.5 } });

    const float xw = v.xForFrequency (weak), xl = v.xForFrequency (loud);
    const float px = xw + 13.0f;                      // nearer to the weak peak
    REQUIRE (std::abs (px - xl) > std::abs (px - xw));
    REQUIRE (std::abs (px - xl) <= 24.0f);
    const juce::Point<float> p (px, v.plotBounds().getCentreY());

    v.hoverAt (p);
    r.nowMs += 500.0;
    v.updatePeakHover();
    // Repeated updates through the dwell with fresh (identical) data: the louder peak never takes it.
    for (int i = 0; i < 4; ++i)
    {
        r.feed ({ { weak, 0.05 }, { loud, 0.5 } });
        r.nowMs += 100.0;
        v.updatePeakHover();
        CHECK_FALSE (v.isPeakCalloutVisible());
    }
    r.nowMs += 100.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    CHECK_THAT (v.getPeakCalloutHz(), WithinRel (weak, 0.03));

    // A meaningful move (past the 6 px jitter) towards the loud peak ends the dwell, and the
    // preference for the old target with it: the nearest peak is picked afresh.
    const juce::Point<float> q (xw + 19.5f, p.y);      // both peaks within reach (the weak one's trace column
                                                       // sits ~4 px below xw), the loud one nearer
    REQUIRE (std::abs (q.x - xl) < std::abs (q.x - xw));
    REQUIRE (std::abs (q.x - xw) <= 24.0f);
    REQUIRE (q.getDistanceFrom (p) > 6.0f);
    v.hoverAt (q);
    CHECK_FALSE (v.isPeakCalloutVisible());
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    CHECK_THAT (v.getPeakCalloutHz(), WithinRel (loud, 0.03));
}

TEST_CASE ("Spectrum hover: broadband material does not restart the dwell endlessly", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    auto& a = v.outputAnalyzerForTesting();
    juce::Random rng (42);

    // A -6 dBFS tone at 1 kHz over quiet noise: the tone is a clear peak (well over 6 dB above
    // the 1/6-octave-averaged noise), the noise itself is not. New noise each step, 100 ms steps.
    const auto refresh = [&]
    {
        a.reset();
        std::vector<float> block (8192);
        for (size_t i = 0; i < block.size(); ++i)
            block[i] = (float) (0.3 * std::sin (juce::MathConstants<double>::twoPi * 1000.0 * (double) i / kFs)) + 0.01f * (rng.nextFloat() * 2.0f - 1.0f);
        a.push (block.data(), (int) block.size());
        a.compute (1000.0f);
    };

    refresh();
    v.hoverAt (r.at (1000.0));
    for (int i = 0; i < 10; ++i)
    {
        r.nowMs += 100.0;
        refresh();
        v.updatePeakHover();
        if (i < 9) CHECK_FALSE (v.isPeakCalloutVisible());
    }
    // t = 1000 ms exactly: the tone reveals (deterministic for this seed; the tone dominates the noise).
    REQUIRE (v.isPeakCalloutVisible());
    CHECK_THAT (v.getPeakCalloutHz(), WithinRel (1000.0, 0.03));

    // Pure noise (no tone) at a spot with no qualifying peak stays hidden with no flicker.
    HoverRig q;
    auto& nv = q.view();
    auto& na = nv.outputAnalyzerForTesting();
    nv.hoverAt (q.at (8000.0));
    for (int i = 0; i < 15; ++i)
    {
        na.reset();
        std::vector<float> block (16384);
        for (auto& s : block) s = 0.2f * (rng.nextFloat() * 2.0f - 1.0f);
        na.push (block.data(), (int) block.size());
        na.compute (1000.0f);
        q.nowMs += 100.0;
        nv.updatePeakHover();
        CHECK_FALSE (nv.isPeakCalloutVisible());
    }
}

TEST_CASE ("Spectrum hover: a crowded layout never overlaps a handle; otherwise it is suppressed", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.proc.getBandSlots().createBand();
    r.proc.getBandSlots().createBand();
    r.proc.getBandSlots().createBand();
    r.editor->refreshFromProcessor();
    const auto plot = v.plotBounds();

    const auto checkClear = [&]
    {
        const auto b = v.getPeakCalloutBounds();
        CHECK (plot.contains (b));
        for (int slot = 1; slot <= 3; ++slot)
        {
            CHECK_FALSE (b.intersects (juce::Rectangle<float> (14.0f, 14.0f).withCentre (v.dotPosition (slot))));
            CHECK_FALSE (b.intersects (juce::Rectangle<float> (20.0f, 18.0f).withCentre (v.arrowPosition (slot))));
        }
    };

    int shownCount = 0;   // the overlap checks must actually run
    // Tones under every band's dot and arrow, and near the plot corners and edges.
    for (double hz : { 50.0, 200.0, 700.0, 1000.0, 3000.0, 12000.0, 19000.0 })
    {
        INFO ("tone " << hz);
        r.feed ({ { hz, 0.5 } });
        for (float dy : { -60.0f, 0.0f, 60.0f })
        {
            v.hoverExit();
            v.hoverAt (r.at (hz, dy));
            r.nowMs += 1000.0;
            v.updatePeakHover();
            if (v.isPeakCalloutVisible())
            {
                ++shownCount;
                CHECK_FALSE (v.isPeakCalloutSuppressed());
                CHECK_FALSE (v.getPeakCalloutBounds().isEmpty());
                checkClear();
            }
            else
            {
                CHECK (v.getPeakCalloutBounds().isEmpty());
                CHECK (v.getPeakCalloutHz() == 0.0);
            }
        }
    }
    INFO ("call-outs shown: " << shownCount);
    REQUIRE (shownCount > 0);
    CHECK (v.getNumChildComponents() == 0);
}

TEST_CASE ("Spectrum hover: a plot too small for any placement suppresses the call-out", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.feed ({ { 1000.0, 0.5 } });
    v.hoverAt (r.at (1000.0));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());

    v.setSize (300, 44);                       // a 20 px plot: no room for text and leader
    INFO ("plot " << v.plotBounds().toString());
    v.hoverAt (r.at (1000.0));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    CHECK (v.isPeakCalloutSuppressed());      // dwell complete, but nothing fits: not drawn
    CHECK_FALSE (v.isPeakCalloutVisible());
    CHECK (v.getPeakCalloutBounds().isEmpty());
    CHECK (v.getNumChildComponents() == 0);
}

// Regression for the removed collision-allowing fallback: a handle sits level with the peak on each
// side, so all four base placements (leader scale 1, the only ones the old code tried) collide with
// a handle. The old code then took the first in-plot one anyway; now a clear placement is found
// further out or the call-out is suppressed.
TEST_CASE ("Spectrum hover: handles beside the peak force the old fallback; no overlap now", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    constexpr double tone = 1000.0;
    r.feed ({ { tone, 0.5 } });

    // Where the diamond lands with no bands: the up-right placement puts it at the lower-left
    // corner of the call-out bounds; the bounds' width gives the text width.
    v.hoverAt (r.at (tone));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    const auto free = v.getPeakCalloutBounds();
    const juce::Point<float> diamond { free.getX() + 4.5f, free.getBottom() - 4.5f };
    const float textW = free.getWidth() - 18.5f;
    v.hoverExit();

    // Two narrow bands centred a quarter octave either side, Makeup raised until each dot is level
    // with the diamond.
    auto& slots = r.proc.getBandSlots();
    slots.createBand();
    slots.createBand();
    const auto setPlain = [&] (int slot, const char* suffix, float value)
    {
        auto* prm = r.proc.getState().getParameter (schema::bandParamId (slot, suffix));
        REQUIRE (prm != nullptr);
        prm->setValueNotifyingHost (prm->convertTo0to1 (value));
    };
    const double centres[2] { tone * std::pow (2.0, 0.25), tone * std::pow (2.0, -0.25) };
    for (int slot = 1; slot <= 2; ++slot)
    {
        const double c = centres[slot - 1];
        // Edges first in an order the slot accepts (low below high at every step).
        setPlain (slot, schema::band::fHi, (float) (c * std::pow (2.0, 0.08)));
        setPlain (slot, schema::band::fLo, (float) (c * std::pow (2.0, -0.08)));
        setPlain (slot, schema::band::fHi, (float) (c * std::pow (2.0, 0.08)));
    }
    for (int slot = 1; slot <= 2; ++slot)
    {
        bool level = false;
        for (float makeup = 0.0f; makeup <= 24.0f && ! level; makeup += 0.25f)
        {
            setPlain (slot, schema::band::makeup, makeup);
            r.editor->refreshFromProcessor();
            level = std::abs (v.dotPosition (slot).y - diamond.y) <= 3.0f;
        }
        INFO ("slot " << slot << " dot " << v.dotPosition (slot).toString() << " diamond " << diamond.toString());
        REQUIRE (level);
    }

    // Precondition: every placement the old code tried is out of the plot or collides.
    const auto plot = v.plotBounds();
    const auto hitsHandle = [&] (juce::Rectangle<float> all)
    {
        for (int slot = 1; slot <= 2; ++slot)
            if (all.expanded (3.0f).intersects (juce::Rectangle<float> (20.0f, 20.0f).withCentre (v.dotPosition (slot)))
                || all.expanded (3.0f).intersects (juce::Rectangle<float> (20.0f, 18.0f).withCentre (v.arrowPosition (slot))))
                return true;
        return false;
    };
    for (float sx : { 1.0f, -1.0f })
        for (float sy : { -1.0f, 1.0f })
        {
            const juce::Point<float> end { diamond.x + sx * 11.0f, diamond.y + sy * 13.0f };
            const float cy = end.y + sy * 2.0f;
            const auto text = sx > 0.0f ? juce::Rectangle<float> (end.x + 3.0f, cy - 8.5f, textW, 17.0f)
                                        : juce::Rectangle<float> (end.x - 3.0f - textW, cy - 8.5f, textW, 17.0f);
            const auto all = text.getUnion (juce::Rectangle<float> (9.0f, 9.0f).withCentre (diamond));
            INFO ("base placement " << sx << "," << sy << " " << all.toString());
            CHECK ((! plot.contains (all) || hitsHandle (all)));
        }

    // Each editor refresh without audio feeds silence: the same tone again, then the pointer on
    // the peak (not on a handle).
    r.feed ({ { tone, 0.5 } });
    v.hoverAt (r.at (tone));
    r.nowMs += 1000.0;
    v.updatePeakHover();
    CHECK ((v.isPeakCalloutVisible() || v.isPeakCalloutSuppressed()));   // the dwell completed
    if (v.isPeakCalloutVisible())
    {
        const auto b = v.getPeakCalloutBounds();
        INFO ("call-out " << b.toString());
        CHECK (plot.contains (b));
        CHECK_FALSE (hitsHandle (b));
    }
    else
    {
        CHECK (v.getPeakCalloutBounds().isEmpty());
    }
    CHECK (v.getNumChildComponents() == 0);
}

// While a band is pointed at, its read-out is drawn along the top of the plot. The peak call-out
// must keep clear of that read-out or be suppressed. Production path: a real mouseMove onto the
// band's body (which sets the hover hit and shows the read-out) and the injected dwell clock.
TEST_CASE ("Spectrum hover: the call-out avoids a visible band read-out", "[ui][spectrum][hover]")
{
    HoverRig r;
    auto& v = r.view();
    r.proc.getBandSlots().createBand();
    const auto setPlain = [&] (const char* suffix, float value)
    {
        auto* prm = r.proc.getState().getParameter (schema::bandParamId (1, suffix));
        REQUIRE (prm != nullptr);
        prm->setValueNotifyingHost (prm->convertTo0to1 (value));
    };
    setPlain (schema::band::fHi, 9000.0f);
    setPlain (schema::band::fLo, 1500.0f);
    setPlain (schema::band::fHi, 9000.0f);
    r.editor->refreshFromProcessor();

    // A full-scale tone puts the peak at the very top of the plot, right under where the read-out goes.
    constexpr double tone = 3000.0;
    r.feed ({ { tone, 1.0 } });
    const auto p = r.at (tone, v.plotBounds().getHeight() * 0.1f);
    REQUIRE (v.hitTestAt (p).slot == 1);
    REQUIRE (v.hitTestAt (p).part == ui::SpectrumView::Part::Body);   // the body, not a handle

    // Without a read-out (hoverAt alone does not set the hover hit), the call-out takes its
    // preferred placement...
    v.hoverAt (p);
    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE (v.isPeakCalloutVisible());
    REQUIRE (v.getBandReadoutBounds().isEmpty());
    const auto unobstructed = v.getPeakCalloutBounds();
    v.hoverExit();

    // ...then the real pointer path: moving onto the band shows its read-out.
    v.mouseMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                   &v, &v, juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), 0, false));
    const auto readout = v.getBandReadoutBounds();
    INFO ("read-out " << readout.toString() << ", unobstructed call-out " << unobstructed.toString());
    REQUIRE_FALSE (readout.isEmpty());
    // The scenario is meaningful: the placement used without the read-out would cover it.
    REQUIRE (unobstructed.intersects (readout));

    r.nowMs += 1000.0;
    v.updatePeakHover();
    REQUIRE ((v.isPeakCalloutVisible() || v.isPeakCalloutSuppressed()));   // the dwell completed
    if (v.isPeakCalloutVisible())
    {
        const auto b = v.getPeakCalloutBounds();
        INFO ("call-out " << b.toString());
        CHECK_FALSE (b.intersects (readout));
        CHECK (v.plotBounds().contains (b));
    }
    else
    {
        CHECK (v.getPeakCalloutBounds().isEmpty());
    }
    CHECK (v.getNumChildComponents() == 0);
}

// The display trace (the path paint() and the peak finder use) is a weighted power average of the
// analyzer bins. Where every bin holds the same level it must read exactly that level, at every
// column: through the low-frequency region where the window is held at its +-1.5-bin minimum, across
// the boundary where the proportional window takes over, and up to 20 kHz. A unit impulse at the
// window's centre gives a perfectly flat magnitude spectrum, through the real analyzer.
TEST_CASE ("Spectrum display trace: constant bin levels read constant, through the minimum-window boundary", "[ui][spectrum]")
{
    HoverRig r;
    auto& v = r.view();
    auto& a = v.outputAnalyzerForTesting();

    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        INFO ("fs " << fs);
        a.setSampleRate (fs);
        a.reset();
        std::vector<float> block ((size_t) 1 << analysis::SpectrumAnalyzer::order, 0.0f);
        block[block.size() / 2] = 1.0f;
        a.push (block.data(), (int) block.size());
        a.compute (1000.0f);

        // The input really is constant per bin (otherwise the test would prove nothing).
        const float level = a.binLevelDb (1);
        REQUIRE (level > analysis::SpectrumAnalyzer::floorDb + 20.0f);
        for (int b = 1; b < a.numBins(); ++b)
            REQUIRE (std::abs (a.binLevelDb (b) - level) < 1.0e-3f);

        std::vector<float> trace;
        v.fillDisplayTraceForTesting (trace);
        const auto plot = v.plotBounds();
        REQUIRE (trace.size() == (size_t) std::floor (plot.getWidth() / ui::SpectrumView::traceStepPixels) + 1);

        // The minimum window (+-1.5 bins) holds below this frequency; the proportional one (+-11.5 %) above.
        const double binHz = a.binFrequency (1);
        const double boundaryHz = 1.5 * binHz / 0.1155;
        int below = 0, above = 0;
        for (size_t i = 0; i < trace.size(); ++i)
        {
            const double f = v.frequencyForX (plot.getX() + (float) i * ui::SpectrumView::traceStepPixels);
            INFO ("column " << i << " at " << f << " Hz (boundary " << boundaryHz << " Hz)");
            CHECK (std::abs (trace[i] - level) < 0.01f);
            (f < boundaryHz ? below : above)++;
        }
        // Both regimes were exercised, including the columns next to the boundary.
        CHECK (below >= 10);
        CHECK (above >= 10);
    }
}
