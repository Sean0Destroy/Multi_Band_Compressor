#include "ConsoleMeters.h"

namespace tl::ui
{
namespace
{
const juce::String minusSign = juce::String::fromUTF8 ("\xe2\x88\x92");

juce::String withMinus (const juce::String& s) { return s.replace ("-", minusSign); }

// The meter face, in the 240 x 170 units of the design: the pivot sits low in the face, under its
// bottom edge's lip, and the scale arc spans +/-50 degrees around it.
constexpr float kFaceW = 240.0f, kFaceH = 170.0f;
constexpr float kCx = 120.0f, kCy = 176.0f, kRadius = 118.0f;
}

// =============================================================================================
NeedleMeter::NeedleMeter()
{
    setInterceptsMouseClicks (false, false);
    setTitle ("Gain reduction needle");
}

float NeedleMeter::angleFor (float reductionDb) noexcept
{
    return -50.0f + 100.0f * std::sqrt (juce::jlimit (0.0f, 20.0f, reductionDb) / 20.0f);
}

juce::String NeedleMeter::getTitleText() const
{
    const juce::String what = upward ? "UPWARD GAIN" : "GAIN REDUCTION";
    return slot > 0 ? what + juce::String::fromUTF8 (" \xc2\xb7 BAND ") + juce::String (slot) : what;
}

void NeedleMeter::setUpward (bool shouldBeUpward)
{
    if (shouldBeUpward != upward)
    {
        upward = shouldBeUpward;
        repaint();
    }
}

void NeedleMeter::setSlot (int newSlot)
{
    if (newSlot != slot)
    {
        slot = newSlot;
        repaint();
    }
}

void NeedleMeter::update (float grDb, double nowMs)
{
    const float target = angleFor (slot > 0 ? -juce::jmin (0.0f, grDb) : 0.0f);
    const double dt = lastMs < 0.0 ? 1.0 : juce::jlimit (0.0, 0.2, (nowMs - lastMs) / 1000.0);
    lastMs = nowMs;
    angle += (target - angle) * (1.0f - std::exp (-(float) dt / timeConstantSeconds));

    if (std::abs (angle - paintedAngle) > 0.05f)
        repaint();
}

void NeedleMeter::paint (juce::Graphics& g)
{
    paintedAngle = angle;
    const auto bounds = getLocalBounds().toFloat();

    // A dark bezel well, then the ivory face fitted inside it at the design's aspect.
    theme::drawWell (g, bounds);
    const auto inner = bounds.reduced (8.0f);
    const float s = juce::jmin (inner.getWidth() / kFaceW, inner.getHeight() / kFaceH);
    const auto face = juce::Rectangle<float> (kFaceW * s, kFaceH * s).withCentre (inner.getCentre());
    const float ox = face.getX(), oy = face.getY();
    const auto at = [&] (float degrees, float radius)
    {
        const float a = juce::degreesToRadians (degrees);
        return juce::Point<float> (ox + (kCx + radius * std::sin (a)) * s, oy + (kCy - radius * std::cos (a)) * s);
    };

    juce::Path facePath;
    facePath.addRoundedRectangle (face, 6.0f * s);
    g.setGradientFill (juce::ColourGradient (theme::ivory, face.getX(), face.getY(),
                                             theme::ivoryShade, face.getX(), face.getBottom(), false));
    g.fillPath (facePath);
    {
        // A soft vignette and the lit top edge of the glass.
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (facePath);
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.0f), face.getCentreX(), face.getCentreY(),
                                                 juce::Colours::black.withAlpha (0.18f), face.getX(), face.getY(), true));
        g.fillRect (face);
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.fillRect (face.getX(), face.getY(), face.getWidth(), 1.0f);
    }
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.drawRoundedRectangle (face.reduced (0.5f), 6.0f * s, 1.0f);

    const auto ink = theme::ivoryInk;
    g.setColour (ink);
    theme::drawTracked (g, upward ? "UPWARD GAIN" : "GAIN REDUCTION",
                        juce::Rectangle<float> (ox, oy + 12.0f * s, kFaceW * s, 16.0f * s), juce::Justification::centred,
                        theme::label (12.0f * s, 0.16f));

    // Scale: the arc, ticks every step and figures at 0, 3, 6, 10 and 20 dB (square-root spacing).
    juce::Path arc;
    arc.addCentredArc (ox + kCx * s, oy + kCy * s, kRadius * s, kRadius * s, 0.0f,
                       juce::degreesToRadians (-50.0f), juce::degreesToRadians (50.0f), true);
    g.strokePath (arc, juce::PathStrokeType (1.3f * s, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setFont (theme::label (12.0f * s));
    for (int db : { 0, 1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 20 })
    {
        const float a = angleFor ((float) db);
        const bool major = db == 0 || db == 3 || db == 6 || db == 10 || db == 20;
        g.drawLine ({ at (a, kRadius), at (a, kRadius + (major ? 9.0f : 5.0f)) }, (major ? 1.5f : 1.0f) * s);
        if (major)
        {
            const auto p = at (a, kRadius + 19.0f);
            const auto text = db == 0 ? juce::String ("0") : (upward ? juce::String ("+") : juce::String()) + juce::String (db);
            g.drawText (text, juce::Rectangle<float> (30.0f * s, 14.0f * s).withCentre (p), juce::Justification::centred, false);
        }
    }
    theme::drawTracked (g, "dB", juce::Rectangle<float> (40.0f * s, 14.0f * s).withCentre ({ ox + kCx * s, oy + (kCy - kRadius + 42.0f) * s }),
                        juce::Justification::centred, theme::label (12.0f * s, 0.1f));

    // Screws in the lower corners.
    for (float sx : { 14.0f, kFaceW - 14.0f })
    {
        const auto screw = juce::Rectangle<float> (9.0f * s, 9.0f * s).withCentre ({ ox + sx * s, oy + (kFaceH - 14.0f) * s });
        g.setColour (ink.withAlpha (0.35f));
        g.fillEllipse (screw);
        g.setColour (ink.withAlpha (0.6f));
        g.drawEllipse (screw, 0.8f);
    }

    // Needle (clipped to the face) and the dark hub at the bottom edge.
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (facePath);
        g.setColour (juce::Colours::black.withAlpha (0.12f));
        g.drawLine ({ at (angle, 0.0f).translated (2.0f * s, 1.0f * s), at (angle, kRadius + 4.0f).translated (2.0f * s, 1.0f * s) }, 2.0f * s);
        g.setColour (ink);
        g.drawLine ({ at (angle, 0.0f), at (angle, kRadius + 4.0f) }, 1.8f * s);
        const auto hub = juce::Rectangle<float> (34.0f * s, 34.0f * s).withCentre ({ ox + kCx * s, oy + kCy * s });
        g.setGradientFill (juce::ColourGradient (theme::elevated, hub.getX(), hub.getY(), theme::room, hub.getX(), hub.getBottom(), false));
        g.fillEllipse (hub);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawEllipse (hub, 1.0f);
    }
}

// =============================================================================================
ClipView::ClipView (PluginProcessor& p) : processor (p)
{
    setInterceptsMouseClicks (false, false);
    setTitle ("Clip meter");
    setDescription ("The signal going into the output clipper, the ceiling and what is cut off, and how far the peaks are shaved.");
    modeValue = processor.getState().getRawParameterValue (schema::global::clipMode);
    ceilingValue = processor.getState().getRawParameterValue (schema::global::clipCeiling);
    jassert (modeValue != nullptr && ceilingValue != nullptr);
}

juce::String ClipView::getShavedText() const
{
    if (juce::roundToInt (modeValue->load (std::memory_order_relaxed)) == 0) return "off";
    return minusSign + juce::String (shavedHeld, 1) + " dB";
}

juce::String ClipView::getTagText() const
{
    if (juce::roundToInt (modeValue->load (std::memory_order_relaxed)) == 0) return "Clipper off";
    return withMinus ("Ceiling " + juce::String (ceilingValue->load (std::memory_order_relaxed), 1));
}

void ClipView::refresh (double nowMs, bool audioRunning)
{
    const auto& meter = processor.getClipMeter();
    if (&meter != source)
    {
        // Another engine (or the first refresh): start from what it writes next.
        source = &meter;
        cursor = meter.getColumnCount();
    }

    float deepest = 0.0f;
    if (audioRunning)
    {
        const int n = meter.readColumns (cursor, scratch.data(), (int) scratch.size());
        for (int i = 0; i < n; ++i)
        {
            const auto& c = scratch[(size_t) i];
            columns[(size_t) head] = c;
            head = (head + 1) % kColumns;
            deepest = juce::jmax (deepest, c.shavedDb());
        }
    }
    else
    {
        cursor = meter.getColumnCount();         // nothing stale when the audio comes back
        columns.fill ({});
    }

    shavedNow = deepest;
    const double dt = lastMs < 0.0 ? 0.0 : juce::jlimit (0.0, 0.2, (nowMs - lastMs) / 1000.0);
    lastMs = nowMs;
    if (shavedNow >= shavedHeld)
    {
        shavedHeld = shavedNow;
        heldAtMs = nowMs;
    }
    else if (nowMs - heldAtMs > holdMs)
    {
        shavedHeld = juce::jmax (shavedNow, shavedHeld - 3.0f * (float) dt);      // falls back at 3 dB/s
    }

    repaint();
}

void ClipView::paint (juce::Graphics& g)
{
    const int mode = juce::roundToInt (modeValue->load (std::memory_order_relaxed));
    const bool on = mode != 0;
    const float ceilingDb = ceilingValue->load (std::memory_order_relaxed);

    auto r = getLocalBounds().toFloat();
    const auto well = r.removeFromTop ((float) scopeHeight);
    theme::drawWell (g, well);

    // Scope: 0 dBFS at 1/1.3 of the half height, so overs up to +2.3 dB stay visible.
    {
        const auto inner = well.reduced (1.0f);
        const float mid = inner.getCentreY();
        const float full = (inner.getHeight() * 0.5f - 4.0f) / 1.3f;
        const juce::Colour gridLine = theme::gridLine;
        g.setColour (gridLine);
        for (float y : { mid, mid - full, mid + full })
            g.fillRect (inner.getX(), std::round (y), inner.getWidth(), 1.0f);
        g.setColour (theme::capEdge);
        g.setFont (theme::mono (8.0f));
        g.drawText ("0", juce::Rectangle<float> (inner.getX() + 3.0f, mid - full - 11.0f, 12.0f, 10.0f), juce::Justification::centredLeft, false);

        const float bw = inner.getWidth() / (float) kColumns;
        const auto cut = mode == 1 ? theme::brass.withAlpha (0.75f) : theme::clip.withAlpha (0.85f);
        for (int i = 0; i < kColumns; ++i)
        {
            const auto& c = getColumn (i);
            const float x = inner.getX() + (float) i * bw, w = juce::jmax (1.0f, bw - 0.6f);
            const float ha = juce::jmin (c.inPeak, 1.3f) * full;
            const float hp = juce::jmin (c.outPeak, 1.3f) * full;
            if (c.clipperOn && ha > hp)
            {
                g.setColour (cut);
                g.fillRect (x, mid - ha, w, ha - hp);
                g.fillRect (x, mid + hp, w, ha - hp);
            }
            g.setColour (c.clipperOn ? theme::spectrum.withAlpha (0.85f) : theme::textMid.withAlpha (0.55f));
            g.fillRect (x, mid - hp, w, 2.0f * hp);
        }

        const float cy = juce::Decibels::decibelsToGain (ceilingDb) * full;
        if (on)
        {
            g.setColour (theme::accent);
            g.fillRect (inner.getX(), mid - cy - 0.6f, inner.getWidth(), 1.2f);
            g.fillRect (inner.getX(), mid + cy - 0.6f, inner.getWidth(), 1.2f);
        }
        else
        {
            g.setColour (theme::graphite);
            for (float x = inner.getX(); x < inner.getRight(); x += 6.0f)
            {
                g.fillRect (x, mid - cy - 0.6f, juce::jmin (3.0f, inner.getRight() - x), 1.2f);
                g.fillRect (x, mid + cy - 0.6f, juce::jmin (3.0f, inner.getRight() - x), 1.2f);
            }
        }

        g.setColour (on ? theme::accent : theme::textLow);
        theme::drawTracked (g, getTagText().toUpperCase(), juce::Rectangle<float> (inner.getX(), inner.getY() + 3.0f, inner.getWidth() - 6.0f, 11.0f),
                            juce::Justification::centredRight, theme::label (8.0f, 0.18f));
    }

    // Shaved: legend, bar (now) with the held value as a marker, read-out.
    r.removeFromTop (8.0f);
    auto row = r.removeFromTop (16.0f);
    g.setColour (theme::textMid);
    theme::drawTracked (g, "SHAVED", row.removeFromLeft (62.0f), juce::Justification::centredLeft, theme::label (10.0f, 0.28f));

    const auto valueArea = row.removeFromRight (60.0f);
    g.setColour (! on ? theme::textLow : (shavedHeld > 0.05f ? theme::clip : theme::textHi));
    g.setFont (theme::mono (12.0f));
    g.drawText (getShavedText(), valueArea, juce::Justification::centredRight, false);

    row.removeFromRight (8.0f);
    const auto bar = row.withSizeKeepingCentre (row.getWidth(), 6.0f);
    g.setColour (theme::meterTrack);
    g.fillRoundedRectangle (bar, bar.getHeight() * 0.5f);
    const auto toX = [] (float db) { return juce::jlimit (0.0f, 1.0f, db / fullScaleShaveDb); };
    if (on && shavedNow > 0.0f)
    {
        g.setGradientFill (juce::ColourGradient (theme::brass, bar.getX(), 0.0f, theme::clip, bar.getRight(), 0.0f, false));
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * toX (shavedNow)), bar.getHeight() * 0.5f);
    }
    if (on)
    {
        g.setColour (theme::textHi);
        g.fillRect (juce::jmax (bar.getX(), bar.getX() + bar.getWidth() * toX (shavedHeld) - 2.0f), bar.getY(), 2.0f, bar.getHeight());
    }
}
} // namespace tl::ui
