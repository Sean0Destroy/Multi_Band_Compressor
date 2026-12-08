#pragma once

#include "Controls.h"
#include "PluginProcessor.h"

namespace tl::ui
{
/** The selected band's panel: title ("BAND 2 · LOW"), Band / Detector / Timing tabs, Solo and
    Listen; on the left the analog gain-reduction meter (the editor's NeedleMeter, placed here),
    on the right the controls of the current tab.
      Band:     the compressor model switch (bound to bN_model, the same parameter as the card's
                model selector), then the model's own large controls and side block, then the
                secondary row (frequency range, width, range, mix, character, link, stereo mode,
                direction):
                  Precision:    Threshold, Ratio, Attack, Release | Knee, Makeup
                  FET Classic:  Threshold, Ratio (4:1 / 8:1 / 12:1 / 20:1), Attack (us), Release
                                | Model Colour, Output (= Makeup, after the compressor)
                  Opto Leveler: Peak Reduction (= Threshold), Compress / Limit
                                | Model Colour, Gain (= Makeup)
      Detector: detector type, RMS blend / time, source (main or the host's sidechain input),
                channels, detector range (own, another band, custom) with its band or edges
      Timing:   lookahead, adaptive release, frequency-dependent release, transient preservation, and
                Fixed Latency (global: it applies to every band, so it reads the same on every band)
    Under FET Classic and Opto Leveler, the controls the model ignores or forces (docs/dsp/m3-analog/
    SPEC.md section 6) are greyed with the reason on their tooltip; their values are never written,
    so Precision gets them back. Only parameters the engine actually implements are shown. */
class BandInspector final : public juce::Component
{
public:
    enum class Tab { Band, Detector, Timing };
    enum class Model { Precision, FetClassic, OptoLeveler };   // the order of the bN_model choices

    explicit BandInspector (PluginProcessor&);

    /** 1..8 binds the controls to that slot; 0 shows the "nothing selected" hint. */
    void setSlot (int slot);
    int getSlot() const noexcept { return slot; }

    void setTab (Tab);
    Tab getTab() const noexcept { return tab; }

    /** The component drawn in the meter well on the left (the editor's needle). Not owned. */
    void setMeterComponent (juce::Component*);
    juce::Rectangle<int> getMeterBounds() const noexcept { return meterBounds; }

    /** Message thread, from the editor's refresh: state-dependent enablement, the list of bands a
        detector can follow, the sidechain warning and the title. */
    void refresh();

    /** True while the selected band listens to an external sidechain that is not connected. */
    bool isSidechainWarningShown() const noexcept { return warning.isVisible(); }

    /** The panel title as drawn: "BAND 2 · LOW" (slot and name by frequency), "NO BAND" when
        nothing is selected. */
    juce::String getTitleText() const;

    /** The compressor model switch, bound to the selected band's model parameter. */
    ParamSegment& getModelSwitch() noexcept { return modelSwitch; }
    /** The model whose controls the Band tab shows (read from the parameter at the last refresh). */
    Model getShownModel() const noexcept { return (Model) juce::jlimit (0, 2, shownModel); }
    /** Tooltip a control of this panel shows now (knob or drop-down), for tests. */
    static juce::String getTooltipOf (juce::Component& c) { return tooltipOf (c); }
    /** The one-line explanation under the controls while a model is not Precision (empty for Precision). */
    juce::String getModelNoteText() const { return modelNote.isVisible() ? modelNote.getText() : juce::String(); }

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int headHeight = 46;
    static constexpr int primaryDiameter = 64, sideDiameter = 44, secondaryDiameter = 38;

private:
    void updateVisibility();
    void applyModel (int model);      // captions, tooltips and layout of the model shown
    std::vector<juce::Component*> greyable();   // controls a model ignores or forces
    juce::String greyedReason (Model, const juce::Component&) const;
    static juce::String tooltipOf (juce::Component&);
    static void setTooltipOf (juce::Component&, const juce::String&);
    int choice (std::atomic<float>* v) const noexcept { return v != nullptr ? juce::roundToInt (v->load (std::memory_order_relaxed)) : 0; }

    /** One place in a row: a knob, or one or two drop-downs stacked. */
    struct Cell
    {
        std::vector<juce::Component*> parts;
        bool knob;
        int width = 0;   // preferred width when not the default (a switch, a long legend)
    };
    void layoutRow (juce::Rectangle<int> area, const std::vector<Cell>&, int knobDiameter);

    PluginProcessor& processor;
    int slot = 0;
    Tab tab = Tab::Band;
    std::atomic<float>* detMode = nullptr;
    std::atomic<float>* scSource = nullptr;
    std::atomic<float>* scMode = nullptr;
    std::atomic<float>* stereoMode = nullptr;
    std::atomic<float>* scChan = nullptr;
    std::atomic<float>* fLo = nullptr;
    std::atomic<float>* fHi = nullptr;
    std::atomic<float>* lowLatencyOn = nullptr;   // global: greys the lookahead and Fixed Latency while on
    std::atomic<float>* bandModel = nullptr;
    int shownModel = 0;
    juce::String shownTitle;
    std::vector<std::pair<juce::Component*, juce::String>> precisionTips;   // tooltips to restore with Precision

    juce::Component* meter = nullptr;
    juce::Rectangle<int> meterBounds;
    int primaryRuleY = -1, sideRuleX = -1;
    juce::Rectangle<int> sideCaptionBounds;

    juce::Label hint, warning, timingNote, modelNote;
    Segment tabs;
    ParamSegment modelSwitch;
    juce::TextButton soloButton, listenButton;

    // Band tab: the large controls, then the secondary row
    ParamKnob threshold { 13.0f, 10.0f, 0.24f }, ratio { 13.0f, 10.0f, 0.24f },
              attack { 13.0f, 10.0f, 0.24f }, release { 13.0f, 10.0f, 0.24f };
    ParamKnob knee, makeup;
    ParamKnob lowFreq, highFreq, width, range, mix, character, link;
    ParamCombo stereo, direction;

    // Detector tab
    ParamCombo detector, source, rangeMode, channels;
    ParamSlotCombo followBand;
    ParamKnob detBlend, rmsTime, scLow, scHigh;

    // Timing tab
    ParamKnob lookahead, adaptiveRelease, freqRelease, transient;
    ParamToggle fixedLatency;   // global constantLatency

    // Model controls on the Band tab (FET Classic, Opto Leveler)
    ParamSwitch fetRatio { true }, optoMode;
    ParamKnob fetAttack { 13.0f, 10.0f, 0.24f }, fetRelease { 13.0f, 10.0f, 0.24f };
    ParamKnob modelColour;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BandInspector)
};
} // namespace tl::ui
