#include "BandInspector.h"

#include "BandColumn.h"
#include "ValueFormat.h"

namespace tl::ui
{
namespace
{
constexpr int kKnobDiameter = 40;
constexpr int kComboHeight = 44;     // legend, gap and the drop-down
constexpr int kModelRowHeight = 30;
}

BandInspector::BandInspector (PluginProcessor& p) : processor (p)
{
    lowLatencyOn = processor.getState().getRawParameterValue (schema::global::lowLatency);

    hint.setFont (theme::label (13.0f));
    hint.setColour (juce::Label::textColourId, theme::textLow);
    hint.setJustificationType (juce::Justification::centred);
    hint.setText ("Select a band to edit its frequency range, gain, stereo mode, detector and timing.",
                  juce::dontSendNotification);
    hint.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (hint);

    // Amber is reserved for warnings: an external source with nothing connected does nothing.
    warning.setFont (theme::label (11.0f));
    warning.setColour (juce::Label::textColourId, theme::warning);
    warning.setJustificationType (juce::Justification::centredRight);
    warning.setText ("Sidechain input not connected: this band is not compressing", juce::dontSendNotification);
    warning.setInterceptsMouseClicks (false, false);
    addChildComponent (warning);

    timingNote.setFont (theme::label (10.0f));
    timingNote.setColour (juce::Label::textColourId, theme::textLow);
    timingNote.setJustificationType (juce::Justification::centredLeft);
    timingNote.setText ("Attack and release are on the Band tab.", juce::dontSendNotification);
    timingNote.setInterceptsMouseClicks (false, false);
    addChildComponent (timingNote);

    // Under FET Classic / Opto Leveler: one line saying what the model renames and what it keeps.
    modelNote.setFont (theme::label (10.5f));
    modelNote.setColour (juce::Label::textColourId, theme::textLow);
    modelNote.setJustificationType (juce::Justification::centredLeft);
    modelNote.setMinimumHorizontalScale (0.8f);
    modelNote.setInterceptsMouseClicks (false, false);
    addChildComponent (modelNote);

    // Fixed Latency is global (one setting for the whole plugin), so it stays bound whatever band is shown.
    fixedLatency.setParameter (processor.getState(), schema::global::constantLatency, "Fixed Latency", "Fixed Latency");
    fixedLatency.setTooltip ("Fixed Latency (all bands): the plugin always delays by the full 10 ms lookahead, so its "
                             "latency never changes when lookahead or bands change. Use it on hosts that glitch when "
                             "latency changes. Greyed while Low Latency is on.");
    addChildComponent (fixedLatency);

    tabs.setItems ({ "Band", "Detector", "Timing" });
    tabs.setTitle ("Inspector tab");
    const char* tabIds[] { "action_inspectorTab_band", "action_inspectorTab_detector", "action_inspectorTab_timing" };
    for (int i = 0; i < 3; ++i)
    {
        tabs.getCell (i)->setComponentID (tabIds[i]);
        tabs.getCell (i)->setTitle (tabs.getItemText (i) + " tab");
    }
    tabs.setSelectedItemIndex (0, juce::dontSendNotification);
    tabs.onChange = [this] (int index) { setTab ((Tab) index); };
    addChildComponent (tabs);

    // The compressor model: bound to the selected band's bN_model in setSlot (the card's selector
    // binds the same parameter). A click re-lays the Band tab at once; automation, preset recall
    // and the card reach it through refresh().
    modelSwitch.setItems ({ "Precision", "FET Classic", "Opto Leveler" });
    modelSwitch.onUserChange = [this] (int) { refresh(); };
    addChildComponent (modelSwitch);

    // Audition of the selected band: never saved, one at a time (see dsp::AuditionMode).
    const auto setupAudition = [this] (juce::TextButton& b, const char* text, const char* componentId, const char* tip, dsp::AuditionMode mode)
    {
        b.setButtonText (text);
        b.setComponentID (componentId);
        b.setTooltip (tip);
        b.setClickingTogglesState (false);
        b.onClick = [this, mode]
        {
            if (slot == 0) return;
            const bool active = processor.getAuditionMode() == mode && processor.getAuditionSlot() == slot;
            processor.setAudition (active ? dsp::AuditionMode::None : mode, slot);
            refresh();
        };
        addChildComponent (b);
    };
    setupAudition (soloButton, "Solo", "action_soloBand", "Hear only what this band lets through", dsp::AuditionMode::Solo);
    setupAudition (listenButton, "Listen", "action_listenBand", "Hear what this band's detector hears", dsp::AuditionMode::Listen);
    listenButton.setColour (juce::TextButton::buttonOnColourId, theme::warning);   // amber: listen states and warnings

    for (auto* c : std::initializer_list<juce::Component*> { &threshold, &ratio, &attack, &release,
                                                              &lowFreq, &highFreq, &width, &knee, &range, &makeup, &mix, &character, &stereo, &direction, &link,
                                                              &detector, &detBlend, &rmsTime, &source, &rangeMode, &followBand,
                                                              &scLow, &scHigh, &channels,
                                                              &lookahead, &adaptiveRelease, &freqRelease, &transient,
                                                              &fetRatio, &optoMode, &fetAttack, &fetRelease, &modelColour })
        addChildComponent (*c);

    setTitle ("Band inspector");
    setSlot (0);
}

void BandInspector::setMeterComponent (juce::Component* c)
{
    if (meter != nullptr && meter != c) removeChildComponent (meter);
    meter = c;
    if (meter != nullptr)
    {
        addAndMakeVisible (meter);
        meter->setBounds (meterBounds);
    }
}

juce::String BandInspector::getTitleText() const
{
    if (slot == 0 || fLo == nullptr || fHi == nullptr) return "NO BAND";
    const double lo = fLo->load (std::memory_order_relaxed), hi = fHi->load (std::memory_order_relaxed);
    return "BAND " + juce::String (slot) + juce::String::fromUTF8 (" \xc2\xb7 ") + BandColumn::nameFor (lo, hi);
}

void BandInspector::setTab (Tab t)
{
    tab = t;
    tabs.setSelectedItemIndex ((int) t, juce::dontSendNotification);
    updateVisibility();
    refresh();
}

void BandInspector::updateVisibility()
{
    const bool bound = slot > 0;
    const bool onBand = bound && tab == Tab::Band;
    const bool onDetector = bound && tab == Tab::Detector;
    const bool onTiming = bound && tab == Tab::Timing;
    const auto m = getShownModel();
    const bool precision = m == Model::Precision, fet = m == Model::FetClassic, opto = m == Model::OptoLeveler;

    // Shared on every model: Threshold (Peak Reduction), Makeup (Output / Gain) and the secondary row.
    for (auto* c : std::initializer_list<juce::Component*> { &threshold, &makeup, &modelSwitch,
                                                              &lowFreq, &highFreq, &width, &range, &mix, &character, &stereo, &direction, &link })
        c->setVisible (onBand);
    for (int i = 0; i < modelSwitch.getNumItems(); ++i)
        modelSwitch.getCell (i)->setVisible (onBand);
    // The model's own controls replace Precision's Ratio / Knee / Attack / Release.
    for (auto* c : std::initializer_list<juce::Component*> { &ratio, &attack, &release, &knee })
        c->setVisible (onBand && precision);
    fetRatio.setVisible (onBand && fet);
    fetAttack.setVisible (onBand && fet);
    fetRelease.setVisible (onBand && fet);
    optoMode.setVisible (onBand && opto);
    modelColour.setVisible (onBand && ! precision);
    modelNote.setVisible (bound && ! precision);

    for (auto* c : std::initializer_list<juce::Component*> { &detector, &detBlend, &rmsTime, &source, &rangeMode, &followBand,
                                                              &scLow, &scHigh, &channels })
        c->setVisible (onDetector);
    for (auto* c : std::initializer_list<juce::Component*> { &lookahead, &adaptiveRelease, &freqRelease, &transient, &timingNote, &fixedLatency })
        c->setVisible (onTiming);

    hint.setVisible (! bound);
    tabs.setVisible (bound);
    for (int i = 0; i < tabs.getNumItems(); ++i)
        tabs.getCell (i)->setVisible (bound);
    soloButton.setVisible (bound);
    listenButton.setVisible (bound);
    if (! bound) warning.setVisible (false);
    repaint();
}

void BandInspector::setSlot (int newSlot)
{
    slot = juce::jlimit (0, schema::kActiveSlots, newSlot);
    const bool bound = slot > 0;

    for (auto* k : { &threshold, &ratio, &attack, &release, &lowFreq, &highFreq, &width, &knee, &range, &makeup, &mix, &character, &link, &detBlend, &rmsTime, &scLow, &scHigh,
                      &lookahead, &adaptiveRelease, &freqRelease, &transient, &fetAttack, &fetRelease, &modelColour })
        k->clearParameter();
    for (auto* c : { &stereo, &direction, &detector, &source, &rangeMode, &channels })
        c->clearParameter();
    fetRatio.clearParameter();
    optoMode.clearParameter();
    modelSwitch.clearParameter();
    followBand.clearParameter();
    precisionTips.clear();
    for (auto* c : greyable()) setTooltipOf (*c, {});   // setSlot sets the Precision ones again
    detMode = scSource = scMode = stereoMode = scChan = fLo = fHi = bandModel = nullptr;
    shownTitle.clear();

    if (bound)
    {
        auto& apvts = processor.getState();
        const auto id = [this] (const char* suffix) { return juce::String (schema::bandParamId (slot, suffix)); };
        const auto name = "Band " + juce::String (slot);
        const auto colour = theme::slotColour (slot);

        detMode = apvts.getRawParameterValue (id (schema::band::detMode));
        scSource = apvts.getRawParameterValue (id (schema::band::scSource));
        scMode = apvts.getRawParameterValue (id (schema::band::scMode));
        stereoMode = apvts.getRawParameterValue (id (schema::band::stereoMode));
        scChan = apvts.getRawParameterValue (id (schema::band::scChan));
        bandModel = apvts.getRawParameterValue (id (schema::band::model));
        shownModel = -1;   // captions and layout follow in refresh()
        fLo = apvts.getRawParameterValue (id (schema::band::fLo));
        fHi = apvts.getRawParameterValue (id (schema::band::fHi));

        threshold.setParameter (apvts, id (schema::band::thresh),  "Threshold",  name + " Threshold",      colour);
        threshold.getSlider().getProperties().set (TlLookAndFeel::fillFromStartProperty, true);   // ring fills from its start, like Ratio
        ratio.setParameter    (apvts, id (schema::band::ratio),      "Ratio",      name + " Ratio",          colour);
        attack.setParameter   (apvts, id (schema::band::attack),     "Attack",     name + " Attack",         colour);
        release.setParameter  (apvts, id (schema::band::release),    "Release",    name + " Release",        colour);

        lowFreq.setParameter  (apvts, id (schema::band::fLo),        "Low Freq",   name + " Low Frequency",  colour);
        highFreq.setParameter (apvts, id (schema::band::fHi),        "High Freq",  name + " High Frequency", colour);
        width.setParameter    (apvts, id (schema::band::width),      "Width",      name + " Width",          colour);
        width.getSlider().setTooltip ("How far the band reaches either side of its centre. 100 % follows the Low and "
                                      "High Freq edges; higher widens the shoulders, lower narrows them. The detector "
                                      "still listens to the edges as set");
        knee.setParameter     (apvts, id (schema::band::knee),       "Knee",       name + " Knee",           colour);
        range.setParameter    (apvts, id (schema::band::range),      "Range",      name + " Range",          colour);
        makeup.setParameter   (apvts, id (schema::band::makeup),     "Makeup",     name + " Makeup",         colour);
        mix.setParameter      (apvts, id (schema::band::mix),        "Mix",        name + " Mix",            colour);
        character.setParameter (apvts, id (schema::band::character), "Character",  name + " Character",      colour);
        lowFreq.setFallbackCaption ("Lo Freq");
        highFreq.setFallbackCaption ("Hi Freq");
        character.setFallbackCaption ("Char");
        character.getSlider().setTooltip ("Warm saturation of this band alone, after its compression: adds harmonics of "
                                          "what is in the band. 0 % is off");
        stereo.setParameter   (apvts, id (schema::band::stereoMode), "Stereo Mode", name + " Stereo Mode");
        direction.setParameter (apvts, id (schema::band::dynDir),    "Direction",  name + " Dynamics Direction");
        direction.getCombo().setTooltip ("Down: compress above the threshold, by up to Range. Up: expand upward above the "
                                         "threshold, by up to Range. Dragging the band up or down on the spectrum sets both");
        link.setParameter     (apvts, id (schema::band::link),       "Link",       name + " Stereo Link",    colour);

        detector.setParameter   (apvts, id (schema::band::detMode),  "Detector",   name + " Detector");
        detBlend.setParameter   (apvts, id (schema::band::detBlend), "RMS Blend",  name + " Detector RMS Blend", colour);
        rmsTime.setParameter    (apvts, id (schema::band::rmsTime),  "RMS Time",   name + " RMS Time",       colour);
        source.setParameter     (apvts, id (schema::band::scSource), "Source",     name + " Detector Source");
        source.getCombo().setTooltip ("Main: the band's own input. External: the sidechain input the host connects to the plugin");
        rangeMode.setParameter  (apvts, id (schema::band::scMode),   "Listens To", name + " Detector Range");
        followBand.setParameter (apvts, id (schema::band::scRef),    "Follow",     name + " Detector Follows Band");
        scLow.setParameter      (apvts, id (schema::band::scLo),     "Det Low",    name + " Detector Low Frequency", colour);
        scHigh.setParameter     (apvts, id (schema::band::scHi),     "Det High",   name + " Detector High Frequency", colour);
        channels.setParameter   (apvts, id (schema::band::scChan),   "Channels",   name + " Detector Channels");
        lookahead.setParameter       (apvts, id (schema::band::lookahead), "Lookahead",    name + " Lookahead", colour);
        adaptiveRelease.setParameter (apvts, id (schema::band::adaptRel),  "Adaptive Rel", name + " Adaptive Release", colour);
        freqRelease.setParameter     (apvts, id (schema::band::freqRel),   "Freq Release", name + " Frequency-Dependent Release", colour);
        transient.setParameter       (apvts, id (schema::band::transient), "Transient",    name + " Transient Preservation", colour);
        adaptiveRelease.setFallbackCaption ("Adapt Rel");
        freqRelease.setFallbackCaption ("Freq Rel");

        modelSwitch.setParameter (apvts, id (schema::band::model), name + " Compressor Model",
                                  { "Precision", "FET Classic", "Opto Leveler" });
        modelSwitch.setItemTooltip ((int) Model::Precision, "Precision: the clean, fully adjustable feed-forward compressor");
        modelSwitch.setItemTooltip ((int) Model::FetClassic, "FET Classic: a fast feedback compressor with stepped ratios and "
                                                            "colour that grows with reduction");
        modelSwitch.setItemTooltip ((int) Model::OptoLeveler, "Opto Leveler: a smooth optical-style leveller whose release "
                                                             "slows after long or repeated reduction");
        fetRatio.setParameter    (apvts, id (schema::band::fetRatio),   "Ratio",   name + " FET Ratio");
        fetRatio.setTooltip ("FET Classic ratio. Higher ratios also raise the threshold slightly and sharpen the knee");
        optoMode.setParameter    (apvts, id (schema::band::optoMode),   "Mode",    name + " Opto Mode");
        optoMode.setTooltip ("Compress: gentle ratio, wide knee. Limit: high ratio, narrower knee");
        fetAttack.setParameter   (apvts, id (schema::band::fetAttack),  "Attack",  name + " FET Attack", colour);
        fetAttack.getSlider().setTooltip (juce::String::fromUTF8 ("FET Classic attack: the open-loop time constant, 20 \xc2\xb5s to 800 \xc2\xb5s"));
        fetRelease.setParameter  (apvts, id (schema::band::fetRelease), "Release", name + " FET Release", colour);
        fetRelease.getSlider().setTooltip ("FET Classic release: the time 10 dB of reduction takes to recover to 3.7 dB; "
                                           "slower after sustained reduction");
        modelColour.setParameter (apvts, id (schema::band::modelColour), "Model Colour", name + " Model Colour", colour);
        modelColour.setFallbackCaption ("Colour");
        modelColour.getSlider().setTooltip ("The model's own harmonic colour, before Character. 0 % is clean");

        // The tooltips the greyed controls show under Precision (put back when Precision returns).
        for (auto* c : greyable())
            precisionTips.emplace_back (c, tooltipOf (*c));

        soloButton.setTitle ("Solo " + name);
        listenButton.setTitle ("Listen to the detector of " + name);
    }

    updateVisibility();
    refresh();
    repaint();
}

void BandInspector::refresh()
{
    if (slot == 0 || detMode == nullptr) return;

    // The title names the band by its frequency, which a drag on the spectrum can change.
    if (const auto title = getTitleText(); title != shownTitle)
    {
        shownTitle = title;
        repaint (0, 0, getWidth(), headHeight);
    }

    const bool auditioned = processor.getAuditionSlot() == slot;
    soloButton.setToggleState (auditioned && processor.getAuditionMode() == dsp::AuditionMode::Solo, juce::dontSendNotification);
    listenButton.setToggleState (auditioned && processor.getAuditionMode() == dsp::AuditionMode::Listen, juce::dontSendNotification);

    // The blend amount only acts in Blend mode; the RMS window only in RMS and Blend modes
    // (both greyed under a model, below).
    const int mode = choice (detMode);

    // Detector range: the band to follow or the custom edges, depending on the mode.
    const int rangeChoice = choice (scMode);
    followBand.setEnabled (rangeChoice == schema::scModeBand);
    scLow.setEnabled (rangeChoice == schema::scModeCustom);
    scHigh.setEnabled (rangeChoice == schema::scModeCustom);

    std::vector<int> others;
    for (int s : processor.getBandSlots().usedSlots())
        if (s != slot) others.push_back (s);
    followBand.setSlots (others, slot);

    // Stereo controls need a stereo signal. The link amount only acts in Stereo mode with
    // per-channel (L/R) detection: the other detector channel choices already give both lanes
    // the same signal (Mid, Side, Sum) or the deeper reduction (Max).
    const bool stereoSignal = processor.getMainBusNumInputChannels() > 1;
    stereo.setEnabled (stereoSignal);
    link.setEnabled (stereoSignal && choice (stereoMode) == (int) dsp::StereoMode::Stereo
                     && choice (scChan) == (int) dsp::DetectorChannels::PerChannel);

    // Low Latency overrides the lookahead and Fixed Latency (the stored values come back when it is off).
    const bool lowLatency = lowLatencyOn != nullptr && lowLatencyOn->load (std::memory_order_relaxed) >= 0.5f;
    fixedLatency.setEnabled (! lowLatency);

    // Band models (SPEC section 6): what the model ignores or forces is greyed, value kept.
    const int m = juce::jlimit (0, 2, choice (bandModel));
    const bool precision = m == (int) Model::Precision;
    if (m != shownModel) applyModel (m);
    for (auto* c : std::initializer_list<juce::Component*> { &ratio, &attack, &release, &knee, &direction, &detector, &source,
                                                              &adaptiveRelease, &freqRelease, &transient })
        c->setEnabled (precision);
    detBlend.setEnabled (precision && mode == (int) dsp::DetectorMode::Blend);
    rmsTime.setEnabled (precision && mode != (int) dsp::DetectorMode::Peak);
    lookahead.setEnabled (precision && ! lowLatency);

    const bool external = choice (scSource) == (int) dsp::DetectorSource::External;
    warning.setVisible (precision && external && processor.getSidechainChannelCount() == 0);
    modelNote.setVisible (! precision);
}

std::vector<juce::Component*> BandInspector::greyable()
{
    return { &ratio, &attack, &release, &knee, &direction, &detector, &detBlend, &rmsTime, &source,
             &lookahead, &adaptiveRelease, &freqRelease, &transient };
}

juce::String BandInspector::tooltipOf (juce::Component& c)
{
    if (auto* k = dynamic_cast<ParamKnob*> (&c)) return k->getSlider().getTooltip();
    if (auto* b = dynamic_cast<ParamCombo*> (&c)) return b->getCombo().getTooltip();
    return {};
}

void BandInspector::setTooltipOf (juce::Component& c, const juce::String& tip)
{
    if (auto* k = dynamic_cast<ParamKnob*> (&c)) k->getSlider().setTooltip (tip);
    else if (auto* b = dynamic_cast<ParamCombo*> (&c)) b->getCombo().setTooltip (tip);
}

juce::String BandInspector::greyedReason (Model m, const juce::Component& c) const
{
    const juce::String model = m == Model::FetClassic ? "FET Classic" : "Opto Leveler";
    const juce::String kept = " The value is kept for Precision.";
    if (&c == &ratio)     return model + (m == Model::FetClassic ? " uses its stepped ratios." : " sets its ratio with Compress / Limit.") + kept;
    if (&c == &knee)      return model + " has its own knee." + kept;
    if (&c == &attack || &c == &release)
        return model + (m == Model::FetClassic ? " uses its own Attack and Release." : " sets its own timing.") + kept;
    if (&c == &direction) return model + " only compresses (Down); Up is not used." + kept;
    if (&c == &detector || &c == &detBlend || &c == &rmsTime) return model + " has its own detector." + kept;
    if (&c == &source)    return model + " detects the band's own input (feedback): External is not used." + kept;
    if (&c == &lookahead) return model + " gets no lookahead lead (the setting still counts toward the plugin's latency)." + kept;
    if (&c == &adaptiveRelease || &c == &freqRelease) return model + " has its own release behaviour." + kept;
    if (&c == &transient) return "Transient preservation is not used by " + model + "." + kept;
    return model + " does not use this." + kept;
}

void BandInspector::applyModel (int newModel)
{
    shownModel = newModel;
    const auto m = getShownModel();
    const auto name = "Band " + juce::String (slot);

    switch (m)
    {
        case Model::Precision:
            threshold.setCaption ("Threshold", name + " Threshold");
            threshold.setFallbackCaption ({});
            threshold.getSlider().setTooltip ({});
            makeup.setCaption ("Makeup", name + " Makeup");
            makeup.setFallbackCaption ({});
            makeup.getSlider().setTooltip ({});
            modelNote.setText ({}, juce::dontSendNotification);
            break;
        case Model::FetClassic:
            // The engine has no separate Input control: the band Threshold is the FET threshold.
            threshold.setCaption ("Threshold", name + " Threshold");
            threshold.setFallbackCaption ({});
            threshold.getSlider().setTooltip ("FET Classic threshold: the band's Threshold (there is no separate Input control)");
            makeup.setCaption ("Output (Makeup)", name + " Output (Makeup)");
            makeup.setFallbackCaption ("Output");
            makeup.getSlider().setTooltip ("Output is the band's Makeup, applied after the compressor (outside its loop)");
            modelNote.setText ("FET Classic: Output is the band Makeup, after the compressor. Greyed controls are not used; "
                               "their values are kept.", juce::dontSendNotification);
            break;
        case Model::OptoLeveler:
            threshold.setCaption ("Peak Reduction (Threshold)", name + " Peak Reduction (Threshold)");
            threshold.setFallbackCaption ("Peak Reduction");
            threshold.getSlider().setTooltip ("Peak Reduction is the band's Threshold: lower means more reduction");
            makeup.setCaption ("Gain (Makeup)", name + " Gain (Makeup)");
            makeup.setFallbackCaption ("Gain");
            makeup.getSlider().setTooltip ("Gain is the band's Makeup, applied after the compressor (outside its loop)");
            modelNote.setText ("Opto Leveler: Peak Reduction is the band Threshold, Gain its Makeup. Greyed controls are "
                               "not used; their values are kept.", juce::dontSendNotification);
            break;
    }

    for (auto& [c, tip] : precisionTips)
        setTooltipOf (*c, m == Model::Precision ? tip : greyedReason (m, *c));

    updateVisibility();
    resized();
}

void BandInspector::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    theme::drawModule (g, r);

    // Title: the slot chip and "BAND 2 · LOW".
    auto title = juce::Rectangle<float> (16.0f, 0.0f, 250.0f, (float) headHeight);
    if (slot > 0)
    {
        theme::drawSlotChip (g, title.removeFromLeft (20.0f).withSizeKeepingCentre (20.0f, 20.0f), slot, 11.0f);
        title.removeFromLeft (10.0f);
    }
    g.setColour (theme::textHi);
    theme::drawTracked (g, getTitleText(), title, juce::Justification::centredLeft, theme::display (14.0f, 0.26f));

    if (slot == 0 || tab != Tab::Band) return;

    // Construction lines of the Band tab: under the large controls, and before Knee / Makeup.
    g.setColour (theme::lattice.withAlpha (0.9f));
    if (primaryRuleY >= 0)
        g.fillRect ((float) meterBounds.getRight() + 24.0f, (float) primaryRuleY, r.getWidth() - (float) meterBounds.getRight() - 48.0f, 1.0f);
    if (sideRuleX >= 0)
        g.fillRect ((float) sideRuleX, (float) sideCaptionBounds.getY(), 1.0f, (float) (primaryRuleY - sideCaptionBounds.getY() - 12));
}

void BandInspector::layoutRow (juce::Rectangle<int> area, const std::vector<Cell>& cells, int knobDiameter)
{
    if (cells.empty()) return;

    // Preferred widths; squeezed (down to a floor) when the row is narrow, gaps between 4 and 18.
    const auto preferred = [knobDiameter] (const Cell& c) { return c.width > 0 ? c.width : (c.knob ? juce::jmax (60, knobDiameter + 20) : 100); };
    const auto floorWidth = [knobDiameter] (const Cell& c)
    {
        const int base = c.knob ? juce::jmax (46, knobDiameter + 6) : 80;
        return c.width > 0 ? juce::jmin (c.width, juce::jmax (base, c.width * 3 / 4)) : base;
    };
    int want = 0, minimum = 0;
    for (auto& c : cells) { want += preferred (c); minimum += floorWidth (c); }
    const int n = (int) cells.size();
    const int gapsAtPreferred = (area.getWidth() - want) / juce::jmax (1, n - 1);

    // Two drop-downs side by side need a clear break between their left-aligned captions
    // ("STEREO MODE" / "DIRECTION" read as one phrase at the 4 px minimum gap).
    constexpr int comboPairGap = 16;
    const int gap = juce::jlimit (4, 18, gapsAtPreferred);
    const auto gapAfter = [&] (size_t i) { return ! cells[i].knob && ! cells[i + 1].knob ? juce::jmax (gap, comboPairGap) : gap; };
    int gaps = 0;
    for (size_t i = 0; i + 1 < cells.size(); ++i) gaps += gapAfter (i);

    float squeeze = 1.0f;
    if (want + gaps > area.getWidth())
        squeeze = juce::jlimit (0.0f, 1.0f, (float) (area.getWidth() - gaps - minimum) / (float) juce::jmax (1, want - minimum));

    // Centred in the area when the row is narrower than it.
    int total = gaps;
    for (auto& c : cells) total += floorWidth (c) + juce::roundToInt (squeeze * (float) (preferred (c) - floorWidth (c)));
    int x = area.getX() + juce::jmax (0, (area.getWidth() - total) / 2);

    for (size_t i = 0; i < cells.size(); ++i)
    {
        const auto& c = cells[i];
        const int w = floorWidth (c) + juce::roundToInt (squeeze * (float) (preferred (c) - floorWidth (c)));
        if (c.knob)
        {
            const int h = ParamKnob::heightFor (knobDiameter);
            c.parts[0]->setBounds (juce::Rectangle<int> (x, area.getY(), w, area.getHeight()).withSizeKeepingCentre (w, h));
        }
        else
        {
            const int stack = (int) c.parts.size();
            const int h = stack * kComboHeight + (stack - 1) * 8;
            auto column = juce::Rectangle<int> (x, area.getY(), w, area.getHeight()).withSizeKeepingCentre (w, h);
            for (auto* part : c.parts)
            {
                part->setBounds (column.removeFromTop (kComboHeight));
                column.removeFromTop (8);
            }
        }
        x += w + (i + 1 < cells.size() ? gapAfter (i) : 0);
    }
}

void BandInspector::resized()
{
    auto r = getLocalBounds();
    auto head = r.removeFromTop (headHeight).reduced (14, 8);

    head.removeFromLeft (250);                                     // the painted title
    listenButton.setBounds (head.removeFromRight (80));
    head.removeFromRight (8);
    soloButton.setBounds (head.removeFromRight (70));
    const int tabsW = tabs.getPreferredWidth() + 24;
    tabs.setBounds (head.withSizeKeepingCentre (juce::jmin (tabsW, head.getWidth()), 30).withX (head.getX()));

    // The meter well on the left, the controls of the tab on the right.
    auto body = r.reduced (16, 0).withTrimmedBottom (14).withTrimmedTop (4);
    const int meterW = juce::jlimit (theme::needleMinWidth, theme::needleWidth, body.getWidth() * 3 / 10);
    const int meterH = juce::jmin (body.getHeight(), juce::roundToInt ((float) meterW * 0.72f));
    meterBounds = body.removeFromLeft (meterW).withSizeKeepingCentre (meterW, meterH);
    if (meter != nullptr) meter->setBounds (meterBounds);
    body.removeFromLeft (20);

    hint.setBounds (body);
    const auto noteStrip = body.removeFromBottom (14);
    warning.setBounds (noteStrip);
    modelNote.setBounds (noteStrip);

    // ---- Band tab: model switch, the large controls with their side block, the secondary row ----
    {
        auto area = body;
        auto secondary = area.removeFromBottom (ParamKnob::heightFor (secondaryDiameter));
        area.removeFromBottom (10);
        primaryRuleY = area.getBottom();
        area.removeFromBottom (10);

        auto modelRow = area.removeFromTop (kModelRowHeight);
        const int modelW = juce::jmin (modelRow.getWidth(), modelSwitch.getPreferredWidth() + 60);
        modelSwitch.setBounds (modelRow.withSizeKeepingCentre (modelW, kModelRowHeight));
        area.removeFromTop (6);

        const int sideW = juce::jmin (area.getWidth() / 4, 2 * (sideDiameter + 22) + 8);
        auto side = area.removeFromRight (sideW);
        sideRuleX = side.getX() - 1;
        sideCaptionBounds = side;
        side.removeFromLeft (8);
        const int primaryD = juce::jlimit (44, primaryDiameter + 10, juce::jmin (area.getHeight() - theme::knobCaptionGap - theme::knobValueHeight,
                                                                               area.getWidth() / 4 - 22));
        const int sideD = juce::jmin (sideDiameter, (side.getWidth() - 12) / 2 - 6);
        const int switchW = juce::jmin (area.getWidth() / 3, 170);
        // Every model's controls get their places (the hidden ones too, so that a switch shows
        // them laid out at once); the model shown is laid out last, as Threshold and Makeup are shared.
        const auto layoutModel = [&] (Model m)
        {
            switch (m)
            {
                case Model::Precision:
                    layoutRow (area, { { { &threshold }, true }, { { &ratio }, true }, { { &attack }, true }, { { &release }, true } }, primaryD);
                    layoutRow (side, { { { &knee }, true }, { { &makeup }, true } }, sideD);
                    break;
                case Model::FetClassic:
                    layoutRow (area, { { { &threshold }, true }, { { &fetRatio }, false, switchW }, { { &fetAttack }, true }, { { &fetRelease }, true } }, primaryD);
                    layoutRow (side, { { { &modelColour }, true }, { { &makeup }, true } }, sideD);
                    break;
                case Model::OptoLeveler:
                    // The legend "Peak Reduction" needs a wider cell than a knob.
                    layoutRow (area, { { { &threshold }, true, juce::jmin (area.getWidth() / 3, 150) },
                                       { { &optoMode }, false, juce::jmin (area.getWidth() / 3, 160) } }, primaryD);
                    layoutRow (side, { { { &modelColour }, true }, { { &makeup }, true } }, sideD);
                    break;
            }
        };
        for (auto m : { Model::Precision, Model::FetClassic, Model::OptoLeveler })
            if (m != getShownModel()) layoutModel (m);
        layoutModel (getShownModel());

        layoutRow (secondary, { { { &lowFreq }, true }, { { &highFreq }, true }, { { &width }, true }, { { &range }, true },
                                { { &mix }, true }, { { &character }, true }, { { &link }, true },
                                { { &stereo }, false }, { { &direction }, false } }, secondaryDiameter);
    }

    layoutRow (body, { { { &detector }, false }, { { &detBlend }, true }, { { &rmsTime }, true },
                       { { &source, &channels }, false }, { { &rangeMode, &followBand }, false },
                       { { &scLow }, true }, { { &scHigh }, true } }, kKnobDiameter);

    auto timingRow = body;
    auto sideNote = timingRow.removeFromRight (juce::jmin (210, timingRow.getWidth() / 3)).withSizeKeepingCentre (
        juce::jmin (210, timingRow.getWidth() / 3), 28 + 8 + 16);
    fixedLatency.setBounds (sideNote.removeFromTop (28).withWidth (juce::jmin (sideNote.getWidth(), 140)));
    sideNote.removeFromTop (8);
    timingNote.setBounds (sideNote);
    layoutRow (timingRow, { { { &lookahead }, true }, { { &adaptiveRelease }, true }, { { &freqRelease }, true }, { { &transient }, true } }, kKnobDiameter + 4);

}
} // namespace tl::ui
