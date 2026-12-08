#pragma once

#include <array>
#include <memory>

#include "BandColumn.h"
#include "BandInspector.h"
#include "ConsoleMeters.h"
#include "Controls.h"
#include "DynamicsView.h"
#include "PluginProcessor.h"
#include "MeterRail.h"
#include "RoutingView.h"
#include "SpectrumView.h"

namespace tl::ui
{
/** The plugin editor, laid out as the approved Multiband faceplate.
      Header:  Tone Legion lockup and MULTIBAND, presets (name centred between its arrows), Save,
               A/B, Low Latency, scale, bypass (undo / redo: Ctrl/Cmd+Z and Ctrl/Cmd+Shift+Z; add a
               band: an empty place or a drag across the spectrum)
      Body:    left, the display panel with its Spectrum / Dynamics / Sidechain tabs and status
               line (takes any extra height), the row of eight compact band cards (used slots
               ordered by frequency, then empty places) and the inspector of the selected band with
               its gain-reduction meter; right, the master strip (meters and loudness, input / mix /
               output, overlap and automatic gain, colour, output clipper with its clip meter).
    Runs entirely on the message thread; it only reads lock-free values the audio thread
    publishes (used mask, parameter atomics, GR meter, level, loudness and clip meters). */
class PluginEditor final : public juce::AudioProcessorEditor,
                           private juce::Timer
{
public:
    explicit PluginEditor (PluginProcessor&);
    ~PluginEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    // ---- Window scale ------------------------------------------------------------------------
    /** The scales the editor offers, in percent. */
    static constexpr std::array<int, 6> uiScaleSteps { 75, 90, 100, 110, 125, 150 };
    /** Message thread: draws the same layout at `percent` (one of uiScaleSteps; anything else is
        100). The window size follows, so the layout itself does not change. Saved with the
        project, not with presets. */
    void setUiScalePercent (int percent);
    int getUiScalePercent() const noexcept { return uiScalePercent; }
    float getUiScale() const noexcept { return (float) uiScalePercent / 100.0f; }
    /** Holds every control, laid out at 100 % and drawn with the scale as its transform. */
    juce::Component& getContent() noexcept { return content; }
    /** A size at 100 %, as a window size at `percent`. */
    static int scaled (int size100, int percent) noexcept { return (int) (((juce::int64) size100 * percent + 50) / 100); }

    /** Synchronises everything with the processor: visible strips and their order, selection,
        meters. Called by the 30 Hz timer and after user actions;
        public so tests can drive it without a running message loop. */
    void refreshFromProcessor();

    /** 0 = no band selected. Selecting an unused slot selects nothing. */
    void selectSlot (int slot);
    int getSelectedSlot() const noexcept { return selectedSlot; }

    /** Slots of the visible strips, left to right. */
    std::vector<int> getColumnOrder() const;

    BandColumn& getColumn (int slot) { return *columns[(size_t) juce::jlimit (1, schema::kActiveSlots, slot) - 1]; }
    /** The empty places after the used strips (index 0 is the leftmost). */
    EmptyStrip& getEmptyStrip (int index) { return *placeholders[(size_t) juce::jlimit (0, schema::kActiveSlots - 1, index)]; }
    BandInspector& getInspector() noexcept { return inspector; }
    SpectrumView& getSpectrum() noexcept { return spectrum; }
    DynamicsView& getDynamics() noexcept { return dynamics; }
    /** The Sidechain view: what each band's detector listens to (main input or the external
        sidechain, frequency range, channels). */
    RoutingView& getRouting() noexcept { return routing; }

    /** The display: the spectrum with the bands, the selected band's dynamics, or the detector
        routing. Not saved; an editor opens on the spectrum. */
    enum class View { Spectrum, Dynamics, Sidechain };
    void setView (View);
    View getView() const noexcept { return view; }
    Segment& getViewTabs() noexcept { return viewTabs; }
    MeterRail& getMeterRail() noexcept { return meterRail; }
    NeedleMeter& getNeedle() noexcept { return needle; }
    ClipView& getClipView() noexcept { return clipView; }

    /** Read-out next to the Auto Gain button: the correction currently applied, empty when off. */
    juce::String getAutoGainText() const { return autoGainText; }
    // ---- Presets and A/B (the buttons call these; public for tests) ----------------------------
    /** Saves the current state as a user preset; a failure is shown in the status line. */
    void savePresetAs (const juce::String& name);
    /** Preset menu. Ids: 1..N = entry N of PresetManager::list(), then the ids below. */
    juce::PopupMenu buildPresetMenu() const;
    void handlePresetMenu (int id);
    enum PresetMenuIds { menuNewEmpty = 1000, menuSaveAs, menuDeleteCurrent, menuOpenFolder };
    juce::String getPresetText() const { return presetName.getButtonText(); }
    juce::String getStatusText() const { return statusLabel.getText(); }
    bool isNamingPreset() const { return presetNameEditor.isVisible(); }

    /** The latency the plugin reports to the host ("LAT 1.1 ms"), shown in the Low Latency
        button's tooltip. */
    juce::String getLatencyText() const { return latencyText; }

    /** Header Low Latency switch (`lowLatency`): no lookahead, oversampling or fixed latency
        while on. */
    juce::Button& getLowLatencyButton() { return lowLatency; }

    // ---- Sizes at 100 % ----------------------------------------------------------------------
    static constexpr int stripRowHeight = theme::columnStripHeight;
    static constexpr int bottomRowHeight = theme::inspectorHeight;
    // Master strip sections below the meters (each with 10 px padding top and bottom).
    static constexpr int masterPad = 10, masterRow = 28, masterGap = 8;
    static constexpr int masterTrioHeight = 2 * masterPad + ParamKnob::heightFor (50);
    static constexpr int masterOverlapHeight = 2 * masterPad + 2 * masterRow + masterGap;
    static constexpr int masterColourHeight = 2 * masterPad + masterRow + masterGap + ParamKnob::heightFor (40);
    static constexpr int masterClipHeight = 2 * masterPad + masterRow + masterGap + ClipView::preferredHeight + masterGap + ParamKnob::heightFor (40);
    static constexpr int masterSectionsHeight = masterTrioHeight + masterOverlapHeight + masterColourHeight + masterClipHeight;
    static constexpr int masterMinHeight = MeterRail::minHeight + masterSectionsHeight + 2;
    static constexpr int leftMinHeight = theme::displayTabHeight + theme::displayMinHeight + 4 + theme::rowGap * 2 + stripRowHeight + bottomRowHeight;
    static constexpr int chromeHeight = theme::headerHeight + theme::bodyPadTop + theme::bodyPadBottom;
    static constexpr int defaultWidth = 1360,
                         defaultHeight = chromeHeight + theme::displayHeight + theme::rowGap * 2 + stripRowHeight + bottomRowHeight;
    // Eight cards of the minimum width and the master strip must always fit.
    static constexpr int minWidth = 2 * theme::earWidth + 2 * theme::bodyPadSide + schema::kActiveSlots * theme::columnMinWidth
                                    + (schema::kActiveSlots - 1) * theme::stripGap + theme::bodyGap + theme::masterWidth,
                         minHeight = chromeHeight + (masterMinHeight > leftMinHeight ? masterMinHeight : leftMinHeight);
    static constexpr int maxWidth = 1920, maxHeight = 1200;      // at 100 %; every limit scales with the window
    static constexpr int timerHz = 30;
    static constexpr int idleTicksBeforeMetersClear = 8;   // about 270 ms without a processed block

    /** True while the periodic refresh is running (it is from construction to destruction). */
    bool isRefreshing() const noexcept { return isTimerRunning(); }
    /** False once the host has stopped calling the processor for a moment. */
    bool isAudioRunning() const noexcept { return idleTicks < idleTicksBeforeMetersClear; }

private:
    void timerCallback() override { refreshFromProcessor(); }
    void paintContent (juce::Graphics&);
    void layoutContent();
    void applyResizeLimits();
    static int validScalePercent (int) noexcept;
    void undoLast();
    void redoLast();

    /** The component that carries the scale transform (JUCE keeps the editor's own transform for
        the host's display scaling). */
    struct Content final : public juce::Component
    {
        std::function<void (juce::Graphics&)> painter;
        std::function<void()> onResized;
        void paint (juce::Graphics& g) override { if (painter) painter (g); }
        void resized() override                 { if (onResized) onResized(); }
    };

    /** The static faceplate behind every control (backdrop, brand, preset capsule, master
        module), cached as an image: the spectrum and the meters are not opaque, so each of their
        30 Hz repaints also paints what lies behind them, and that is a blit, not the gradients. */
    struct Faceplate final : public juce::Component
    {
        std::function<void (juce::Graphics&)> painter;
        void paint (juce::Graphics& g) override { if (painter) painter (g); }
    };

public:
    /** The preset field: the preset's name alone, centred in the field (between the arrows,
        which sit symmetrically either side of it), shortened with an ellipsis when too long;
        opens the preset menu. */
    struct PresetBox final : public juce::TextButton
    {
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
        /** What paint draws in a field `width` wide: the name without the starter prefix,
            shortened with "..." to fit. */
        static juce::String displayedText (const juce::String& name, float width);
        static juce::Rectangle<float> textArea (juce::Rectangle<float> field) { return field.reduced (16.0f, 0.0f); }
    };
    PresetBox& getPresetBox() noexcept { return presetName; }
    juce::Button& getPresetPrevious() noexcept { return presetPrevious; }
    juce::Button& getPresetNext() noexcept { return presetNext; }
    juce::Button& getPresetSave() noexcept { return presetSave; }

private:

    /** A small arrow button (previous / next preset). */
    struct ArrowButton final : public juce::Button
    {
        explicit ArrowButton (bool pointsLeft) : juce::Button ({}), left (pointsLeft) {}
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
        const bool left;
    };

    void addBand();
    void removeBand (int slot);
    void layoutColumns();
    void afterStateChange();
    void showStatus (const juce::String& text);
    void beginNamingPreset();
    CaptionLabel& makeLegend (const juce::String& text);

    PluginProcessor& processor;
    TlLookAndFeel lookAndFeel;
    juce::TooltipWindow tooltips { this, 600 };
    Content content;
    Faceplate faceplate;
    juce::ComboBox scaleSelect;
    int uiScalePercent = 100;

    // Header
    juce::Rectangle<int> brandBounds, presetGroupBounds, displayBounds;
    ArrowButton presetPrevious { true }, presetNext { false };
    PresetBox presetName;
    juce::TextButton presetSave, abA, abB;
    juce::TextEditor presetNameEditor;
    ParamToggle bypass;

    // Status line and latency
    juce::Label statusLabel;
    ParamToggle lowLatency;
    juce::String latencyText;
    double statusUntilMs = 0.0;

    // Left column
    SpectrumView spectrum;
    DynamicsView dynamics;
    RoutingView routing;
    Segment viewTabs;
    View view = View::Spectrum;
    std::array<std::unique_ptr<BandColumn>, schema::kActiveSlots> columns;
    std::array<std::unique_ptr<EmptyStrip>, schema::kActiveSlots> placeholders;
    NeedleMeter needle;
    BandInspector inspector;

    // Master strip
    juce::Rectangle<int> masterBounds;
    std::vector<int> masterRules;                 // y of the lines between its sections
    MeterRail meterRail;
    ParamKnob inputGain, globalMix, outputGain;
    juce::OwnedArray<CaptionLabel> legends;
    CaptionLabel* overlapLegend = nullptr;
    CaptionLabel* autoGainLegend = nullptr;
    CaptionLabel* colourLegend = nullptr;
    CaptionLabel* colourOsLegend = nullptr;
    CaptionLabel* clipLegend = nullptr;
    CaptionLabel* clipOsLegend = nullptr;
    ParamSegment overlapMode, characterModel, oversampling { true }, clipMode, clipOversampling { true };
    ParamToggle autoGain;
    juce::Label autoGainValue;
    juce::String autoGainText;
    ParamKnob characterDrive, clipCeiling;
    ClipView clipView;
    std::atomic<float>* characterModelValue = nullptr;
    std::atomic<float>* clipModeValue = nullptr;
    std::atomic<float>* autoGainOn = nullptr;
    std::atomic<float>* lowLatencyOn = nullptr;

    std::uint32_t shownMask = 0xffffffffu;   // forces the first refresh
    std::array<int, schema::kActiveSlots> shownOrder {};
    int shownCount = 0;
    int selectedSlot = 0;
    bool constructed = false;            // window size changes are only remembered after construction
    std::uint32_t lastBlockCount = 0;
    int idleTicks = idleTicksBeforeMetersClear;   // "not running" until a block has been seen
    juce::Rectangle<int> stripBounds;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginEditor)
};
} // namespace tl::ui
