#pragma once

#include "Controls.h"
#include "PluginProcessor.h"

namespace tl::ui
{
/** The selected band's panel: title ("BAND 2 · LOW"), Band / Detector / Timing tabs, Solo and
    Listen; on the left the analog gain-reduction meter (the editor's NeedleMeter, placed here),
    on the right the controls of the current tab.
      Band:     the compressor model switch (Precision, FET Classic, Opto Leveler; bound to the
                band's model parameter), then the large controls of that model:
                  Precision     Threshold, Ratio, Attack, Release; Knee and Makeup beside them
                  FET Classic   Threshold, FET Ratio, FET Attack, FET Release; Colour and Makeup
                  Opto Leveler  Threshold, Opto Mode; Colour and Makeup
                then frequency range, width, range, mix, character, link, stereo mode and direction
      Detector: detector type, RMS blend / time, source (main or the host's sidechain input),
                channels, detector range (own, another band, custom) with its band or edges
      Timing:   lookahead, adaptive release, frequency-dependent release, transient preservation, and
                Fixed Latency (global: it applies to every band, so it reads the same on every band)
    Under FET Classic or Opto Leveler the Precision-only controls of the other tabs and rows are
    greyed (values kept; they return with Precision), and Precision's Ratio / Attack / Release /
    Knee are replaced by the model's own controls on the Band tab.
    Only parameters the engine actually implements are shown (no false controls). */
class BandInspector final : public juce::Component
{
public:
    enum class Tab { Band, Detector, Timing };
    enum class Model { Precision, FetClassic, OptoLeveler };   // same order as schema::band::model (dsp::BandModel)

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

    /** The compressor model switch, bound to the selected band's model parameter (one host
        gesture per choice). Unbound while no band is selected. */
    ParamSegment& getModelSwitch() noexcept { return modelSwitch; }
    /** The model the Band tab currently lays out its large controls for. */
    Model getShownModel() const noexcept { return (Model) juce::jlimit (0, 2, laidOutModel); }

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int headHeight = 46;
    static constexpr int primaryDiameter = 64, sideDiameter = 44, secondaryDiameter = 38;

private:
    void updateVisibility();
    int choice (std::atomic<float>* v) const noexcept { return v != nullptr ? juce::roundToInt (v->load (std::memory_order_relaxed)) : 0; }

    /** One place in a row: a knob, or one or two drop-downs stacked. */
    struct Cell
    {
        std::vector<juce::Component*> parts;
        bool knob;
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
    std::atomic<float>* bandModel = nullptr;     // schema v3: the band's compressor model
    juce::String shownTitle;
    int laidOutModel = -1;                       // the model the Band tab's large-control row was laid out for

    juce::Component* meter = nullptr;
    juce::Rectangle<int> meterBounds;
    int primaryRuleY = -1, sideRuleX = -1;
    juce::Rectangle<int> sideCaptionBounds;

    juce::Label hint, warning, timingNote, modelNote;
    Segment tabs;
    ParamSegment modelSwitch;   // the band's model (schema::band::model)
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

    // Band tab, model-specific (schema v3): shown in place of Precision's Ratio / Attack / Release / Knee
    ParamCombo fetRatio, optoMode;
    ParamKnob fetAttack { 13.0f, 10.0f, 0.24f }, fetRelease { 13.0f, 10.0f, 0.24f }, modelColour;

    int currentModel() const noexcept;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BandInspector)
};
} // namespace tl::ui
