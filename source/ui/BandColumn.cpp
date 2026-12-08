#include "BandColumn.h"

namespace tl::ui
{
juce::String BandColumn::nameFor (double lowHz, double highHz)
{
    const double lo = juce::jlimit (10.0, 30000.0, juce::jmin (lowHz, highHz));
    const double hi = juce::jlimit (10.0, 20000.0, juce::jmax (lowHz, highHz));
    const double centre = std::sqrt (lo * juce::jmax (lo, hi));
    if (centre < 90.0)    return "SUB";
    if (centre < 300.0)   return "LOW";
    if (centre < 1000.0)  return "LOW MID";
    if (centre < 3000.0)  return "MID";
    if (centre < 6000.0)  return "PRESENCE";
    if (centre < 10000.0) return "UPPER";
    return "AIR";
}

juce::String BandColumn::compactHz (double hz)
{
    if (hz >= 10000.0) return juce::String (juce::roundToInt (hz / 1000.0)) + "k";
    if (hz >= 1000.0)  return juce::String (hz / 1000.0, 1) + "k";
    return juce::String (juce::roundToInt (hz));
}

juce::String BandColumn::getRangeText() const
{
    return compactHz (getLowHz()) + juce::String::fromUTF8 (" \xe2\x80\x93 ") + compactHz (getHighHz()) + " Hz";
}

BandColumn::BandColumn (PluginProcessor& p, int slotNumber)
    : processor (p), slot (slotNumber), colour (theme::slotColour (slotNumber)), grBar (colour)
{
    auto& apvts = processor.getState();
    const auto id = [this] (const char* suffix) { return juce::String (schema::bandParamId (slot, suffix)); };
    const auto name = "Band " + juce::String (slot);

    fLo = apvts.getRawParameterValue (id (schema::band::fLo));
    fHi = apvts.getRawParameterValue (id (schema::band::fHi));
    bypassValue = apvts.getRawParameterValue (id (schema::band::bypass));
    jassert (fLo != nullptr && fHi != nullptr && bypassValue != nullptr);

    select.setTitle ("Select " + name);
    select.setTooltip ("Select this band");
    select.setComponentID ("action_selectBand_" + juce::String (slot));
    select.setWantsKeyboardFocus (true);
    select.onClick = [this] { if (onSelect) onSelect (slot); };
    addAndMakeVisible (select);

    bypass.setParameter (apvts, id (schema::band::bypass), "Byp", name + " Bypass");
    bypass.setTooltip ("Bypass this band");
    bypass.getProperties().set (style::small, true);
    bypass.setColour (juce::TextButton::buttonOnColourId, theme::warning);    // amber: bypass and listen states
    addAndMakeVisible (bypass);

    // The compressor model. The items follow the parameter's choice order (Precision, FET Classic,
    // Opto Leveler); the attachment writes the chosen index as one undoable gesture.
    modelBox.addItemList (modelLabels(), 1);
    modelBox.setComponentID (id (schema::band::model));
    modelBox.setTitle (name + " Compressor Model");
    modelBox.setTooltip ("Compressor model of this band: Precision, FET Classic or Opto Leveler");
    modelBox.setColour (juce::ComboBox::backgroundColourId, theme::background.withAlpha (0.7f));
    modelBox.setColour (juce::ComboBox::textColourId, juce::Colours::transparentBlack);   // drawn tracked in paintOverChildren
    modelBox.setWantsKeyboardFocus (true);
    jassert (dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id (schema::band::model))) != nullptr
             && dynamic_cast<juce::AudioParameterChoice*> (apvts.getParameter (id (schema::band::model)))->choices.size() == modelLabels().size());
    modelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (apvts, id (schema::band::model), modelBox);
    addAndMakeVisible (modelBox);

    remove.setButtonText (juce::String::fromUTF8 ("\xc3\x97"));
    remove.setTitle ("Remove " + name);
    remove.setTooltip ("Remove this band");
    remove.setComponentID ("action_removeBand_" + juce::String (slot));
    remove.getProperties().set (style::small, true);
    remove.onClick = [this] { if (onRemove) onRemove (slot); };
    addAndMakeVisible (remove);

    addAndMakeVisible (grBar);
    grBar.setTitle (name + " gain reduction");

    setTitle (name);
    addMouseListener (this, true);   // a click on any child also selects the band
}

const juce::StringArray& BandColumn::modelLabels()
{
    static const juce::StringArray labels { "PRECISION", "FET CLASSIC", "OPTO LEVELER" };
    return labels;
}

void BandColumn::ModelBox::paintOverChildren (juce::Graphics& g)
{
    // As the approved read-only pill: tracked legend text, shortened when the card is narrow.
    auto area = getLocalBounds().toFloat().reduced (8.0f, 0.0f).withTrimmedRight (14.0f);
    auto text = getText();
    juce::Font font = theme::label (9.0f, 0.2f);
    const auto fits = [&] { return theme::textWidth (font, text) <= area.getWidth() - 1.0f; };
    for (auto candidate : { theme::label (9.0f, 0.2f), theme::label (9.0f, 0.06f), theme::label (8.0f, 0.02f) })
    {
        font = candidate;
        if (fits()) break;
    }
    if (! fits()) text = text.upToFirstOccurrenceOf (" ", false, false);   // FET, OPTO
    if (! fits()) text = text.substring (0, 4);                            // PREC
    g.setColour (theme::textMid.withMultipliedAlpha (isEnabled() ? 1.0f : 0.45f));
    theme::drawTracked (g, text, area, juce::Justification::centredLeft, font);
}

void BandColumn::setSelected (bool shouldBeSelected)
{
    if (selected != shouldBeSelected)
    {
        selected = shouldBeSelected;
        repaint();
    }
}

void BandColumn::resetMeter()
{
    const auto& meter = processor.getGainReductionMeter();
    meter.readAndResetHeldGainReductionDb (slot, 0);
    meter.readAndResetHeldGainReductionDb (slot, 1);
    grBar.reset();
}

void BandColumn::refresh (double nowMs, bool audioRunning)
{
    // Always consume the hold (so nothing stale is kept); the deeper of the two channels is shown.
    const auto& meter = processor.getGainReductionMeter();
    const float gr = juce::jmin (meter.readAndResetHeldGainReductionDb (slot, 0),
                                 meter.readAndResetHeldGainReductionDb (slot, 1));
    grBar.update (audioRunning ? gr : 0.0f, nowMs);

    const bool nowBypassed = bypassValue->load (std::memory_order_relaxed) >= 0.5f;
    if (nowBypassed != bypassedLook)
    {
        bypassedLook = nowBypassed;
        grBar.setAlpha (bypassedLook ? 0.4f : 1.0f);
        repaint();
    }

    const auto range = getRangeText();
    const auto name = getNameText();
    if (range != shownRange || name != shownName)
    {
        shownRange = range;
        shownName = name;
        select.repaint();
    }
}

void BandColumn::mouseDown (const juce::MouseEvent& e)
{
    // A click anywhere in the strip selects the band, except on the remove button: removing
    // another band must not move the selection.
    if (e.eventComponent == &remove || remove.isParentOf (e.eventComponent))
        return;

    if (onSelect) onSelect (slot);
}

void BandColumn::Header::paintButton (juce::Graphics& g, bool highlighted, bool)
{
    auto r = getLocalBounds().toFloat().reduced (10.0f, 0.0f);
    r.removeFromTop (9.0f);

    auto top = r.removeFromTop (18.0f);
    theme::drawSlotChip (g, top.removeFromLeft (18.0f), owner.slot, 11.0f);

    top.removeFromLeft (6.0f);
    g.setColour (highlighted ? theme::textHi : theme::textHi.withAlpha (0.92f));
    const auto nameFont = theme::display (11.0f, 0.14f);
    auto name = owner.shownName.isNotEmpty() ? owner.shownName : owner.getNameText();
    if (theme::textWidth (nameFont, name) > top.getWidth()) name = name.substring (0, 3);
    theme::drawTracked (g, name, top, juce::Justification::centredLeft, nameFont);

    r.removeFromTop (4.0f);
    g.setColour (theme::textMid);
    g.setFont (theme::mono (10.0f));
    g.drawFittedText (owner.shownRange.isNotEmpty() ? owner.shownRange : owner.getRangeText(),
                      r.removeFromTop (14.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.85f);

    if (hasKeyboardFocus (false))
    {
        g.setColour (theme::accent);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (2.0f), theme::radiusModule - 2.0f, 1.0f);
    }
}

void BandColumn::paint (juce::Graphics& g)
{
    // A raised card; the chip carries the slot colour, the amber outline marks the selection.
    theme::drawCard (g, getLocalBounds().toFloat(), selected);

    const float dim = bypassedLook ? 0.45f : 1.0f;

    // "GR" before the ladder.
    g.setColour (theme::textMid.withMultipliedAlpha (dim));
    theme::drawTracked (g, "GR", grLegendBounds.toFloat(), juce::Justification::centredLeft, theme::label (9.0f, 0.16f));
}

void BandColumn::resized()
{
    auto r = getLocalBounds();
    select.setBounds (r.removeFromTop (headerHeight));

    auto inner = r.reduced (10, 0);
    inner.removeFromBottom (8);

    // GR ladder under the header.
    auto grRow = inner.removeFromTop (14);
    grLegendBounds = grRow.removeFromLeft (20);
    grRow.removeFromLeft (4);
    grBar.setBounds (grRow.withSizeKeepingCentre (grRow.getWidth(), 6));

    // Model pill on its own row (full width), Byp / x on the last row, right-aligned.
    auto foot = inner.removeFromBottom (24);
    const int removeW = 24, bypassW = 34;
    remove.setBounds (foot.removeFromRight (removeW));
    foot.removeFromRight (3);
    bypass.setBounds (foot.removeFromRight (bypassW));
    inner.removeFromBottom (6);
    auto modelRow = inner.removeFromBottom (22);
    const bool fits = modelRow.getWidth() >= 36 && modelRow.getY() >= grRow.getBottom();
    modelBox.setVisible (fits);
    modelBox.setBounds (fits ? modelRow : juce::Rectangle<int>());
}

// =============================================================================================
EmptyStrip::EmptyStrip()
{
    setInterceptsMouseClicks (false, true);
    add.setButtonText ("+");
    add.setComponentID ("action_addBand");
    add.setTitle ("Add band");
    add.setTooltip ("Add a band (or drag across the spectrum)");
    add.onClick = [this] { if (onAdd) onAdd(); };
    addAndMakeVisible (add);
}

void EmptyStrip::AddButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    // A thin ring with a plus; brighter on hover, ice ring for keyboard focus.
    const auto r = getLocalBounds().toFloat();
    const auto disc = juce::Rectangle<float> (26.0f, 26.0f).withCentre (r.getCentre());
    const auto ink = (highlighted || down ? theme::textHi : theme::textMid).withMultipliedAlpha (isEnabled() ? 1.0f : 0.4f);
    if (highlighted || down)
    {
        g.setColour (theme::highlight.withMultipliedAlpha (down ? 2.0f : 1.4f));
        g.fillEllipse (disc);
    }
    g.setColour (hasKeyboardFocus (false) ? theme::accent : ink.withMultipliedAlpha (0.8f));
    g.drawEllipse (disc.reduced (0.5f), 1.0f);
    g.setColour (ink);
    const auto c = disc.getCentre();
    g.fillRect (juce::Rectangle<float> (10.0f, 1.2f).withCentre (c));
    g.fillRect (juce::Rectangle<float> (1.2f, 10.0f).withCentre (c));
}

void EmptyStrip::paint (juce::Graphics& g)
{
    // An open place, not a card: a faint fill and a dashed edge, so it doesn't compete with bands.
    const auto r = getLocalBounds().toFloat();
    juce::Path shape;
    shape.addRoundedRectangle (r, theme::radiusModule);
    g.setColour (theme::emptyBase.withAlpha (0.3f));
    g.fillPath (shape);

    g.setColour (theme::border.withAlpha (0.7f));
    juce::Path edge;
    edge.addRoundedRectangle (r.reduced (0.5f), theme::radiusModule);
    juce::Path dashed;
    const float dashes[] { 4.0f, 4.0f };
    juce::PathStrokeType (1.0f).createDashedStroke (dashed, edge, dashes, 2);
    g.fillPath (dashed);
}

void EmptyStrip::resized()
{
    add.setBounds (getLocalBounds().withSizeKeepingCentre (juce::jmin (getWidth(), 40), juce::jmin (getHeight(), 40)));
}
} // namespace tl::ui
