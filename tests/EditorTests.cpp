#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <memory>
#include <set>

#include "PluginProcessor.h"
#include "support/OfflineRenderer.h"
#include "ui/PluginEditor.h"

using namespace tl;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace
{
using Slots = std::vector<int>;

/** Mimics a plugin wrapper: the processor is told before its editor is deleted. */
struct EditorCloser
{
    void operator() (juce::AudioProcessorEditor* ed) const
    {
        if (ed == nullptr) return;
        ed->processor.editorBeingDeleted (ed);
        delete ed;
    }
};
using EditorHolder = std::unique_ptr<juce::AudioProcessorEditor, EditorCloser>;

EditorHolder openEditor (PluginProcessor& p) { return EditorHolder (p.createEditorAndMakeActive()); }

struct Rig
{
    PluginProcessor proc;
    EditorHolder holder { openEditor (proc) };
    ui::PluginEditor* editor = dynamic_cast<ui::PluginEditor*> (holder.get());
};

// The broadband/music fixture of the screenshots (documented with them in "Editor screenshots").
struct MusicFixture
{
    juce::Random rng { 1234 };
    double b0 = 0, b1 = 0, b2 = 0, b3 = 0, b4 = 0, b5 = 0, b6 = 0;
    double hatPrev = 0.0;
    std::int64_t n = 0;
    float next()
    {
        constexpr double fs = 48000.0, twoPi = juce::MathConstants<double>::twoPi;
        const double t = (double) n / fs;
        const double white = rng.nextFloat() * 2.0 - 1.0;
        b0 = 0.99886 * b0 + white * 0.0555179; b1 = 0.99332 * b1 + white * 0.0750759;
        b2 = 0.96900 * b2 + white * 0.1538520; b3 = 0.86650 * b3 + white * 0.3104856;
        b4 = 0.55000 * b4 + white * 0.5329522; b5 = -0.7616 * b5 - white * 0.0168980;
        const double pink = (b0 + b1 + b2 + b3 + b4 + b5 + b6 + white * 0.5362) * 0.11;
        b6 = white * 0.115926;
        double v = 0.22 * pink;

        const double beat = std::fmod (t, 0.5);
        const double kickPhase = twoPi * (48.0 * beat + (110.0 - 48.0) * 0.04 * (1.0 - std::exp (-beat / 0.04)));
        v += 0.5 * std::exp (-beat / 0.18) * std::sin (kickPhase);

        const double bassEnv = 0.4 + 0.6 * std::exp (-beat / 0.3);
        for (int h = 1; h <= 24; ++h)
            v += bassEnv * 0.16 / h * std::sin (twoPi * 55.0 * h * t);

        for (double f0 : { 220.0, 277.18, 329.63 })
            for (int h = 1; h <= 6; ++h)
                v += 0.04 / h * std::sin (twoPi * f0 * h * t + h);

        const double hatBeat = std::fmod (t, 0.125);
        const double hn = rng.nextFloat() * 2.0 - 1.0;
        v += 0.12 * std::exp (-hatBeat / 0.025) * (hn - hatPrev) * 0.5;
        hatPrev = hn;
        ++n;
        return (float) v;
    }
};

std::string id (int slot, const char* suffix) { return schema::bandParamId (slot, suffix); }

float plain (PluginProcessor& p, const std::string& paramId)
{
    return p.getState().getRawParameterValue (paramId)->load();
}

void setPlain (PluginProcessor& p, const std::string& paramId, float v)
{
    auto* prm = p.getState().getParameter (paramId);
    REQUIRE (prm != nullptr);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
}

template <typename T>
void collect (juce::Component& root, std::vector<T*>& out)
{
    for (auto* child : root.getChildren())
    {
        if (auto* t = dynamic_cast<T*> (child)) out.push_back (t);
        collect (*child, out);
    }
}

juce::Component* findById (juce::Component& root, const juce::String& componentId)
{
    for (auto* child : root.getChildren())
    {
        if (child->getComponentID() == componentId) return child;
        if (auto* found = findById (*child, componentId)) return found;
    }
    return nullptr;
}

template <typename T>
T& control (juce::Component& root, const std::string& componentId)
{
    auto* c = dynamic_cast<T*> (findById (root, componentId));
    INFO ("control " << componentId);
    REQUIRE (c != nullptr);
    return *c;
}

void click (juce::Component& root, const std::string& componentId)
{
    auto& b = control<juce::Button> (root, componentId);
    REQUIRE (b.isEnabled());
    REQUIRE (b.onClick != nullptr);
    b.onClick();
}

/** Undo and redo through their keyboard shortcuts (the editor has no buttons for them). */
void undoKey (juce::Component& editor) { REQUIRE (editor.keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0))); }
void redoKey (juce::Component& editor)
{
    REQUIRE (editor.keyPressed (juce::KeyPress ('z', juce::ModifierKeys (juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier), 0)));
}

/** Every interactive widget below `root`: componentID of each Slider / Button / ComboBox. */
std::vector<juce::String> interactiveIds (juce::Component& root)
{
    std::vector<juce::Slider*> sliders;     collect (root, sliders);
    std::vector<juce::Button*> buttons;     collect (root, buttons);
    std::vector<juce::ComboBox*> combos;    collect (root, combos);

    std::vector<juce::String> ids;
    for (auto* c : sliders) ids.push_back (c->getComponentID());
    for (auto* c : buttons) ids.push_back (c->getComponentID());
    for (auto* c : combos)  ids.push_back (c->getComponentID());
    return ids;
}

// The band parameters the engine implements today (PluginProcessor::readEngineSettings).
// The compact band card carries only the band's bypass; its dynamics live in the inspector.
const std::vector<const char*> kColumnSuffixes { schema::band::bypass };
const std::vector<const char*> kInspectorSuffixes { schema::band::thresh, schema::band::ratio, schema::band::attack, schema::band::release,
                                                    schema::band::fLo, schema::band::fHi, schema::band::width, schema::band::knee,
                                                    schema::band::range, schema::band::makeup, schema::band::mix,
                                                    schema::band::character,
                                                    schema::band::stereoMode, schema::band::dynDir, schema::band::link,
                                                    schema::band::detMode, schema::band::detBlend, schema::band::rmsTime,
                                                    schema::band::scSource, schema::band::scMode, schema::band::scRef,
                                                    schema::band::scLo, schema::band::scHi, schema::band::scChan,
                                                    schema::band::lookahead, schema::band::adaptRel, schema::band::freqRel, schema::band::transient, schema::band::adaptRel,
                                                    schema::band::freqRel, schema::band::transient,
                                                    schema::band::model, schema::band::fetRatio, schema::band::fetAttack,
                                                    schema::band::fetRelease, schema::band::optoMode, schema::band::modelColour };
const std::vector<const char*> kGlobalIds { schema::global::bypass, schema::global::inGain,
                                            schema::global::mix, schema::global::outGain,
                                            schema::global::autoGain, schema::global::clipMode,
                                            schema::global::clipCeiling, schema::global::lowLatency, schema::global::constantLatency,
                                            schema::global::charModel, schema::global::charDrive,
                                            schema::global::oversampling, schema::global::clipOversampling,
                                            schema::global::overlapMode };
}

TEST_CASE ("Editor: a new instance shows no bands and opening it does not change the state", "[ui][editor]")
{
    PluginProcessor p;
    juce::MemoryBlock before, after;
    p.getStateInformation (before);

    {
        auto holder = openEditor (p);
        auto* ed = dynamic_cast<ui::PluginEditor*> (holder.get());
        REQUIRE (ed != nullptr);
        CHECK (ed->getColumnOrder().empty());
        CHECK (ed->getSelectedSlot() == 0);
        CHECK (ed->getWidth() == ui::PluginEditor::defaultWidth);
        CHECK (ed->getHeight() == ui::PluginEditor::defaultHeight);
        CHECK_FALSE (p.getBandSlots().canUndo());
        CHECK_FALSE (p.getBandSlots().canRedo());

        for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
            CHECK_FALSE (ed->getColumn (slot).isVisible());

        ed->refreshFromProcessor();
        ed->setSize (ui::PluginEditor::defaultWidth, ui::PluginEditor::defaultHeight);   // same size: nothing to remember
    }

    p.getStateInformation (after);
    CHECK (before == after);
}

TEST_CASE ("Editor: the window size the user chose is saved with the state", "[ui][editor][state]")
{
    PluginProcessor p;
    {
        auto holder = openEditor (p);
        holder->setSize (1400, 900);
    }

    {
        auto holder = openEditor (p);                             // reopening in the same session
        CHECK (holder->getWidth() == 1400);
        CHECK (holder->getHeight() == 900);
    }

    juce::MemoryBlock saved;
    p.getStateInformation (saved);
    PluginProcessor reopened;                                     // reopening the project
    reopened.setStateInformation (saved.getData(), (int) saved.getSize());
    {
        auto holder = openEditor (reopened);
        CHECK (holder->getWidth() == 1400);
        CHECK (holder->getHeight() == 900);
    }

    // A stored size outside the limits is brought back inside them.
    reopened.getState().state.getChildWithName ("NonParam").setProperty ("editorWidth", 100, nullptr);
    reopened.getState().state.getChildWithName ("NonParam").setProperty ("editorHeight", 99999, nullptr);
    {
        auto holder = openEditor (reopened);
        CHECK (holder->getWidth() == ui::PluginEditor::minWidth);
        CHECK (holder->getHeight() == ui::PluginEditor::maxHeight);
    }
}

TEST_CASE ("Editor binding audit: every widget is a parameter or a documented action; no false controls", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    for (int i = 0; i < schema::kActiveSlots; ++i) r.proc.getBandSlots().createBand();
    r.editor->refreshFromProcessor();

    std::set<juce::String> documentedActions { "action_addBand",
                                               "action_resetLoudness",
                                               "action_uiScale",
                                               "action_presetPrevious", "action_presetNext", "action_presetMenu",
                                               "action_presetSave", "action_abA", "action_abB",
                                               "action_inspectorTab_band", "action_inspectorTab_detector",
                                               "action_inspectorTab_timing", "action_soloBand", "action_listenBand",
                                               "action_viewSpectrum", "action_viewDynamics", "action_viewSidechain" };
    for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
    {
        documentedActions.insert ("action_removeBand_" + juce::String (slot));
        documentedActions.insert ("action_selectBand_" + juce::String (slot));
    }

    std::set<juce::String> seenActions, seenParams;

    for (int selected = 1; selected <= schema::kActiveSlots; ++selected)
    {
        r.editor->selectSlot (selected);
        REQUIRE (r.editor->getSelectedSlot() == selected);

        for (auto& cid : interactiveIds (*r.editor))
        {
            INFO ("widget id '" << cid << "'");
            REQUIRE (cid.isNotEmpty());   // an unmapped widget fails the audit

            if (cid.startsWith ("action_"))
            {
                CHECK (documentedActions.count (cid) == 1);
                seenActions.insert (cid);
            }
            else
            {
                CHECK (r.proc.getState().getParameter (cid) != nullptr);
                seenParams.insert (cid);
            }
        }
    }

    CHECK (seenActions == documentedActions);

    // Exactly the implemented parameters are exposed: 26 per band plus the implemented globals.
    std::set<juce::String> expected;
    for (auto* g : kGlobalIds) expected.insert (g);
    for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
    {
        for (auto* s : kColumnSuffixes)    expected.insert (id (slot, s));
        for (auto* s : kInspectorSuffixes) expected.insert (id (slot, s));
    }
    CHECK (seenParams == expected);
}

TEST_CASE ("Editor: Low Latency switches the parameter and greys what it overrides", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    const int slot = r.proc.getBandSlots().createBand();
    REQUIRE (slot > 0);
    ed.refreshFromProcessor();
    ed.selectSlot (slot);
    setPlain (r.proc, id (slot, schema::band::lookahead), 5.0f);
    setPlain (r.proc, schema::global::oversampling, 2.0f);
    ed.refreshFromProcessor();
    CHECK (r.proc.getLatencySamples() > 0);

    auto& low = control<juce::Button> (ed, schema::global::lowLatency);
    CHECK (&low == &ed.getLowLatencyButton());
    CHECK (low.getButtonText() == "Low Latency");
    CHECK (low.getTitle() == "Low Latency");
    auto& os = control<ui::Segment> (ed, schema::global::oversampling);
    auto& clipOs = control<ui::Segment> (ed, schema::global::clipOversampling);
    auto& lookahead = control<juce::Slider> (ed, id (slot, schema::band::lookahead));
    auto& fixed = control<juce::Button> (ed, schema::global::constantLatency);
    setPlain (r.proc, schema::global::constantLatency, 1.0f);
    ed.refreshFromProcessor();
    CHECK (os.isEnabled());
    CHECK (clipOs.isEnabled());
    CHECK (lookahead.isEnabled());
    CHECK (fixed.isEnabled());

    low.setToggleState (true, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::lowLatency) == 1.0f);
    ed.refreshFromProcessor();
    CHECK (r.proc.getLatencySamples() == 0);
    CHECK (ed.getLatencyText() == "LAT 0.0 ms");
    CHECK_FALSE (os.isEnabled());
    CHECK_FALSE (clipOs.isEnabled());
    CHECK_FALSE (lookahead.isEnabled());
    CHECK_FALSE (fixed.isEnabled());
    // The overridden settings are kept.
    CHECK (plain (r.proc, schema::global::constantLatency) == 1.0f);
    CHECK (plain (r.proc, id (slot, schema::band::lookahead)) == 5.0f);
    CHECK (plain (r.proc, schema::global::oversampling) == 2.0f);

    low.setToggleState (false, juce::sendNotificationSync);
    ed.refreshFromProcessor();
    CHECK (r.proc.getLatencySamples() > 0);
    CHECK (os.isEnabled());
    CHECK (clipOs.isEnabled());
    CHECK (lookahead.isEnabled());
    CHECK (fixed.isEnabled());
    setPlain (r.proc, schema::global::constantLatency, 0.0f);
    ed.refreshFromProcessor();

    // The parameter drives the switch too (state load, preset).
    setPlain (r.proc, schema::global::lowLatency, 1.0f);
    ed.refreshFromProcessor();
    CHECK (low.getToggleState());
}

TEST_CASE ("Editor controls and parameters stay in sync in both directions", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < schema::kActiveSlots; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();

    for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
    {
        ed.selectSlot (slot);

        for (auto* suffix : { schema::band::thresh, schema::band::ratio, schema::band::attack, schema::band::release,
                              schema::band::fLo, schema::band::fHi, schema::band::width, schema::band::knee, schema::band::range,
                              schema::band::makeup, schema::band::mix, schema::band::scLo, schema::band::scHi,
                              schema::band::lookahead,
                              schema::band::detBlend, schema::band::rmsTime, schema::band::link })
        {
            const auto pid = id (slot, suffix);
            INFO (pid);
            auto& slider = control<juce::Slider> (ed, pid);
            const auto* spec = schema::findSpec (pid);
            REQUIRE (spec != nullptr);
            const auto range = schema::makeRange (*spec);

            // Initial value and range come from the parameter.
            CHECK_THAT (slider.getValue(), WithinRel ((double) plain (r.proc, pid), 1e-6));
            CHECK_THAT (slider.getMinimum(), WithinRel ((double) spec->minValue, 1e-6));
            CHECK_THAT (slider.getMaximum(), WithinRel ((double) spec->maxValue, 1e-6));

            // Parameter -> control (host automation).
            const float a = range.snapToLegalValue (range.convertFrom0to1 (0.3f));
            setPlain (r.proc, pid, a);
            CHECK_THAT (slider.getValue(), WithinRel ((double) a, 1e-5));

            // Control -> parameter (user gesture).
            const float b = range.snapToLegalValue (range.convertFrom0to1 (0.7f));
            slider.setValue ((double) b, juce::sendNotificationSync);
            CHECK_THAT ((double) plain (r.proc, pid), WithinRel ((double) b, 1e-5));

            // Double-click resets to the parameter default (slot defaults for the edges).
            CHECK (slider.isDoubleClickReturnEnabled());
            CHECK_THAT (slider.getDoubleClickReturnValue(), WithinRel ((double) spec->defaultValue, 1e-6));
        }

        {
            const auto pid = id (slot, schema::band::detMode);
            auto& combo = control<juce::ComboBox> (ed, pid);
            CHECK (combo.getNumItems() == 3);
            setPlain (r.proc, pid, 2.0f);
            CHECK (combo.getSelectedItemIndex() == 2);
            combo.setSelectedItemIndex (1, juce::sendNotificationSync);
            CHECK (plain (r.proc, pid) == 1.0f);
        }

        for (auto* suffix : { schema::band::scSource, schema::band::scMode, schema::band::scChan, schema::band::stereoMode })
        {
            const auto pid = id (slot, suffix);
            INFO (pid);
            auto& combo = control<juce::ComboBox> (ed, pid);
            const auto* spec = schema::findSpec (pid);
            REQUIRE (spec != nullptr);
            const int last = (int) spec->choices.size() - 1;
            CHECK (combo.getNumItems() == last + 1);
            CHECK (combo.getItemText (last) == juce::String (spec->choices.back()));
            setPlain (r.proc, pid, (float) last);
            CHECK (combo.getSelectedItemIndex() == last);
            combo.setSelectedItemIndex (0, juce::sendNotificationSync);
            CHECK (plain (r.proc, pid) == 0.0f);
        }

        {
            // The band a detector follows: an integer slot parameter shown as a list of the other bands.
            const auto pid = id (slot, schema::band::scRef);
            auto& combo = control<juce::ComboBox> (ed, pid);
            ed.refreshFromProcessor();
            if (slot == 1) CHECK (combo.getText() == "This band");         // default reference of slot 1 is itself
            const int other = slot == 1 ? 2 : 1;
            setPlain (r.proc, pid, (float) other);
            CHECK (combo.getSelectedId() == other);
            CHECK (combo.getNumItems() == schema::kActiveSlots - 1);       // every used band except itself
            const int another = slot == 8 ? 7 : 8;
            combo.setSelectedId (another, juce::sendNotificationSync);
            CHECK (plain (r.proc, pid) == (float) another);
        }

        {
            const auto pid = id (slot, schema::band::bypass);
            auto& button = control<juce::Button> (ed, pid);
            CHECK_FALSE (button.getToggleState());
            setPlain (r.proc, pid, 1.0f);
            CHECK (button.getToggleState());
            button.setToggleState (false, juce::sendNotificationSync);
            CHECK (plain (r.proc, pid) == 0.0f);
        }
    }

    for (auto* gid : { schema::global::inGain, schema::global::mix, schema::global::outGain })
    {
        INFO (gid);
        auto& slider = control<juce::Slider> (ed, gid);
        const auto* spec = schema::findSpec (gid);
        REQUIRE (spec != nullptr);
        setPlain (r.proc, gid, spec->minValue + 0.25f * (spec->maxValue - spec->minValue));
        CHECK_THAT (slider.getValue(), WithinRel ((double) plain (r.proc, gid), 1e-5));
        slider.setValue ((double) spec->maxValue, juce::sendNotificationSync);
        CHECK_THAT ((double) plain (r.proc, gid), WithinRel ((double) spec->maxValue, 1e-5));
        CHECK_THAT (slider.getDoubleClickReturnValue(), WithinAbs ((double) spec->defaultValue, 1e-6));
    }
    CHECK (control<juce::Slider> (ed, schema::global::outGain).getTextFromValue (-3.0) == "-3.0 dB");
    CHECK (control<juce::Slider> (ed, schema::global::mix).getTextFromValue (50.0) == "50 %");

    auto& bypass = control<juce::Button> (ed, schema::global::bypass);
    setPlain (r.proc, schema::global::bypass, 1.0f);
    CHECK (bypass.getToggleState());
    bypass.setToggleState (false, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::bypass) == 0.0f);
}

TEST_CASE ("Editor value fields show units and accept typed values", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    REQUIRE (r.proc.getBandSlots().createBand() == 1);
    ed.refreshFromProcessor();
    ed.selectSlot (1);

    auto& thresh = control<juce::Slider> (ed, id (1, schema::band::thresh));
    CHECK (thresh.getTextFromValue (-18.0) == "-18.0 dB");
    CHECK_THAT (thresh.getValueFromText ("-30"), WithinRel (-30.0, 1e-9));

    auto& hi = control<juce::Slider> (ed, id (1, schema::band::fHi));
    CHECK (hi.getTextFromValue (2500.0) == "2.50 kHz");
    CHECK_THAT (hi.getValueFromText ("3.2k"), WithinRel (3200.0, 1e-9));

    auto& ratio = control<juce::Slider> (ed, id (1, schema::band::ratio));
    CHECK (ratio.getTextFromValue (100.0) == "inf:1");
    CHECK_THAT (ratio.getValueFromText ("inf"), WithinRel (100.0, 1e-9));

    auto& release = control<juce::Slider> (ed, id (1, schema::band::release));
    CHECK (release.getTextFromValue (1500.0) == "1.50 s");
    CHECK_THAT (release.getValueFromText ("0.5 s"), WithinRel (500.0, 1e-9));

    // Screen-reader titles name the band and the control.
    CHECK (thresh.getTitle() == "Band 1 Threshold");
    CHECK (control<juce::Button> (ed, "action_removeBand_1").getTitle() == "Remove Band 1");
}

TEST_CASE ("Editor: add and remove through the buttons, undo and redo through the keys", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    const auto used = [&r] { return r.proc.getBandSlots().usedSlots().size(); };
    // An empty place's "+ Add" (the first one found is the first visible place).
    const auto visibleAdds = [&ed]
    {
        std::vector<juce::Button*> buttons; collect (ed, buttons);
        int n = 0;
        for (auto* b : buttons)
        {
            bool shown = b->getComponentID() == "action_addBand";
            for (juce::Component* c = b; shown && c != nullptr && c != &ed; c = c->getParentComponent())
                shown = c->isVisible();
            if (shown) ++n;
        }
        return n;
    };

    CHECK (used() == 0u);

    click (ed, "action_addBand");
    CHECK (ed.getColumnOrder() == Slots { 1 });
    CHECK (ed.getSelectedSlot() == 1);                  // a new band is selected
    CHECK (ed.getInspector().getSlot() == 1);
    CHECK (r.proc.getBandSlots().usedSlots() == Slots { 1 });

    click (ed, "action_addBand");
    CHECK (ed.getColumnOrder() == Slots { 1, 2 });
    CHECK (ed.getSelectedSlot() == 2);

    click (ed, "action_removeBand_2");                  // removing the selected band moves the selection
    CHECK (ed.getColumnOrder() == Slots { 1 });
    CHECK (ed.getSelectedSlot() == 1);
    CHECK_FALSE (ed.getColumn (2).isVisible());

    undoKey (ed);
    CHECK (ed.getColumnOrder() == Slots { 1, 2 });
    redoKey (ed);
    CHECK (ed.getColumnOrder() == Slots { 1 });
    CHECK_FALSE (r.proc.getBandSlots().canRedo());

    click (ed, "action_removeBand_1");
    CHECK (ed.getColumnOrder().empty());
    CHECK (ed.getSelectedSlot() == 0);
    CHECK (ed.getInspector().getSlot() == 0);

    while (ed.getColumnOrder().size() < (size_t) schema::kActiveSlots)
        click (ed, "action_addBand");

    CHECK (used() == (size_t) schema::kActiveSlots);
    CHECK (visibleAdds() == 0);                         // full: no place left to add one
}

TEST_CASE ("Editor columns are ordered by frequency while identity stays with the slot", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 3; ++i) r.proc.getBandSlots().createBand();   // defaults: 20, 120, 400 Hz
    ed.refreshFromProcessor();
    CHECK (ed.getColumnOrder() == Slots { 1, 2, 3 });

    setPlain (r.proc, id (1, schema::band::fLo), 5000.0f);
    setPlain (r.proc, id (1, schema::band::fHi), 9000.0f);
    ed.refreshFromProcessor();
    CHECK (ed.getColumnOrder() == Slots { 2, 3, 1 });

    // Geometry follows the order; widgets keep their slot's parameters.
    CHECK (ed.getColumn (2).getX() < ed.getColumn (3).getX());
    CHECK (ed.getColumn (3).getX() < ed.getColumn (1).getX());
    CHECK (findById (ed.getColumn (1), juce::String (id (1, schema::band::bypass))) != nullptr);
    CHECK (findById (ed.getColumn (2), juce::String (id (2, schema::band::bypass))) != nullptr);
    for (int slot : { 1, 2, 3 })
        CHECK (findById (ed.getColumn (slot), "action_removeBand_" + juce::String (slot)) != nullptr);
}

TEST_CASE ("Editor: every control is labelled for the parameter it changes", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (2);

    // Accessible title of each control: "Band N <what it is>" (a swapped binding would show here).
    const std::vector<std::pair<const char*, const char*>> sliders {
        { schema::band::thresh, "Threshold" }, { schema::band::ratio, "Ratio" }, { schema::band::attack, "Attack" },
        { schema::band::release, "Release" }, { schema::band::fLo, "Low Frequency" }, { schema::band::fHi, "High Frequency" },
        { schema::band::knee, "Knee" }, { schema::band::range, "Range" }, { schema::band::makeup, "Makeup" },
        { schema::band::mix, "Mix" }, { schema::band::link, "Stereo Link" }, { schema::band::detBlend, "Detector RMS Blend" },
        { schema::band::rmsTime, "RMS Time" }, { schema::band::scLo, "Detector Low Frequency" },
        { schema::band::scHi, "Detector High Frequency" } };
    for (auto& [suffix, what] : sliders)
        CHECK (control<juce::Slider> (ed, id (2, suffix)).getTitle() == juce::String ("Band 2 ") + what);

    const std::vector<std::pair<const char*, const char*>> combos {
        { schema::band::detMode, "Detector" }, { schema::band::stereoMode, "Stereo Mode" }, { schema::band::scSource, "Detector Source" },
        { schema::band::scMode, "Detector Range" }, { schema::band::scChan, "Detector Channels" },
        { schema::band::scRef, "Detector Follows Band" } };
    for (auto& [suffix, what] : combos)
        CHECK (control<juce::ComboBox> (ed, id (2, suffix)).getTitle() == juce::String ("Band 2 ") + what);

    CHECK (control<juce::Button> (ed, id (2, schema::band::bypass)).getTitle() == "Band 2 Bypass");
    CHECK (control<juce::Button> (ed, "action_selectBand_2").getTitle() == "Select Band 2");
    CHECK (control<juce::Slider> (ed, schema::global::inGain).getTitle() == "Input Gain");
    CHECK (control<juce::Slider> (ed, schema::global::outGain).getTitle() == "Output Gain");
    CHECK (control<juce::Slider> (ed, schema::global::mix).getTitle() == "Global Mix");
    CHECK (control<juce::Button> (ed, schema::global::bypass).getTitle() == "Plugin Bypass");

    // The visible caption next to a knob says the same thing as its parameter name.
    ed.selectSlot (1);                                   // band 1's dynamics are in the inspector
    for (auto* suffix : { schema::band::thresh, schema::band::ratio, schema::band::attack, schema::band::release })
    {
        auto& slider = control<juce::Slider> (ed, id (1, suffix));
        std::vector<juce::Label*> labels;
        collect (*slider.getParentComponent(), labels);
        const auto* spec = schema::findSpec (id (1, suffix));
        bool captionFound = false;
        for (auto* l : labels) captionFound = captionFound || juce::String (spec->name).endsWith (l->getText());
        INFO (suffix);
        CHECK (captionFound);
    }

    // The custom look is applied to controls that were built before they had a parent.
    auto& thresh = control<juce::Slider> (ed, id (1, schema::band::thresh));
    std::vector<juce::Label*> valueBoxes;
    collect (thresh, valueBoxes);
    REQUIRE (valueBoxes.size() == 1u);
    // The inspector's large knob values are DM Mono at 13 px.
    CHECK (valueBoxes[0]->getFont().getTypefaceName() == ui::theme::valueFont (13.0f).getTypefaceName());
    CHECK_THAT ((double) valueBoxes[0]->getFont().getHeight(), WithinAbs ((double) ui::theme::valueFont (13.0f).getHeight(), 0.01));
    CHECK (valueBoxes[0]->findColour (juce::Label::outlineColourId).isTransparent());

    // Unreadable typed text keeps the current value instead of jumping to zero.
    thresh.setValue (-24.0, juce::sendNotificationSync);
    CHECK_THAT (thresh.getValueFromText ("abc"), WithinAbs (-24.0, 1e-6));
    CHECK_THAT (thresh.getValueFromText (""), WithinAbs (-24.0, 1e-6));
}

TEST_CASE ("Editor: selection by mouse and keyboard button; removing another band keeps it", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 3; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    CHECK (ed.isRefreshing());                                   // the periodic refresh runs while the editor exists

    ed.selectSlot (5);                                           // not in use: nothing is selected
    CHECK (ed.getSelectedSlot() == 0);
    ed.selectSlot (99);
    CHECK (ed.getSelectedSlot() == 0);

    click (ed, "action_selectBand_2");                           // the slot chip (also reachable by keyboard)
    CHECK (ed.getSelectedSlot() == 2);
    CHECK (ed.getColumn (2).isSelected());
    CHECK_FALSE (ed.getColumn (1).isSelected());

    const auto mouseDownOn = [] (ui::BandColumn& column, juce::Component& target)
    {
        const auto now = juce::Time::getCurrentTime();
        const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), { 2.0f, 2.0f }, juce::ModifierKeys::leftButtonModifier,
                                  juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation,
                                  juce::MouseInputSource::defaultRotation, juce::MouseInputSource::defaultTiltX,
                                  juce::MouseInputSource::defaultTiltY, &target, &target, now, { 2.0f, 2.0f }, now, 1, false);
        column.mouseDown (e);
    };

    // A click on a control of another card selects that band ...
    mouseDownOn (ed.getColumn (3), control<juce::Button> (ed, id (3, schema::band::bypass)));
    CHECK (ed.getSelectedSlot() == 3);
    mouseDownOn (ed.getColumn (1), ed.getColumn (1));
    CHECK (ed.getSelectedSlot() == 1);

    // ... but a click on a remove button does not: removing band 2 leaves band 3 selected.
    ed.selectSlot (3);
    mouseDownOn (ed.getColumn (2), control<juce::Button> (ed, "action_removeBand_2"));
    CHECK (ed.getSelectedSlot() == 3);
    click (ed, "action_removeBand_2");
    CHECK (ed.getSelectedSlot() == 3);
    CHECK (ed.getColumnOrder() == Slots { 1, 3 });
}

TEST_CASE ("Editor: column order uses the lower edge, crossed edges are shown sorted", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 3; ++i) r.proc.getBandSlots().createBand();

    // Lower edges 100 / 200 / 200 Hz, upper edges 5000 / 300 / 250 Hz: ordering by the upper edge
    // would give 3, 2, 1; equal lower edges keep slot order.
    setPlain (r.proc, id (1, schema::band::fLo), 100.0f); setPlain (r.proc, id (1, schema::band::fHi), 5000.0f);
    setPlain (r.proc, id (2, schema::band::fLo), 200.0f); setPlain (r.proc, id (2, schema::band::fHi), 300.0f);
    setPlain (r.proc, id (3, schema::band::fLo), 200.0f); setPlain (r.proc, id (3, schema::band::fHi), 250.0f);
    ed.refreshFromProcessor();
    CHECK (ed.getColumnOrder() == Slots { 1, 2, 3 });

    // Crossed parameters (low 8 kHz, high 50 Hz): the engine uses 50 Hz .. 8 kHz, and so does the UI.
    setPlain (r.proc, id (3, schema::band::fLo), 8000.0f);
    setPlain (r.proc, id (3, schema::band::fHi), 50.0f);
    ed.refreshFromProcessor();
    CHECK (ed.getColumnOrder() == Slots { 3, 1, 2 });
    CHECK_THAT ((double) ed.getColumn (3).getLowHz(), WithinRel (50.0, 1e-5));
    CHECK_THAT ((double) ed.getColumn (3).getHighHz(), WithinRel (8000.0, 1e-5));

    // The strip shows the range sorted, and its name follows the centre of that range.
    ed.selectSlot (3);
    ed.refreshFromProcessor();
    CHECK (ed.getColumn (3).getRangeText() == juce::String::fromUTF8 ("50 \xe2\x80\x93 8.0k Hz"));
    CHECK (ed.getColumn (3).getNameText() == "LOW MID");
    CHECK (ed.getInspector().getTitleText() == juce::String::fromUTF8 ("BAND 3 \xc2\xb7 LOW MID"));
}

TEST_CASE ("Editor meters: both channels, nothing stale after hide / show or when audio stops", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    REQUIRE (r.proc.getBandSlots().createBand() == 1);
    setPlain (r.proc, id (1, schema::band::fLo), 200.0f);
    setPlain (r.proc, id (1, schema::band::fHi), 5000.0f);
    setPlain (r.proc, id (1, schema::band::thresh), -40.0f);
    setPlain (r.proc, id (1, schema::band::ratio), 8.0f);
    setPlain (r.proc, id (1, schema::band::link), 0.0f);
    ed.refreshFromProcessor();
    CHECK_FALSE (ed.isAudioRunning());                           // nothing processed yet

    test::OfflineRenderer renderer (r.proc);
    REQUIRE (renderer.prepare (48000.0, 512, {}));
    auto rightOnly = test::makeNoise (2, 24000, 3u, 0.7f);
    rightOnly.clear (0, 0, rightOnly.getNumSamples());

    // Only the right channel is loud and the band is unlinked: the bar shows the deeper channel.
    renderer.render (rightOnly, nullptr, { 512 });
    ed.refreshFromProcessor();
    CHECK (ed.isAudioRunning());
    CHECK (r.proc.getGainReductionMeter().getGainReductionDb (1, 0) == 0.0f);
    CHECK (ed.getColumn (1).getGrBar().getCurrentDb() < -3.0f);

    // Bypass dims the card's gain-reduction ladder.
    CHECK (ed.getColumn (1).getGrBar().getAlpha() == 1.0f);
    setPlain (r.proc, id (1, schema::band::bypass), 1.0f);
    ed.refreshFromProcessor();
    CHECK (ed.getColumn (1).getGrBar().getAlpha() < 0.6f);
    setPlain (r.proc, id (1, schema::band::bypass), 0.0f);

    // Remove while compressing, keep playing, undo: the old reduction must not reappear.
    renderer.render (rightOnly, nullptr, { 512 });
    ed.refreshFromProcessor();
    click (ed, "action_removeBand_1");
    renderer.render (rightOnly, nullptr, { 512 });               // fades out; the hidden column polls nothing
    undoKey (ed);
    CHECK (ed.getColumn (1).isVisible());
    CHECK (ed.getColumn (1).getGrBar().getHeldDb() == 0.0f);
    CHECK (ed.getColumn (1).getGrBar().getCurrentDb() == 0.0f);

    // Playing again shows reduction; when the host stops processing, the meters and the response
    // curve return to "no reduction" instead of keeping the last value.
    renderer.render (rightOnly, nullptr, { 512 });
    ed.refreshFromProcessor();
    CHECK (ed.getColumn (1).getGrBar().getCurrentDb() < -3.0f);
    CHECK (ed.getSpectrum().bandGain (1) < 0.8);
    for (int i = 0; i < ui::PluginEditor::idleTicksBeforeMetersClear + 1; ++i)
        ed.refreshFromProcessor();
    CHECK_FALSE (ed.isAudioRunning());
    CHECK (ed.getColumn (1).getGrBar().getCurrentDb() == 0.0f);
    CHECK (ed.getSpectrum().bandGain (1) == 1.0);
}

TEST_CASE ("Band edits tell the host that non-parameter state changed", "[ui][editor][state]")
{
    struct Listener : juce::AudioProcessorListener
    {
        int nonParameterChanges = 0;
        void audioProcessorParameterChanged (juce::AudioProcessor*, int, float) override {}
        void audioProcessorChanged (juce::AudioProcessor*, const ChangeDetails& d) override
        {
            if (d.nonParameterStateChanged) ++nonParameterChanges;
        }
    };

    Rig r;
    REQUIRE (r.editor != nullptr);
    Listener listener;
    r.proc.addListener (&listener);

    click (*r.editor, "action_addBand");
    CHECK (listener.nonParameterChanges == 1);
    click (*r.editor, "action_removeBand_1");
    CHECK (listener.nonParameterChanges == 2);
    undoKey (*r.editor);
    CHECK (listener.nonParameterChanges == 3);
    redoKey (*r.editor);
    CHECK (listener.nonParameterChanges == 4);

    // Creating a band by dragging in the spectrum counts too.
    auto& v = r.editor->getSpectrum();
    const float y = v.plotBounds().getCentreY();
    v.beginDrag ({ v.xForFrequency (1000.0), y });
    v.continueDrag ({ v.xForFrequency (4000.0), y });
    v.endDrag();
    CHECK (listener.nonParameterChanges == 5);

    r.proc.removeListener (&listener);
}

TEST_CASE ("Editor follows a state reload while open", "[ui][editor]")
{
    juce::MemoryBlock saved;
    {
        PluginProcessor src;
        REQUIRE (src.getBandSlots().createBand() == 1);
        REQUIRE (src.getBandSlots().createBand() == 2);
        REQUIRE (src.getBandSlots().createBand() == 3);
        REQUIRE (src.getBandSlots().deleteBand (2));
        setPlain (src, id (3, schema::band::thresh), -33.0f);
        setPlain (src, id (3, schema::band::fLo), 700.0f);
        setPlain (src, id (3, schema::band::detMode), 1.0f);
        setPlain (src, id (1, schema::band::bypass), 1.0f);
        src.getStateInformation (saved);
    }

    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (2);
    REQUIRE (ed.getSelectedSlot() == 2);

    r.proc.setStateInformation (saved.getData(), (int) saved.getSize());
    ed.refreshFromProcessor();

    CHECK (ed.getColumnOrder() == Slots { 1, 3 });
    CHECK (ed.getSelectedSlot() == 1);                          // slot 2 no longer exists
    CHECK_FALSE (r.proc.getBandSlots().canUndo());              // history cleared by the load
    CHECK (control<juce::Button> (ed, id (1, schema::band::bypass)).getToggleState());
    ed.selectSlot (3);                                           // the inspector shows the selected band
    CHECK_THAT (control<juce::Slider> (ed, id (3, schema::band::thresh)).getValue(), WithinAbs (-33.0, 1e-4));

    ed.selectSlot (3);
    CHECK_THAT (control<juce::Slider> (ed, id (3, schema::band::fLo)).getValue(), WithinRel (700.0, 1e-5));
    CHECK (control<juce::ComboBox> (ed, id (3, schema::band::detMode)).getSelectedItemIndex() == 1);

    // Detector-dependent enablement: RMS mode uses the RMS window but not the blend amount.
    CHECK (control<juce::Slider> (ed, id (3, schema::band::rmsTime)).isEnabled());
    CHECK_FALSE (control<juce::Slider> (ed, id (3, schema::band::detBlend)).isEnabled());
    setPlain (r.proc, id (3, schema::band::detMode), 0.0f);
    ed.refreshFromProcessor();
    CHECK_FALSE (control<juce::Slider> (ed, id (3, schema::band::rmsTime)).isEnabled());
    setPlain (r.proc, id (3, schema::band::detMode), 2.0f);
    ed.refreshFromProcessor();
    CHECK (control<juce::Slider> (ed, id (3, schema::band::rmsTime)).isEnabled());
    CHECK (control<juce::Slider> (ed, id (3, schema::band::detBlend)).isEnabled());
}

TEST_CASE ("Editor inspector: tabs, routing enablement and the sidechain warning", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    auto& insp = ed.getInspector();
    for (int i = 0; i < 3; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (2);

    // Tabs switch which controls are shown.
    auto& lowFreq = control<juce::Slider> (ed, id (2, schema::band::fLo));
    auto& source = control<juce::ComboBox> (ed, id (2, schema::band::scSource));
    CHECK (insp.getTab() == ui::BandInspector::Tab::Band);
    CHECK (lowFreq.getParentComponent()->isVisible());
    CHECK_FALSE (source.getParentComponent()->isVisible());
    click (ed, "action_inspectorTab_detector");
    CHECK (insp.getTab() == ui::BandInspector::Tab::Detector);
    CHECK_FALSE (lowFreq.getParentComponent()->isVisible());
    CHECK (source.getParentComponent()->isVisible());
    ed.selectSlot (3);                                           // the tab is kept when the selection changes
    CHECK (insp.getTab() == ui::BandInspector::Tab::Detector);
    ed.selectSlot (2);

    auto& adaptive = control<juce::Slider> (ed, id (2, schema::band::adaptRel));
    CHECK_FALSE (adaptive.getParentComponent()->isVisible());
    click (ed, "action_inspectorTab_timing");
    CHECK (insp.getTab() == ui::BandInspector::Tab::Timing);
    CHECK (adaptive.getParentComponent()->isVisible());
    CHECK (control<juce::Slider> (ed, id (2, schema::band::lookahead)).getParentComponent()->isVisible());
    CHECK_FALSE (source.getParentComponent()->isVisible());
    CHECK (adaptive.getTitle() == "Band 2 Adaptive Release");
    CHECK (control<juce::Slider> (ed, id (2, schema::band::freqRel)).getTitle() == "Band 2 Frequency-Dependent Release");
    CHECK (control<juce::Slider> (ed, id (2, schema::band::transient)).getTitle() == "Band 2 Transient Preservation");
    CHECK (adaptive.getTextFromValue (35.0) == "35 %");
    click (ed, "action_inspectorTab_detector");

    // Detector range: follow-band list and custom edges are enabled by the mode.
    auto& follow = control<juce::ComboBox> (ed, id (2, schema::band::scRef));
    auto& detLow = control<juce::Slider> (ed, id (2, schema::band::scLo));
    CHECK_FALSE (follow.isEnabled());
    CHECK_FALSE (detLow.isEnabled());
    setPlain (r.proc, id (2, schema::band::scMode), (float) schema::scModeBand);
    ed.refreshFromProcessor();
    CHECK (follow.isEnabled());
    CHECK_FALSE (detLow.isEnabled());
    CHECK (follow.getNumItems() == 2);                           // bands 1 and 3
    CHECK (follow.getItemText (0) == "Band 1");
    CHECK (follow.getItemText (1) == "Band 3");
    setPlain (r.proc, id (2, schema::band::scMode), (float) schema::scModeCustom);
    ed.refreshFromProcessor();
    CHECK_FALSE (follow.isEnabled());
    CHECK (detLow.isEnabled());

    // A reference to a band that is not in use is shown as such instead of being hidden.
    setPlain (r.proc, id (2, schema::band::scMode), (float) schema::scModeBand);
    setPlain (r.proc, id (2, schema::band::scRef), 6.0f);
    ed.refreshFromProcessor();
    CHECK (follow.getText() == "Band 6 (unused)");

    // Removing a followed band converts the follower to a custom range, and the UI follows.
    setPlain (r.proc, id (2, schema::band::scRef), 1.0f);
    ed.refreshFromProcessor();
    CHECK (follow.getText() == "Band 1");
    REQUIRE (r.proc.getBandSlots().deleteBand (1));
    ed.refreshFromProcessor();
    CHECK (control<juce::ComboBox> (ed, id (2, schema::band::scMode)).getSelectedItemIndex() == schema::scModeCustom);
    CHECK (detLow.isEnabled());
    CHECK_THAT (detLow.getValue(), WithinRel ((double) schema::slotDefaultLo (1), 1e-5));

    // External source without a connected sidechain bus: a visible warning, not a silent no-op.
    CHECK_FALSE (insp.isSidechainWarningShown());
    CHECK (r.proc.getSidechainChannelCount() == 0);
    setPlain (r.proc, id (2, schema::band::scSource), 1.0f);
    ed.refreshFromProcessor();
    CHECK (insp.isSidechainWarningShown());
    {
        test::OfflineRenderer renderer (r.proc);
        REQUIRE (renderer.prepare (48000.0, 256, { 2, 2 }));     // the host connects a stereo sidechain
        ed.refreshFromProcessor();
        CHECK (r.proc.getSidechainChannelCount() == 2);
        CHECK_FALSE (insp.isSidechainWarningShown());
        REQUIRE (renderer.prepare (48000.0, 256, { 1, 0 }));     // mono track, no sidechain
        ed.refreshFromProcessor();
        CHECK (insp.isSidechainWarningShown());
    }

    // Mono: stereo mode and link do not apply. Stereo: the link only acts in Stereo mode.
    auto& stereoMode = control<juce::ComboBox> (ed, id (2, schema::band::stereoMode));
    auto& link = control<juce::Slider> (ed, id (2, schema::band::link));
    CHECK_FALSE (stereoMode.isEnabled());
    CHECK_FALSE (link.isEnabled());
    {
        test::OfflineRenderer renderer (r.proc);
        REQUIRE (renderer.prepare (48000.0, 256, { 2, 0 }));
    }
    ed.refreshFromProcessor();
    CHECK (stereoMode.isEnabled());
    CHECK (link.isEnabled());
    for (const float channelChoice : { 1.0f, 2.0f, 3.0f, 4.0f })  // Mid, Side, Max, Sum: both lanes already agree
    {
        setPlain (r.proc, id (2, schema::band::scChan), channelChoice);
        ed.refreshFromProcessor();
        CHECK_FALSE (link.isEnabled());
    }
    setPlain (r.proc, id (2, schema::band::scChan), 0.0f);        // L/R
    ed.refreshFromProcessor();
    CHECK (link.isEnabled());
    setPlain (r.proc, id (2, schema::band::stereoMode), 4.0f);   // Mid/Side
    ed.refreshFromProcessor();
    CHECK_FALSE (link.isEnabled());

    // Nothing selected: no warning, no tabs.
    ed.selectSlot (0);
    CHECK_FALSE (insp.isSidechainWarningShown());
    CHECK_FALSE (control<juce::Button> (ed, "action_inspectorTab_band").isVisible());
}

TEST_CASE ("Editor: one model choice, the same on the card, the inspector switch and the parameter", "[ui][editor][m3a][model]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    auto& insp = ed.getInspector();
    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (2);

    const auto modelId = id (2, schema::band::model);
    auto& sw = insp.getModelSwitch();
    auto& card = ed.getColumn (2).getModelBox();
    auto& otherCard = ed.getColumn (1).getModelBox();
    REQUIRE (sw.isBound());
    CHECK (sw.getComponentID() == juce::String (modelId));
    CHECK (card.getComponentID() == juce::String (modelId));
    CHECK (sw.getTitle() == "Band 2 Compressor Model");
    CHECK (card.getTitle() == "Band 2 Compressor Model");
    REQUIRE (sw.getNumItems() == 3);
    CHECK (sw.getItemText (0) == "Precision");
    CHECK (sw.getItemText (1) == "FET Classic");
    CHECK (sw.getItemText (2) == "Opto Leveler");
    for (int i = 0; i < 3; ++i) CHECK (sw.isItemEnabled (i));

    const auto shows = [&] (int m)
    {
        INFO ("model " << m);
        CHECK (juce::roundToInt (plain (r.proc, modelId)) == m);
        CHECK (sw.getSelectedItemIndex() == m);
        CHECK (card.getSelectedItemIndex() == m);
        CHECK ((int) insp.getShownModel() == m);
        CHECK (otherCard.getSelectedItemIndex() == 0);   // band 1 untouched
    };
    shows (0);

    // Inspector switch -> parameter -> card.
    sw.setSelectedItemIndex (1, juce::sendNotificationSync);
    ed.refreshFromProcessor();
    shows (1);
    // Card -> parameter -> inspector switch and its large controls.
    card.setSelectedItemIndex (2, juce::sendNotificationSync);
    ed.refreshFromProcessor();
    shows (2);
    // Parameter (automation, preset, host) -> both.
    setPlain (r.proc, modelId, 0.0f);
    ed.refreshFromProcessor();
    shows (0);

    // Selecting the other band rebinds the switch to that band's own model.
    setPlain (r.proc, id (1, schema::band::model), 1.0f);
    ed.selectSlot (1);
    ed.refreshFromProcessor();
    CHECK (sw.getComponentID() == juce::String (id (1, schema::band::model)));
    CHECK (sw.getSelectedItemIndex() == 1);
    CHECK (otherCard.getSelectedItemIndex() == 1);
    ed.selectSlot (0);
    CHECK_FALSE (sw.isBound());
    CHECK (sw.getComponentID().isEmpty());
}

TEST_CASE ("Editor inspector: each model shows its own large controls; unused controls are greyed and kept", "[ui][editor][m3a][model]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    auto& insp = ed.getInspector();
    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (2);
    REQUIRE (insp.getTab() == ui::BandInspector::Tab::Band);

    auto& fetRatio = control<juce::ComboBox> (ed, id (2, schema::band::fetRatio));
    auto& optoMode = control<juce::ComboBox> (ed, id (2, schema::band::optoMode));
    auto& fetAttack = control<juce::Slider> (ed, id (2, schema::band::fetAttack));
    auto& fetRelease = control<juce::Slider> (ed, id (2, schema::band::fetRelease));
    auto& colour = control<juce::Slider> (ed, id (2, schema::band::modelColour));
    auto& thresh = control<juce::Slider> (ed, id (2, schema::band::thresh));
    auto& ratio = control<juce::Slider> (ed, id (2, schema::band::ratio));
    auto& attack = control<juce::Slider> (ed, id (2, schema::band::attack));
    auto& knee = control<juce::Slider> (ed, id (2, schema::band::knee));
    auto& makeup = control<juce::Slider> (ed, id (2, schema::band::makeup));
    auto& detector = control<juce::ComboBox> (ed, id (2, schema::band::detMode));
    CHECK (fetAttack.getTextFromValue (250.0) == juce::String::fromUTF8 ("250 \xc2\xb5s"));

    const auto visible = [&insp] (juce::Component& c)   // visible within the inspector
    {
        for (auto* p = &c; p != nullptr && p != &insp; p = p->getParentComponent())
            if (! p->isVisible()) return false;
        return true;
    };
    const auto inside = [&] (juce::Component& c)
    {
        const auto b = insp.getLocalArea (&c, c.getLocalBounds());
        return ! b.isEmpty() && insp.getLocalBounds().contains (b);
    };

    // Precision (the default): Precision's own large controls; the model controls are hidden.
    CHECK (visible (ratio));
    CHECK (visible (attack));
    CHECK (visible (knee));
    CHECK (visible (thresh));
    CHECK (visible (makeup));
    CHECK_FALSE (visible (fetRatio));
    CHECK_FALSE (visible (optoMode));
    CHECK_FALSE (visible (colour));
    CHECK (detector.isEnabled());

    // FET Classic: its ratio, attack, release and colour replace Ratio / Attack / Release / Knee.
    const float ratioBefore = plain (r.proc, id (2, schema::band::ratio));
    setPlain (r.proc, id (2, schema::band::model), 1.0f);
    ed.refreshFromProcessor();
    CHECK (visible (fetRatio));
    CHECK (visible (fetAttack));
    CHECK (visible (fetRelease));
    CHECK (visible (colour));
    CHECK (visible (thresh));
    CHECK (visible (makeup));
    CHECK_FALSE (visible (ratio));
    CHECK_FALSE (visible (attack));
    CHECK_FALSE (visible (knee));
    CHECK_FALSE (visible (optoMode));
    CHECK (fetRatio.isEnabled());
    CHECK (fetAttack.isEnabled());
    CHECK (colour.isEnabled());
    for (auto* c : std::initializer_list<juce::Component*> { &fetRatio, &fetAttack, &fetRelease, &colour, &thresh, &makeup })
        CHECK (inside (*c));
    CHECK_FALSE (detector.isEnabled());                  // greyed: the model has its own detector
    CHECK (plain (r.proc, id (2, schema::band::ratio)) == ratioBefore);

    // The Detector tab says why its controls are greyed.
    click (ed, "action_inspectorTab_detector");
    CHECK (insp.getTab() == ui::BandInspector::Tab::Detector);
    click (ed, "action_inspectorTab_band");

    // Opto Leveler: its mode and colour; the FET controls are hidden.
    setPlain (r.proc, id (2, schema::band::model), 2.0f);
    ed.refreshFromProcessor();
    CHECK (visible (optoMode));
    CHECK (visible (colour));
    CHECK (optoMode.isEnabled());
    CHECK_FALSE (visible (fetRatio));
    CHECK_FALSE (visible (fetAttack));
    CHECK_FALSE (visible (ratio));
    CHECK (inside (optoMode));

    // Back to Precision: everything returns, the values were kept.
    setPlain (r.proc, id (2, schema::band::model), 0.0f);
    ed.refreshFromProcessor();
    CHECK (visible (ratio));
    CHECK (visible (knee));
    CHECK (ratio.isEnabled());
    CHECK (knee.isEnabled());
    CHECK_FALSE (visible (colour));
    CHECK (detector.isEnabled());
    CHECK (plain (r.proc, id (2, schema::band::ratio)) == ratioBefore);

    // The same at the minimum window size: the model controls stay inside the inspector.
    ed.setSize (ui::PluginEditor::minWidth, ui::PluginEditor::minHeight);
    for (float m : { 1.0f, 2.0f })
    {
        setPlain (r.proc, id (2, schema::band::model), m);
        ed.refreshFromProcessor();
        INFO ("model " << m);
        for (auto* c : std::initializer_list<juce::Component*> { &thresh, &makeup, &colour })
            CHECK (inside (*c));
        CHECK (inside (m == 1.0f ? static_cast<juce::Component&> (fetRatio) : optoMode));
    }
}

TEST_CASE ("Editor master strip: automatic gain read-out, colour, clipper and overlap switches", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;

    auto& autoButton = control<juce::Button> (ed, schema::global::autoGain);
    auto& clip = control<ui::Segment> (ed, schema::global::clipMode);
    auto& ceiling = control<juce::Slider> (ed, schema::global::clipCeiling);
    CHECK (autoButton.getTitle() == "Automatic Gain");
    CHECK (clip.getTitle() == "Output Clip Mode");
    CHECK (ceiling.getTitle() == "Clip Ceiling");

    // Clip: three modes; the ceiling is only enabled while the clipper is on.
    CHECK (clip.getNumItems() == 3);
    CHECK (clip.getItemText (0) == "Off");
    CHECK (clip.getSelectedItemIndex() == 0);
    CHECK_FALSE (ceiling.isEnabled());
    clip.setSelectedItemIndex (2, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::clipMode) == 2.0f);
    ed.refreshFromProcessor();
    CHECK (ceiling.isEnabled());
    CHECK (ceiling.getTextFromValue (-0.3) == "-0.3 dB");
    ceiling.setValue (-3.0, juce::sendNotificationSync);
    CHECK_THAT ((double) plain (r.proc, schema::global::clipCeiling), WithinAbs (-3.0, 1e-5));

    // Colour: the drive only matters with a model chosen; oversampling shows up as latency.
    auto& model = control<ui::Segment> (ed, schema::global::charModel);
    auto& drive = control<juce::Slider> (ed, schema::global::charDrive);
    auto& os = control<ui::Segment> (ed, schema::global::oversampling);
    CHECK (model.getTitle() == "Character Model");
    CHECK (model.getNumItems() == 2);
    CHECK (os.getNumItems() == 4);
    CHECK (os.getItemText (2) == "4x");
    CHECK_FALSE (drive.isEnabled());
    model.setSelectedItemIndex (1, juce::sendNotificationSync);
    ed.refreshFromProcessor();
    CHECK (drive.isEnabled());
    CHECK (drive.getTitle() == "Character Drive");
    os.setSelectedItemIndex (2, juce::sendNotificationSync);
    CHECK (r.proc.getLatencySamples() == 53);
    ed.refreshFromProcessor();
    CHECK (ed.getLatencyText() == "LAT 1.1 ms");
    os.setSelectedItemIndex (0, juce::sendNotificationSync);
    model.setSelectedItemIndex (0, juce::sendNotificationSync);
    ed.refreshFromProcessor();

    // The clipper's own oversampling: its own latency, on top of the colour's, clipper on or off.
    auto& clipOs = control<ui::Segment> (ed, schema::global::clipOversampling);
    CHECK (clipOs.getTitle() == "Clip Oversampling");
    CHECK (clipOs.getNumItems() == 4);
    CHECK (clipOs.getSelectedItemIndex() == 0);
    CHECK (clipOs.isEnabled());
    clipOs.setSelectedItemIndex (1, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::clipOversampling) == 1.0f);
    CHECK (r.proc.getLatencySamples() == 47);
    os.setSelectedItemIndex (2, juce::sendNotificationSync);
    CHECK (r.proc.getLatencySamples() == 47 + 53);
    os.setSelectedItemIndex (0, juce::sendNotificationSync);
    clipOs.setSelectedItemIndex (0, juce::sendNotificationSync);
    CHECK (r.proc.getLatencySamples() == 0);
    ed.refreshFromProcessor();

    // Band overlap: Stack by default, Blend selectable, Split listed but not selectable yet.
    auto& overlap = control<ui::Segment> (ed, schema::global::overlapMode);
    CHECK (overlap.getTitle() == "Band Overlap");
    CHECK (overlap.getNumItems() == 3);
    CHECK (overlap.getSelectedItemIndex() == 0);
    CHECK (overlap.isItemEnabled (1));
    CHECK_FALSE (overlap.isItemEnabled (2));
    CHECK (overlap.getCell (2)->getTooltip() == "Not built yet");
    overlap.setSelectedItemIndex (1, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::overlapMode) == 1.0f);
    CHECK (r.proc.getLatencySamples() == 0);
    overlap.setSelectedItemIndex (0, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::overlapMode) == 0.0f);

    // Latency (in the Low Latency tooltip); Fixed Latency is a switch on the Timing tab.
    CHECK (ed.getLatencyText() == "LAT 0.0 ms");
    CHECK (ed.getLowLatencyButton().getTooltip().endsWith ("Latency now: 0.0 ms"));
    r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (1);
    auto& lookahead = control<juce::Slider> (ed, id (1, schema::band::lookahead));
    CHECK (lookahead.getTitle() == "Band 1 Lookahead");
    lookahead.setValue (5.0, juce::sendNotificationSync);
    CHECK (r.proc.getLatencySamples() == 240);
    ed.refreshFromProcessor();
    CHECK (ed.getLatencyText() == "LAT 5.0 ms");
    CHECK (ed.getLowLatencyButton().getTooltip().endsWith ("Latency now: 5.0 ms"));
    ed.getInspector().setTab (ui::BandInspector::Tab::Timing);
    auto& fixed = control<juce::Button> (ed, schema::global::constantLatency);
    CHECK (fixed.getButtonText() == "Fixed Latency");
    CHECK (fixed.isVisible());
    CHECK_FALSE (fixed.getToggleState());          // off by default
    fixed.setToggleState (true, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::constantLatency) == 1.0f);
    ed.refreshFromProcessor();
    CHECK (ed.getLatencyText() == "LAT 10.0 ms");
    fixed.setToggleState (false, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::constantLatency) == 0.0f);
    ed.getInspector().setTab (ui::BandInspector::Tab::Band);
    lookahead.setValue (0.0, juce::sendNotificationSync);
    REQUIRE (r.proc.getBandSlots().deleteBand (1));
    ed.refreshFromProcessor();
    CHECK (ed.getLatencyText() == "LAT 0.0 ms");

    // Automatic gain: no read-out while off ("off" next to an "Off" button); the applied correction while on.
    CHECK (ed.getAutoGainText().isEmpty());
    CHECK (autoButton.getButtonText() == "Off");
    const int slot = r.proc.getBandSlots().createBand();
    REQUIRE (slot > 0);
    setPlain (r.proc, id (slot, schema::band::fLo), 20.0f);
    setPlain (r.proc, id (slot, schema::band::fHi), 20000.0f);
    setPlain (r.proc, id (slot, schema::band::thresh), -50.0f);
    setPlain (r.proc, id (slot, schema::band::ratio), 4.0f);
    setPlain (r.proc, schema::global::clipMode, 0.0f);
    autoButton.setToggleState (true, juce::sendNotificationSync);
    CHECK (plain (r.proc, schema::global::autoGain) == 1.0f);

    test::OfflineRenderer renderer (r.proc);
    REQUIRE (renderer.prepare (48000.0, 512, {}));
    renderer.render (test::makeNoise (2, 4 * 48000, 17u, 0.3f), nullptr, { 512 });
    ed.refreshFromProcessor();
    const float correction = r.proc.getEngine().getAutoGainDb();
    REQUIRE (correction > 3.0f);
    CHECK (ed.getAutoGainText() == "+" + juce::String (correction, 1) + " dB");
    CHECK (autoButton.getButtonText() == "On");

    autoButton.setToggleState (false, juce::sendNotificationSync);
    ed.refreshFromProcessor();
    CHECK (ed.getAutoGainText().isEmpty());
}

TEST_CASE ("Editor header: preset browser and A/B buttons", "[ui][editor][presets]")
{
    const auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile ("tl_editor_presets_" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()));
    struct Cleanup { juce::File dir; ~Cleanup() { dir.deleteRecursively(); } } cleanup { tmp };

    // The editor uses the processor's preset manager, which stores user presets in the user's
    // application data folder. The tests must not write there, so this case only reads from it
    // and exercises saving through a manager of its own.
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    auto& presets = r.proc.getPresets();

    CHECK (ed.getPresetText() == "No preset");
    CHECK (control<juce::Button> (ed, "action_abA").getToggleState());
    CHECK_FALSE (control<juce::Button> (ed, "action_abB").getToggleState());

    // Next / previous step through the list; the editor follows (columns, selection, name).
    const auto entries = presets.list();
    REQUIRE (entries.size() >= 5u);
    click (ed, "action_presetNext");
    CHECK (ed.getPresetText() == entries[0].name);
    CHECK (ed.getColumnOrder().size() == 3u);
    CHECK (ed.getSelectedSlot() == 1);                           // something is selected after a load
    click (ed, "action_presetNext");
    CHECK (ed.getPresetText() == entries[1].name);
    CHECK (ed.getColumnOrder().size() == 1u);
    click (ed, "action_presetPrevious");
    CHECK (ed.getPresetText() == entries[0].name);

    // The menu lists every preset with the current one ticked; choosing an entry loads it.
    auto menu = ed.buildPresetMenu();
    juce::PopupMenu::MenuItemIterator it (menu);
    int presetItems = 0, ticked = 0;
    bool deleteEnabled = true;
    while (it.next())
    {
        const auto& item = it.getItem();
        if (item.itemID >= 1 && item.itemID < ui::PluginEditor::menuNewEmpty) { ++presetItems; ticked += item.isTicked ? 1 : 0; }
        if (item.itemID == ui::PluginEditor::menuDeleteCurrent) deleteEnabled = item.isEnabled;
    }
    CHECK (presetItems == (int) entries.size());
    CHECK (ticked == 1);
    CHECK_FALSE (deleteEnabled);                                 // a starter preset cannot be deleted

    ed.handlePresetMenu (4);                                     // fourth entry: the four-band starter
    CHECK (ed.getPresetText() == entries[3].name);
    CHECK (ed.getColumnOrder().size() == 4u);

    ed.handlePresetMenu (ui::PluginEditor::menuNewEmpty);
    CHECK (ed.getPresetText() == "No preset");
    CHECK (ed.getColumnOrder().empty());
    CHECK (ed.getSelectedSlot() == 0);

    // Save with no user preset current: asks for a name (inline field); an unusable name is reported.
    CHECK_FALSE (ed.isNamingPreset());
    click (ed, "action_presetSave");
    CHECK (ed.isNamingPreset());
    ed.savePresetAs ("   ");
    CHECK (ed.getStatusText() == "Enter a name for the preset");
    ed.savePresetAs ("starter - de-ess");
    CHECK (ed.getStatusText() == "That name belongs to a starter preset");
    ed.handlePresetMenu (ui::PluginEditor::menuSaveAs);
    CHECK (ed.isNamingPreset());

    // A/B: B starts as a copy, edits stay in their slot, the lit button follows.
    ed.handlePresetMenu (1);
    const auto nameA = ed.getPresetText();
    click (ed, "action_abB");
    CHECK (control<juce::Button> (ed, "action_abB").getToggleState());
    CHECK_FALSE (control<juce::Button> (ed, "action_abA").getToggleState());
    CHECK (ed.getColumnOrder().size() == 3u);
    click (ed, "action_addBand");
    CHECK (ed.getColumnOrder().size() == 4u);
    click (ed, "action_abA");
    CHECK (ed.getColumnOrder().size() == 3u);
    CHECK (ed.getPresetText() == nameA);
    click (ed, "action_abB");
    CHECK (ed.getColumnOrder().size() == 4u);
    r.proc.getPresets().copyActiveToOther();                    // no button for it; the processor keeps the feature
    click (ed, "action_abA");
    CHECK (ed.getColumnOrder().size() == 4u);

    // A/B lives in the processor: it survives closing and reopening the editor.
    click (ed, "action_abB");
    r.holder.reset();
    auto reopened = openEditor (r.proc);
    auto* ed2 = dynamic_cast<ui::PluginEditor*> (reopened.get());
    REQUIRE (ed2 != nullptr);
    CHECK (control<juce::Button> (*ed2, "action_abB").getToggleState());
    CHECK (ed2->getColumnOrder().size() == 4u);
}

TEST_CASE ("Editor: solo and listen buttons, status banner, cleared when the editor closes", "[ui][editor][audition]")
{
    using Mode = dsp::AuditionMode;
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();

    CHECK_FALSE (control<juce::Button> (ed, "action_soloBand").isVisible());       // nothing selected
    ed.selectSlot (2);
    auto& solo = control<juce::Button> (ed, "action_soloBand");
    auto& listen = control<juce::Button> (ed, "action_listenBand");
    CHECK (solo.isVisible());
    CHECK (solo.getTitle() == "Solo Band 2");
    CHECK (listen.getTitle() == "Listen to the detector of Band 2");
    CHECK (ed.getStatusText().isEmpty());

    click (ed, "action_soloBand");
    CHECK (r.proc.getAuditionMode() == Mode::Solo);
    CHECK (r.proc.getAuditionSlot() == 2);
    CHECK (solo.getToggleState());
    ed.refreshFromProcessor();
    CHECK (ed.getStatusText() == "SOLO: Band 2");

    click (ed, "action_listenBand");                                              // only one at a time
    CHECK (r.proc.getAuditionMode() == Mode::Listen);
    CHECK (listen.getToggleState());
    CHECK_FALSE (solo.getToggleState());
    ed.refreshFromProcessor();
    CHECK (ed.getStatusText() == "LISTENING: Band 2 detector (Main)");
    setPlain (r.proc, id (2, schema::band::scSource), 1.0f);
    ed.refreshFromProcessor();
    CHECK (ed.getStatusText() == "LISTENING: Band 2 detector (External)");

    // Another band selected: its buttons are not lit, the banner still names band 2.
    ed.selectSlot (1);
    CHECK_FALSE (listen.getToggleState());
    ed.refreshFromProcessor();
    CHECK (ed.getStatusText() == "LISTENING: Band 2 detector (External)");
    click (ed, "action_soloBand");                                                // moves the audition to band 1
    CHECK (r.proc.getAuditionMode() == Mode::Solo);
    CHECK (r.proc.getAuditionSlot() == 1);

    click (ed, "action_soloBand");                                                // again: off
    CHECK (r.proc.getAuditionMode() == Mode::None);
    ed.refreshFromProcessor();
    CHECK (ed.getStatusText().isEmpty());

    // Removing the auditioned band and closing the editor both switch it off.
    click (ed, "action_listenBand");
    click (ed, "action_removeBand_1");
    CHECK (r.proc.getAuditionMode() == Mode::None);
    ed.selectSlot (2);
    click (ed, "action_soloBand");
    CHECK (r.proc.getAuditionMode() == Mode::Solo);
    r.holder.reset();
    CHECK (r.proc.getAuditionMode() == Mode::None);
}

TEST_CASE ("Editor console: sidechain routing lives in the inspector's Detector tab", "[ui][editor][routing]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;

    // The Sidechain view only shows the routing; it is edited in the Detector tab.
    CHECK (findById (ed, "action_viewRouting") == nullptr);

    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (1);
    auto& insp = ed.getInspector();
    insp.setTab (ui::BandInspector::Tab::Detector);
    ed.refreshFromProcessor();

    auto& source = control<juce::ComboBox> (ed, id (1, schema::band::scSource));
    CHECK (source.isVisible());
    CHECK (source.getTooltip().containsIgnoreCase ("sidechain"));
    CHECK_FALSE (insp.isSidechainWarningShown());

    // Band 1 on the external sidechain: a warning while the host has none connected.
    setPlain (r.proc, id (1, schema::band::scSource), 1.0f);
    ed.refreshFromProcessor();
    CHECK (insp.isSidechainWarningShown());
    {
        test::OfflineRenderer renderer (r.proc);
        REQUIRE (renderer.prepare (48000.0, 256, { 2, 2 }));     // the host connects a stereo sidechain
        ed.refreshFromProcessor();
        CHECK_FALSE (insp.isSidechainWarningShown());
    }
}

TEST_CASE ("Editor console: empty places, the needle and the clip meter", "[ui][editor][console]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    ed.refreshFromProcessor();

    const auto visiblePlaces = [&ed]
    {
        int n = 0;
        for (int i = 0; i < schema::kActiveSlots; ++i)
            if (ed.getEmptyStrip (i).isVisible()) ++n;
        return n;
    };

    // No bands: eight empty places, each of which adds a band.
    CHECK (visiblePlaces() == schema::kActiveSlots);
    {
        std::vector<juce::Button*> buttons;
        collect (ed.getEmptyStrip (3), buttons);
        REQUIRE (buttons.size() == 1);
        CHECK (buttons[0]->getComponentID() == "action_addBand");
        buttons[0]->onClick();
    }
    ed.refreshFromProcessor();
    CHECK (ed.getColumnOrder().size() == 1);
    CHECK (ed.getSelectedSlot() == ed.getColumnOrder()[0]);
    CHECK (visiblePlaces() == schema::kActiveSlots - 1);

    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    CHECK (visiblePlaces() == schema::kActiveSlots - 3);
    {
        // The empty places follow the strips, at the same width and height.
        const auto last = ed.getColumn (ed.getColumnOrder().back()).getBounds();
        const auto place = ed.getEmptyStrip (0).getBounds();
        CHECK (place.getX() > last.getRight());
        CHECK (place.getWidth() == last.getWidth());
        CHECK (place.getY() == last.getY());
        CHECK (place.getHeight() == last.getHeight());
    }

    // The needle: square-root scale from 0 dB (left) to 20 dB (right), titled with the selected
    // band, inside the inspector's meter well.
    CHECK (ui::NeedleMeter::angleFor (0.0f) == -50.0f);
    CHECK_THAT (ui::NeedleMeter::angleFor (5.0f), WithinAbs (0.0, 1e-4));
    CHECK (ui::NeedleMeter::angleFor (20.0f) == 50.0f);
    CHECK (ui::NeedleMeter::angleFor (40.0f) == 50.0f);
    CHECK (ed.getNeedle().getParentComponent() == &ed.getInspector());
    CHECK (ed.getNeedle().getBounds() == ed.getInspector().getMeterBounds());
    CHECK (ed.getNeedle().getWidth() >= ui::theme::needleMinWidth);
    ed.selectSlot (2);
    CHECK (ed.getNeedle().getTitleText() == juce::String::fromUTF8 ("GAIN REDUCTION \xc2\xb7 BAND 2"));
    ed.selectSlot (0);
    CHECK (ed.getNeedle().getTitleText() == "GAIN REDUCTION");

    // The clip meter: off, then a hard clipper at -6 dB shaving a full-scale sine.
    auto& clip = ed.getClipView();
    const juce::String minus = juce::String::fromUTF8 ("\xe2\x88\x92");
    setPlain (r.proc, schema::global::clipMode, 0.0f);
    ed.refreshFromProcessor();
    CHECK (clip.getShavedText() == "off");
    CHECK (clip.getTagText() == "Clipper off");
    CHECK (ed.getMeterRail().isVisible());

    setPlain (r.proc, schema::global::clipMode, 2.0f);
    setPlain (r.proc, schema::global::clipCeiling, -6.0f);
    CHECK (clip.getTagText() == "Ceiling " + minus + "6.0");

    test::OfflineRenderer renderer (r.proc);
    REQUIRE (renderer.prepare (48000.0, 512, { 2, 0 }));
    const int n = 24000;
    juce::AudioBuffer<float> in (2, n);
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < 2; ++c)
            in.setSample (c, i, (float) std::sin (2.0 * juce::MathConstants<double>::pi * 997.0 * i / 48000.0));
    renderer.render (in, nullptr, { 512 }, false, {});

    double now = juce::Time::getMillisecondCounterHiRes();
    clip.refresh (now, true);
    CHECK (clip.getShavedNowDb() > 4.0f);
    CHECK (clip.getShavedNowDb() < 8.0f);
    CHECK (clip.getShavedHeldDb() == clip.getShavedNowDb());
    CHECK (clip.getShavedText().startsWith (minus));
    {
        const float ceiling = juce::Decibels::decibelsToGain (-6.0f);
        int cut = 0;
        for (int i = 0; i < clip.getNumColumns(); ++i)
        {
            const auto& c = clip.getColumn (i);
            if (c.inPeak <= 0.0f) continue;
            CHECK (c.clipperOn);
            CHECK (c.outPeak <= ceiling * 1.01f);
            if (c.inPeak > c.outPeak) ++cut;
        }
        CHECK (cut > 10);
    }

    // Held for a second after the audio stops, then it falls back and the view clears.
    const float held = clip.getShavedHeldDb();
    clip.refresh (now += 500.0, false);
    CHECK (clip.getShavedHeldDb() == held);
    for (int i = 0; i < 40; ++i) clip.refresh (now += 200.0, false);
    CHECK (clip.getShavedHeldDb() < held - 3.0f);
    for (int i = 0; i < clip.getNumColumns(); ++i)
        CHECK (clip.getColumn (i).inPeak == 0.0f);
}

TEST_CASE ("Editor: no engine switch, and the response curve is the A-prime engine's", "[ui][editor][engine]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;

    // The switch between engines is gone: nothing in the editor carries its id.
    std::function<bool (juce::Component&)> hasEngineSwitch = [&] (juce::Component& c)
    {
        if (c.getComponentID() == "action_engineSelect") return true;
        for (auto* child : c.getChildren())
            if (hasEngineSwitch (*child)) return true;
        return false;
    };
    CHECK_FALSE (hasEngineSwitch (ed));

    REQUIRE (r.proc.getBandSlots().createBand() == 1);
    setPlain (r.proc, id (1, schema::band::fLo), 500.0f);
    setPlain (r.proc, id (1, schema::band::fHi), 2000.0f);
    setPlain (r.proc, id (1, schema::band::thresh), 12.0f);
    setPlain (r.proc, id (1, schema::band::makeup), -12.0f);
    ed.refreshFromProcessor();

    // A-prime: half the command at the nominal edge, the full command at the centre.
    CHECK (r.proc.getEngineKind() == dsp::EngineKind::APrime);
    CHECK_THAT (ed.getSpectrum().responseDbAt (500.0), WithinAbs (-6.0, 0.05));
    CHECK_THAT (ed.getSpectrum().responseDbAt (1000.0), WithinAbs (-12.0, 0.1));

    // Width 200 %: the filter reaches an octave further out each side, so the nominal edge is
    // closer to the full command; the handles (the parameters) stay where they are.
    setPlain (r.proc, id (1, schema::band::width), 200.0f);
    ed.refreshFromProcessor();
    CHECK (ed.getSpectrum().responseDbAt (500.0) < -9.0);
    CHECK_THAT (ed.getSpectrum().responseDbAt (250.0), WithinAbs (-6.0, 0.05));
    CHECK_THAT (r.proc.getState().getRawParameterValue (id (1, schema::band::fLo))->load(), WithinAbs (500.0, 0.01));
}

TEST_CASE ("Editor lifecycle: repeated open / close around processing and topology changes", "[ui][editor]")
{
    PluginProcessor p;
    test::OfflineRenderer renderer (p);
    REQUIRE (renderer.prepare (48000.0, 256, {}));
    const auto noise = test::makeNoise (2, 1024, 7u, 0.5f);

    for (int i = 0; i < 60; ++i)
    {
        auto holder = openEditor (p);
        auto* ed = dynamic_cast<ui::PluginEditor*> (holder.get());
        REQUIRE (ed != nullptr);

        if (i % 3 == 0) click (*ed, p.getBandSlots().usedSlots().size() < 8 ? "action_addBand" : "action_removeBand_1");
        const auto used = p.getBandSlots().usedSlots();
        if (! used.empty()) ed->selectSlot (used[(size_t) i % used.size()]);

        renderer.render (noise, nullptr, { 64, 256, 17 });
        ed->refreshFromProcessor();
        ed->setSize (ui::PluginEditor::minWidth + (i * 13) % 400, ui::PluginEditor::defaultHeight);

        if (i % 7 == 0 && ! used.empty())
        {
            // Remove the selected band while its inspector is bound, then close immediately.
            REQUIRE (p.getBandSlots().deleteBand (ed->getSelectedSlot()));
            ed->refreshFromProcessor();
        }

        // The editor agrees with the processor at every step ...
        auto shown = ed->getColumnOrder();
        std::sort (shown.begin(), shown.end());
        REQUIRE (shown == p.getBandSlots().usedSlots());
        REQUIRE ((ed->getSelectedSlot() == 0 || p.getBandSlots().isUsed (ed->getSelectedSlot())));
        REQUIRE (ed->getInspector().getSlot() == ed->getSelectedSlot());
        REQUIRE (p.getActiveEditor() == ed);
        REQUIRE (p.isAnalyzerActive());

        // ... and closing it leaves nothing behind.
        holder.reset();
        REQUIRE (p.getActiveEditor() == nullptr);
        REQUIRE_FALSE (p.isAnalyzerActive());
    }

    // Closing the editor before or after a state change leaves the processor usable.
    juce::MemoryBlock state;
    p.getStateInformation (state);
    {
        auto holder = openEditor (p);
        p.setStateInformation (state.getData(), (int) state.getSize());
    }
    const auto out = renderer.render (noise, nullptr, { 256 });
    CHECK (out.getNumSamples() == noise.getNumSamples());
    CHECK (p.getActiveEditor() == nullptr);
}

TEST_CASE ("Audio is bit-identical with and without an open editor", "[ui][editor]")
{
    const auto configure = [] (PluginProcessor& p)
    {
        for (int i = 0; i < 3; ++i) p.getBandSlots().createBand();
        setPlain (p, id (1, schema::band::thresh), -40.0f);
        setPlain (p, id (1, schema::band::ratio), 8.0f);
        setPlain (p, id (2, schema::band::thresh), -35.0f);
        setPlain (p, id (2, schema::band::detMode), 1.0f);
        setPlain (p, id (3, schema::band::thresh), -30.0f);
        setPlain (p, id (3, schema::band::link), 0.0f);
    };

    const auto noise = test::makeNoise (2, 48000, 99u, 0.7f);
    const std::vector<int> blocks { 64, 480, 1, 512, 33 };

    PluginProcessor headless;
    configure (headless);
    test::OfflineRenderer r1 (headless);
    REQUIRE (r1.prepare (48000.0, 512, {}));
    const auto reference = r1.render (noise, nullptr, blocks);

    PluginProcessor withEditor;
    configure (withEditor);
    auto holder = openEditor (withEditor);
    auto* ed = dynamic_cast<ui::PluginEditor*> (holder.get());
    REQUIRE (ed != nullptr);
    test::OfflineRenderer r2 (withEditor);
    REQUIRE (r2.prepare (48000.0, 512, {}));

    const auto out = r2.render (noise, nullptr, blocks, false, [ed] (int block, PluginProcessor&)
    {
        ed->refreshFromProcessor();                       // meter polling between blocks
        ed->selectSlot (1 + block % 3);                   // inspector re-binding
        if (block % 5 == 0) ed->setSize (ui::PluginEditor::minWidth + (block * 7) % 500, ui::PluginEditor::defaultHeight);
    });

    CHECK (test::bitIdentical (reference, out));

    // The compressor really was working (otherwise the comparison proves nothing).
    CHECK_FALSE (test::bitIdentical (reference, noise));
}

TEST_CASE ("Editor GR read-out follows the meter and holds the deepest value", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    REQUIRE (r.proc.getBandSlots().createBand() == 1);
    setPlain (r.proc, id (1, schema::band::fLo), 200.0f);
    setPlain (r.proc, id (1, schema::band::fHi), 5000.0f);
    setPlain (r.proc, id (1, schema::band::thresh), -40.0f);
    setPlain (r.proc, id (1, schema::band::ratio), 8.0f);
    ed.refreshFromProcessor();
    CHECK (ed.getColumn (1).getGrBar().getCurrentDb() == 0.0f);

    test::OfflineRenderer renderer (r.proc);
    REQUIRE (renderer.prepare (48000.0, 512, {}));
    renderer.render (test::makeNoise (2, 24000, 3u, 0.7f), nullptr, { 512 });
    ed.refreshFromProcessor();

    const float shown = ed.getColumn (1).getGrBar().getCurrentDb();
    CHECK (shown < -3.0f);
    CHECK (shown >= -24.0f);                                // Range default
    CHECK (ed.getColumn (1).getGrBar().getHeldDb() <= shown);

    // The bar itself: deepest value is held for one second, then follows the current value.
    ui::GrBar bar (juce::Colours::white);
    bar.update (-6.0f, 0.0);
    bar.update (-2.0f, 500.0);
    CHECK (bar.getCurrentDb() == -2.0f);
    CHECK (bar.getHeldDb() == -6.0f);
    bar.update (-2.0f, 1001.0);
    CHECK (bar.getHeldDb() == -2.0f);
    bar.update (0.5f, 1002.0);                              // positive input is clamped to 0
    CHECK (bar.getCurrentDb() == 0.0f);
}

TEST_CASE ("Editor layout: eight bands fit without overlap and controls keep their minimum sizes", "[ui][editor]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < schema::kActiveSlots; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (4);

    for (int width : { ui::PluginEditor::minWidth, ui::PluginEditor::defaultWidth, ui::PluginEditor::maxWidth })
    {
        INFO ("editor width " << width);
        ed.setSize (width, ui::PluginEditor::defaultHeight);

        juce::Rectangle<int> previous;
        for (int slot : ed.getColumnOrder())
        {
            auto& col = ed.getColumn (slot);
            INFO ("slot " << slot);
            CHECK (col.isVisible());
            CHECK (ed.getLocalBounds().contains (col.getBounds()));
            CHECK (col.getWidth() >= ui::theme::columnMinWidth);
            CHECK_FALSE (col.getBounds().intersects (previous));
            CHECK_FALSE (col.getBounds().intersects (ed.getInspector().getBounds()));
            previous = col.getBounds();

            // The card keeps its band's bypass and remove buttons and the GR ladder.
            CHECK (col.getLocalBounds().contains (control<juce::Button> (col, id (slot, schema::band::bypass)).getBounds()));
            CHECK (col.getLocalBounds().contains (control<juce::Button> (col, "action_removeBand_" + std::to_string (slot)).getBounds()));
            CHECK (col.getGrBar().getWidth() >= 40);
        }

        // The large controls of the selected band in the inspector.
        for (auto* suffix : { schema::band::thresh, schema::band::ratio, schema::band::attack, schema::band::release })
        {
            auto& s = control<juce::Slider> (ed.getInspector(), id (4, suffix));
            INFO ("primary " << suffix);
            CHECK (juce::jmin (s.getWidth(), s.getHeight() - 28) >= ui::theme::knobPrimary);
        }

        // WCAG 2.2 target size: every button is at least 24 x 24.
        std::vector<juce::Button*> buttons; collect (ed, buttons);
        for (auto* b : buttons)
        {
            if (! b->isShowing() && ! b->isVisible()) continue;
            INFO ("button '" << b->getComponentID() << "'");
            CHECK (b->getWidth() >= 24);
            CHECK (b->getHeight() >= 24);
        }

        for (auto* suffix : kInspectorSuffixes)
        {
            // A model's own controls are laid out while that model is chosen (they replace
            // Precision's Ratio / Attack / Release / Knee); check each with its model.
            const juce::String sfx (suffix);
            const int model = sfx == schema::band::fetRatio || sfx == schema::band::fetAttack || sfx == schema::band::fetRelease ? 1
                            : sfx == schema::band::optoMode || sfx == schema::band::modelColour ? 2 : 0;
            if (juce::roundToInt (plain (r.proc, id (4, schema::band::model))) != model)
            {
                setPlain (r.proc, id (4, schema::band::model), (float) model);
                ed.refreshFromProcessor();
            }
            auto* c = findById (ed.getInspector(), juce::String (id (4, suffix)));
            INFO ("inspector control " << suffix << " (model " << model << ")");
            REQUIRE (c != nullptr);
            CHECK (c->getWidth() >= 32);
            CHECK (c->getHeight() >= 20);
            CHECK (ed.getInspector().getLocalBounds().contains (ed.getInspector().getLocalArea (c, c->getLocalBounds())));
        }
        setPlain (r.proc, id (4, schema::band::model), 0.0f);
        ed.refreshFromProcessor();
    }
}

TEST_CASE ("Editor dynamics view: transfer curve, operating point and gain-reduction history", "[ui][editor][dynamics]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    auto& view = ed.getDynamics();

    // View tabs.
    CHECK (ed.getView() == ui::PluginEditor::View::Spectrum);
    CHECK (ed.getSpectrum().isVisible());
    CHECK_FALSE (view.isVisible());
    click (ed, "action_viewDynamics");
    CHECK (ed.getView() == ui::PluginEditor::View::Dynamics);
    CHECK (view.isVisible());
    CHECK_FALSE (ed.getSpectrum().isVisible());
    CHECK (view.getBounds() == ed.getSpectrum().getBounds());
    CHECK (control<juce::Button> (ed, "action_viewDynamics").getToggleState());

    // No band: unity.
    CHECK (view.getSelectedSlot() == 0);
    CHECK (view.outputLevelDb (-20.0) == -20.0);

    REQUIRE (r.proc.getBandSlots().createBand() == 1);
    setPlain (r.proc, id (1, schema::band::fLo), 200.0f);
    setPlain (r.proc, id (1, schema::band::fHi), 5000.0f);
    setPlain (r.proc, id (1, schema::band::thresh), -30.0f);
    setPlain (r.proc, id (1, schema::band::ratio), 4.0f);
    setPlain (r.proc, id (1, schema::band::knee), 0.0f);
    setPlain (r.proc, id (1, schema::band::range), 12.0f);
    ed.refreshFromProcessor();
    ed.selectSlot (1);
    CHECK (view.getSelectedSlot() == 1);

    // Static curve: unity below the threshold, 4:1 above, clamped by the range, makeup added.
    CHECK_THAT (view.outputLevelDb (-50.0), WithinAbs (-50.0, 1e-4));
    CHECK_THAT (view.outputLevelDb (-22.0), WithinAbs (-28.0, 1e-4));                // 8 dB over -> 2 dB out
    CHECK_THAT (view.outputLevelDb (0.0), WithinAbs (-12.0, 1e-4));                  // range limit: 12 dB
    setPlain (r.proc, id (1, schema::band::makeup), 3.0f);
    CHECK_THAT (view.outputLevelDb (-50.0), WithinAbs (-47.0, 1e-4));
    setPlain (r.proc, id (1, schema::band::makeup), 0.0f);

    // Operating point: the input level that gives a reduction (inverse of the curve).
    CHECK_THAT (view.inputLevelForReduction (-6.0), WithinAbs (-22.0, 1e-3));         // 6 dB reduction = 8 dB over at 4:1
    CHECK_THAT (view.inputLevelForReduction (-12.0), WithinAbs (-14.0, 1e-3));        // start of the range limit
    setPlain (r.proc, id (1, schema::band::knee), 12.0f);
    for (double gr : { -0.5, -3.0, -9.0 })
    {
        const double in = view.inputLevelForReduction (gr);
        CHECK_THAT (view.outputLevelDb (in) - in, WithinAbs (gr, 1e-3));              // round trip through the knee
    }

    // History: one value per tick, oldest first, for every band (not just the selected one).
    std::array<float, ui::DynamicsView::historyLength> values {};
    const int before = view.copyHistory (1, values.data(), (int) values.size());
    test::OfflineRenderer renderer (r.proc);
    REQUIRE (renderer.prepare (48000.0, 512, {}));
    renderer.render (test::makeNoise (2, 24000, 3u, 0.7f), nullptr, { 512 });
    ed.refreshFromProcessor();
    const int after = view.copyHistory (1, values.data(), (int) values.size());
    CHECK (after == before + 1);
    CHECK (values[(size_t) after - 1] == ed.getColumn (1).getGrBar().getCurrentDb());
    CHECK (values[(size_t) after - 1] < -3.0f);
    CHECK (view.copyHistory (2, values.data(), (int) values.size()) == after);        // unused band: zeros, same length
    CHECK (values[(size_t) after - 1] == 0.0f);
    CHECK (view.copyHistory (0, values.data(), 8) == 0);

    for (int i = 0; i < ui::DynamicsView::historyLength + 20; ++i) ed.refreshFromProcessor();
    CHECK (view.copyHistory (1, values.data(), (int) values.size()) == ui::DynamicsView::historyLength);   // bounded
    CHECK (values[ui::DynamicsView::historyLength - 1] == 0.0f);                       // audio stopped: back to zero

    // Geometry: the two panels are inside the view and do not overlap.
    CHECK (view.getLocalBounds().toFloat().contains (view.curveBounds()));
    CHECK (view.getLocalBounds().toFloat().contains (view.historyBounds()));
    CHECK_FALSE (view.curveBounds().intersects (view.historyBounds()));
    CHECK (view.historyBounds().getWidth() > 300.0f);

    click (ed, "action_viewSpectrum");
    CHECK (ed.getSpectrum().isVisible());
}

TEST_CASE ("Editor sidechain view: sources, detector ranges, channels, warnings and selection", "[ui][editor][routing]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    auto& view = ed.getRouting();

    // View tab: same place as the other displays.
    CHECK_FALSE (view.isVisible());
    click (ed, "action_viewSidechain");
    CHECK (ed.getView() == ui::PluginEditor::View::Sidechain);
    CHECK (view.isVisible());
    CHECK_FALSE (ed.getSpectrum().isVisible());
    CHECK_FALSE (ed.getDynamics().isVisible());
    CHECK (view.getBounds() == ed.getSpectrum().getBounds());
    CHECK (control<juce::Button> (ed, "action_viewSidechain").getToggleState());
    CHECK_FALSE (control<juce::Button> (ed, "action_viewSpectrum").getToggleState());

    // No bands: nothing routed.
    ed.refreshFromProcessor();
    CHECK (view.getRoutes().empty());
    CHECK (view.getDescription() == "No bands.");
    CHECK (view.sidechainStateText() == "Not connected");

    for (int i = 0; i < 3; ++i) REQUIRE (r.proc.getBandSlots().createBand() == i + 1);
    ed.refreshFromProcessor();
    REQUIRE (view.getRoutes().size() == 3);

    // Rows follow the column order; defaults: main input, own range, L/R.
    {
        std::vector<int> slots;
        for (const auto& route : view.getRoutes()) slots.push_back (route.slot);
        CHECK (slots == ed.getColumnOrder());
        const auto& first = view.getRoutes()[0];
        CHECK_FALSE (first.external);
        CHECK (first.rangeMode == schema::scModeOwn);
        CHECK (first.detLoHz == first.bandLoHz);
        CHECK (first.detHiHz == first.bandHiHz);
        CHECK (ui::RoutingView::labelText (first).startsWith ("Own range"));
        CHECK (ui::RoutingView::channelText (first) == "L/R");
    }

    const auto routeOf = [&view] (int slot) -> const ui::RoutingView::Route&
    {
        for (const auto& route : view.getRoutes())
            if (route.slot == slot) return route;
        FAIL ("slot " << slot << " not shown");
        return view.getRoutes().front();
    };

    // Band 2 follows band 3's range, and the label says so.
    setPlain (r.proc, id (2, schema::band::scMode), (float) schema::scModeBand);
    setPlain (r.proc, id (2, schema::band::scRef), 3.0f);
    setPlain (r.proc, id (2, schema::band::scChan), 1.0f);
    ed.refreshFromProcessor();
    {
        const auto& route = routeOf (2);
        CHECK (route.rangeMode == schema::scModeBand);
        CHECK (route.refSlot == 3);
        CHECK (route.refUsed);
        CHECK (route.detLoHz == plain (r.proc, id (3, schema::band::fLo)));
        CHECK (route.detHiHz == plain (r.proc, id (3, schema::band::fHi)));
        CHECK (ui::RoutingView::rangeText (route).startsWith ("Band 3 range ("));
        CHECK (ui::RoutingView::channelText (route) == "Mid");
    }

    // A reference to an unused slot keeps that slot's range (as the DSP does) and says it is not in use;
    // one beyond the parameter slots is the band's own range.
    setPlain (r.proc, id (2, schema::band::scRef), 6.0f);
    ed.refreshFromProcessor();
    CHECK_FALSE (routeOf (2).refUsed);
    CHECK (routeOf (2).detLoHz == plain (r.proc, id (6, schema::band::fLo)));
    CHECK (ui::RoutingView::rangeText (routeOf (2)).endsWith ("not in use"));
    setPlain (r.proc, id (2, schema::band::scRef), 12.0f);
    ed.refreshFromProcessor();
    CHECK (routeOf (2).rangeMode == schema::scModeOwn);
    CHECK (routeOf (2).detLoHz == routeOf (2).bandLoHz);

    // Band 3: a custom range.
    setPlain (r.proc, id (3, schema::band::scMode), (float) schema::scModeCustom);
    setPlain (r.proc, id (3, schema::band::scLo), 200.0f);
    setPlain (r.proc, id (3, schema::band::scHi), 2000.0f);
    ed.refreshFromProcessor();
    CHECK_THAT (routeOf (3).detLoHz, WithinRel (200.0f, 1e-3f));
    CHECK_THAT (routeOf (3).detHiHz, WithinRel (2000.0f, 1e-3f));
    CHECK (ui::RoutingView::rangeText (routeOf (3)).startsWith ("Custom "));

    // Band 1 on the external sidechain: a warning while the host has none connected.
    setPlain (r.proc, id (1, schema::band::scSource), 1.0f);
    ed.refreshFromProcessor();
    CHECK (routeOf (1).external);
    CHECK (routeOf (1).sidechainMissing);
    CHECK (view.getDescription().contains ("Band 1 detects the sidechain"));
    CHECK (view.getDescription().contains ("not compressing"));
    {
        test::OfflineRenderer renderer (r.proc);
        REQUIRE (renderer.prepare (48000.0, 256, { 2, 2 }));     // the host connects a stereo sidechain
        ed.refreshFromProcessor();
        CHECK (view.getSidechainChannels() == 2);
        CHECK (view.sidechainStateText() == "2 channels");
        CHECK_FALSE (routeOf (1).sidechainMissing);
        CHECK_FALSE (view.getDescription().contains ("not compressing"));
    }

    // Clicking a band selects it and opens the inspector's Detector tab.
    ed.selectSlot (1);
    ed.getInspector().setTab (ui::BandInspector::Tab::Band);
    for (int i = 0; i < (int) view.getRoutes().size(); ++i)
        CHECK (view.slotAt (view.rowBounds (i).getCentre()) == view.getRoutes()[(size_t) i].slot);
    CHECK (view.slotAt (view.mainNodeBounds().getCentre()) == 0);
    REQUIRE (view.onSelect != nullptr);
    view.onSelect (3);
    CHECK (ed.getSelectedSlot() == 3);
    CHECK (view.getSelectedSlot() == 3);
    CHECK (ed.getInspector().getTab() == ui::BandInspector::Tab::Detector);

    // Removing a band takes its row away.
    r.proc.getBandSlots().deleteBand (3);
    ed.refreshFromProcessor();
    CHECK (view.getRoutes().size() == 2);
    CHECK (view.getSelectedSlot() != 3);

    // Eight bands at the smallest window: rows stay inside the view, do not overlap and leave room
    // for the source nodes and labels.
    while (r.proc.getBandSlots().createBand() != 0) {}
    ed.setSize (ui::PluginEditor::minWidth, ui::PluginEditor::minHeight);
    ed.refreshFromProcessor();
    REQUIRE (view.getRoutes().size() == (size_t) schema::kActiveSlots);
    const auto local = view.getLocalBounds().toFloat();
    for (int i = 0; i < schema::kActiveSlots; ++i)
    {
        INFO ("row " << i);
        CHECK (local.contains (view.rowBounds (i)));
        CHECK (view.rowBounds (i).getHeight() >= 12.0f);
        CHECK (view.labelBounds (i).getX() >= view.mainNodeBounds().getRight() + 40.0f);
        if (i > 0) CHECK_FALSE (view.rowBounds (i).intersects (view.rowBounds (i - 1).reduced (0.0f, 0.5f)));
    }
    CHECK (local.contains (view.mainNodeBounds()));
    CHECK (local.contains (view.sidechainNodeBounds()));
    CHECK_FALSE (view.mainNodeBounds().intersects (view.sidechainNodeBounds()));
}

TEST_CASE ("Editor display tabs: one view at a time, never saved, each fed by real data", "[ui][editor][views]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    const auto before = r.proc.getState().copyState().toXmlString();

    auto& tabs = ed.getViewTabs();
    REQUIRE (tabs.getNumItems() == 3);
    CHECK (tabs.getItemText (0) == "Spectrum");
    CHECK (tabs.getItemText (1) == "Dynamics");
    CHECK (tabs.getItemText (2) == "Sidechain");
    for (int i = 0; i < 3; ++i) CHECK (tabs.isItemEnabled (i));   // every view has its data source

    for (auto [cid, v] : { std::pair { "action_viewDynamics", ui::PluginEditor::View::Dynamics },
                           std::pair { "action_viewSidechain", ui::PluginEditor::View::Sidechain },
                           std::pair { "action_viewSpectrum", ui::PluginEditor::View::Spectrum } })
    {
        click (ed, cid);
        CHECK (ed.getView() == v);
        const int shown = (int) ed.getSpectrum().isVisible() + (int) ed.getDynamics().isVisible() + (int) ed.getRouting().isVisible();
        CHECK (shown == 1);
    }
    // The view is not part of the plugin state.
    CHECK (r.proc.getState().copyState().toXmlString() == before);

    // A new editor opens on the spectrum.
    click (ed, "action_viewDynamics");
    r.holder.reset();
    r.holder = openEditor (r.proc);
    r.editor = dynamic_cast<ui::PluginEditor*> (r.holder.get());
    REQUIRE (r.editor != nullptr);
    CHECK (r.editor->getView() == ui::PluginEditor::View::Spectrum);
}

TEST_CASE ("Editor header: the preset name is centred between its arrows", "[ui][editor][presets]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;

    for (int width : { ui::PluginEditor::minWidth, ui::PluginEditor::defaultWidth, ui::PluginEditor::maxWidth })
    {
        INFO ("editor width " << width);
        ed.setSize (width, ui::PluginEditor::defaultHeight);
        const auto field = ed.getPresetBox().getBounds();
        const auto prev = ed.getPresetPrevious().getBounds();
        const auto next = ed.getPresetNext().getBounds();
        const auto save = ed.getPresetSave().getBounds();
        // Symmetric arrows: the field's centre is the centre between them, so centred text is too.
        CHECK (field.getX() - prev.getRight() == next.getX() - field.getRight());
        CHECK (prev.getWidth() == next.getWidth());
        CHECK_FALSE (field.intersects (prev));
        CHECK_FALSE (field.intersects (next));
        CHECK (save.getX() >= next.getRight());
        CHECK (field.getWidth() >= 120);
    }

    // Short names are drawn whole, long ones shortened with an ellipsis inside the text area.
    const auto area = ui::PluginEditor::PresetBox::textArea (ed.getPresetBox().getLocalBounds().toFloat());
    const auto font = ui::theme::label (13.0f, 0.06f);
    CHECK (ui::PluginEditor::PresetBox::displayedText ("Starter - Drums", area.getWidth()) == "Drums");
    const juce::String longName ("An Extremely Long User Preset Name That Cannot Possibly Fit In The Field");
    const auto shown = ui::PluginEditor::PresetBox::displayedText (longName, area.getWidth());
    CHECK (shown.endsWith (juce::String::fromUTF8 ("\xe2\x80\xa6")));
    CHECK (ui::theme::textWidth (font, shown) <= area.getWidth());
    CHECK (shown.length() > 4);
}

TEST_CASE ("Theme tokens meet the contrast targets", "[ui][theme]")
{
    using namespace ui::theme;

    // Text: at least 4.5:1 on every surface it is drawn on.
    for (auto bg : { background, panel, surface, elevated })
    {
        CHECK (contrastRatio (textHi, bg) >= 4.5);
        CHECK (contrastRatio (textMid, bg) >= 4.5);
    }
    for (auto bg : { background, panel, surface })
        CHECK (contrastRatio (textLow, bg) >= 4.5);

    CHECK (contrastRatio (warning, panel) >= 4.5);          // engine tag
    CHECK (contrastRatio (background, textMid) >= 4.5);     // lit toggle: dark text on light fill
    CHECK (contrastRatio (background, warning) >= 4.5);     // lit plugin bypass

    // Band colours: fills and outlines (>= 3:1), and the slot number drawn on the chip (>= 4.5:1).
    for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
    {
        INFO ("slot " << slot);
        CHECK (contrastRatio (slotColour (slot), panel) >= 3.0);
        CHECK (contrastRatio (slotColour (slot), surface) >= 3.0);
        CHECK (contrastRatio (slotColour (slot), background) >= 3.0);
        CHECK (contrastRatio (background, slotColour (slot)) >= 4.5);
    }

    // Slot colours are pairwise distinct.
    for (int a = 1; a <= schema::kActiveSlots; ++a)
        for (int b = a + 1; b <= schema::kActiveSlots; ++b)
            CHECK (slotColour (a) != slotColour (b));
}

// Hidden (not run by ctest): renders the editor off-screen to PNG files for visual inspection.
//   TL_SCREENSHOT_DIR=/some/dir tl_tests "[.screenshot]"
TEST_CASE ("Editor screenshots", "[.screenshot]")
{
    const auto dir = juce::SystemStats::getEnvironmentVariable ("TL_SCREENSHOT_DIR", {});
    if (dir.isEmpty()) SKIP ("TL_SCREENSHOT_DIR is not set");

    const auto save = [&dir] (juce::Component& c, const juce::String& name, float pixelScale = 2.0f)
    {
        const auto image = c.createComponentSnapshot (c.getLocalBounds(), false, pixelScale);
        juce::File file (juce::File (dir).getChildFile (name + ".png"));
        file.deleteFile();
        juce::FileOutputStream out (file);
        REQUIRE (out.openedOk());
        REQUIRE (juce::PNGImageFormat().writeImageToStream (image, out));
    };

    {
        Rig r;
        REQUIRE (r.editor != nullptr);
        save (*r.editor, "editor_empty");
    }

    for (int bands : { 3, 8 })
    {
        Rig r;
        REQUIRE (r.editor != nullptr);
        for (int i = 0; i < bands; ++i) r.proc.getBandSlots().createBand();
        setPlain (r.proc, id (1, schema::band::thresh), -40.0f);
        setPlain (r.proc, id (1, schema::band::ratio), 8.0f);
        setPlain (r.proc, id (2, schema::band::thresh), -32.0f);
        setPlain (r.proc, id (3, schema::band::bypass), 1.0f);
        setPlain (r.proc, id (2, schema::band::detMode), 2.0f);

        test::OfflineRenderer renderer (r.proc);
        REQUIRE (renderer.prepare (48000.0, 512, {}));
        renderer.render (test::makeNoise (2, 24000, 3u, 0.7f), nullptr, { 512 });

        r.editor->refreshFromProcessor();
        r.editor->selectSlot (2);
        r.editor->refreshFromProcessor();
        save (*r.editor, "editor_" + juce::String (bands) + "_bands");

        if (bands == 3)
        {
            // Every window scale, each rendered at about the same pixel size.
            for (int percent : ui::PluginEditor::uiScaleSteps)
            {
                if (percent == 100) continue;
                r.editor->setUiScalePercent (percent);
                r.editor->refreshFromProcessor();
                save (*r.editor, "editor_3_bands_scale_" + juce::String (percent), 200.0f / (float) percent);
            }
            r.editor->setUiScalePercent (100);

            // A loud passage through a hard clipper, so the needle and the clip meter move.
            setPlain (r.proc, schema::global::clipMode, 2.0f);
            setPlain (r.proc, schema::global::clipCeiling, -3.0f);
            for (int i = 0; i < 40; ++i)
            {
                renderer.render (test::makeNoise (2, 2048, (std::uint32_t) (10 + i), 0.6f + 0.03f * (float) (i % 20)), nullptr, { 512 });
                r.editor->refreshFromProcessor();
            }
            save (*r.editor, "editor_3_bands_clipping");
            setPlain (r.proc, schema::global::clipMode, 0.0f);

            setPlain (r.proc, id (2, schema::band::scSource), 1.0f);
            setPlain (r.proc, id (2, schema::band::scMode), (float) schema::scModeBand);
            r.editor->getInspector().setTab (ui::BandInspector::Tab::Detector);
            r.editor->refreshFromProcessor();
            save (*r.editor, "editor_3_bands_detector_tab");

            // The remaining tab, with everything that is off by default switched on: lookahead
            // with Fixed Latency, colour with oversampling, clipper, automatic gain, the second
            // engine and a mid/side band.
            setPlain (r.proc, id (2, schema::band::scSource), 0.0f);
            setPlain (r.proc, id (2, schema::band::lookahead), 5.0f);
            setPlain (r.proc, id (2, schema::band::adaptRel), 40.0f);
            setPlain (r.proc, id (2, schema::band::stereoMode), 4.0f);
            setPlain (r.proc, schema::global::constantLatency, 1.0f);
            setPlain (r.proc, schema::global::charModel, 1.0f);
            setPlain (r.proc, schema::global::charDrive, 60.0f);
            setPlain (r.proc, schema::global::oversampling, 2.0f);
            setPlain (r.proc, schema::global::clipMode, 1.0f);
            setPlain (r.proc, schema::global::clipCeiling, -1.0f);
            setPlain (r.proc, schema::global::autoGain, 1.0f);
            r.proc.setEngineKind (dsp::EngineKind::APrime);
            REQUIRE (renderer.prepare (48000.0, 512, {}));
            for (int i = 0; i < 20; ++i)
                renderer.render (test::makeNoise (2, 4096, (std::uint32_t) (70 + i), 0.5f), nullptr, { 512 });
            r.editor->getInspector().setTab (ui::BandInspector::Tab::Timing);
            r.editor->refreshFromProcessor();
            save (*r.editor, "editor_3_bands_timing_tab_all_on");
            r.editor->getInspector().setTab (ui::BandInspector::Tab::Band);
            r.editor->refreshFromProcessor();
            save (*r.editor, "editor_3_bands_band_tab_mid_side");

            // Band 2's arrow marker dragged up through its static curve: upward expansion by 8 dB,
            // with the readout. (Its dot carries Makeup.)
            auto& v = r.editor->getSpectrum();
            const auto start = v.arrowPosition (2);
            v.beginDrag (start);
            v.continueDrag ({ start.x, start.y + v.yForResponseDb (8.0 - v.dynamicsDb (2)) - v.yForResponseDb (0.0) });
            for (int i = 0; i < 20; ++i)
            {
                renderer.render (test::makeNoise (2, 4096, (std::uint32_t) (90 + i), 0.5f), nullptr, { 512 });
                r.editor->refreshFromProcessor();
            }
            save (*r.editor, "editor_3_bands_drag_up");
            v.endDrag();
        }

        if (bands == 8)
        {
            r.editor->setSize (ui::PluginEditor::minWidth, ui::PluginEditor::defaultHeight);
            save (*r.editor, "editor_8_bands_min_width");
            r.editor->setSize (ui::PluginEditor::minWidth, ui::PluginEditor::minHeight);
            save (*r.editor, "editor_8_bands_min_size");
        }
    }

    // The approved layout at the reference's aspect (1544 x 1018 is 1.517:1): four bands, band 2
    // selected, a test signal of noise plus three tones through the real processor. Every value
    // on screen comes from that state and that signal.
    {
        Rig r;
        REQUIRE (r.editor != nullptr);
        for (int i = 0; i < 4; ++i) r.proc.getBandSlots().createBand();
        const float edges[4][2] { { 20.0f, 120.0f }, { 120.0f, 400.0f }, { 400.0f, 1800.0f }, { 2000.0f, 6000.0f } };
        for (int slot = 1; slot <= 4; ++slot)
        {
            setPlain (r.proc, id (slot, schema::band::fLo), edges[slot - 1][0]);
            setPlain (r.proc, id (slot, schema::band::fHi), edges[slot - 1][1]);
            setPlain (r.proc, id (slot, schema::band::thresh), -30.0f);
        }

        test::OfflineRenderer renderer (r.proc);
        REQUIRE (renderer.prepare (48000.0, 512, {}));
        const auto signal = [] (int n, std::uint32_t seed)
        {
            auto b = test::makeNoise (2, n, seed, 0.08f);
            static double phase[3] {};
            const double hz[3] { 235.0, 1600.0, 6400.0 }, amp[3] { 0.35, 0.12, 0.06 };
            for (int i = 0; i < n; ++i)
            {
                float v = 0.0f;
                for (int k = 0; k < 3; ++k)
                {
                    v += (float) (amp[k] * std::sin (phase[k]));
                    phase[k] += juce::MathConstants<double>::twoPi * hz[k] / 48000.0;
                }
                for (int c = 0; c < 2; ++c) b.addSample (c, i, v);
            }
            return b;
        };
        r.editor->setSize (1360, 896);
        for (int i = 0; i < 30; ++i)
        {
            renderer.render (signal (2048, (std::uint32_t) (200 + i)), nullptr, { 512 });
            r.editor->refreshFromProcessor();
        }
        r.editor->selectSlot (2);
        r.editor->refreshFromProcessor();
        save (*r.editor, "approved_default");

        // The one-second peak read-out: a deterministic clock, a hover near the 235 Hz tone.
        {
            auto& v = r.editor->getSpectrum();
            double nowMs = 10000.0;
            v.setClockForTesting ([&nowMs] { return nowMs; });
            v.hoverAt ({ v.xForFrequency (235.0), v.plotBounds().getY() + v.plotBounds().getHeight() * 0.6f });
            nowMs += 999.0;
            v.updatePeakHover();
            CHECK_FALSE (v.isPeakCalloutVisible());
            save (v, "tone_hover_999ms_spectrum_only");
            nowMs += 1.0;
            v.updatePeakHover();
            CHECK (v.isPeakCalloutVisible());
            v.repaint();
            save (*r.editor, "approved_hover_visible");
            save (v, "tone_hover_1000ms_spectrum_only");
            juce::File (dir).getChildFile ("tone_hover_readout.txt")
                .replaceWithText ("Three-tone fixture (white noise 0.08 + 235 Hz 0.35, 1.6 kHz 0.12, 6.4 kHz 0.06), 48 kHz.\n"
                                  "Pointer at x(235 Hz), 60 % down the plot. Injected clock.\n"
                                  "999 ms: visible=0\n1000 ms: visible=1, read-out " + juce::String (v.getPeakCalloutHz(), 2) + " Hz\n");
            v.hoverExit();
            v.setClockForTesting ({});
        }

        r.editor->setView (ui::PluginEditor::View::Dynamics);
        r.editor->refreshFromProcessor();
        save (*r.editor, "approved_view_dynamics");
        r.editor->setView (ui::PluginEditor::View::Sidechain);
        r.editor->refreshFromProcessor();
        save (*r.editor, "approved_view_sidechain");
        r.editor->setView (ui::PluginEditor::View::Spectrum);

        save (r.editor->getInspector(), "approved_inspector_band_tab");
        r.editor->getInspector().setTab (ui::BandInspector::Tab::Detector);
        save (r.editor->getInspector(), "approved_inspector_detector_tab");
        r.editor->getInspector().setTab (ui::BandInspector::Tab::Timing);
        save (r.editor->getInspector(), "approved_inspector_timing_tab");
        r.editor->getInspector().setTab (ui::BandInspector::Tab::Band);

        // HiDPI: the same window at 125 % scale, rendered at 2x device pixels.
        r.editor->setUiScalePercent (125);
        r.editor->refreshFromProcessor();
        save (*r.editor, "approved_scale_125_hidpi", 2.0f);
        r.editor->setUiScalePercent (100);
    }

    // Visual evidence on broadband, music-like material (the project owns no recording). A
    // deterministic synthetic mix, seeded, 48 kHz, identical on both channels:
    //   pink noise (Kellet filter on juce::Random seed 1234, ~ -32 dBFS RMS)
    //   + kick every 500 ms (sine sweeping 110 -> 48 Hz, 180 ms decay, peak 0.5)
    //   + bass A1 55 Hz (band-limited saw, 24 harmonics, 0.16 / n, retriggered with the kick)
    //   + pad A3 / C#4 / E4 (6 harmonics each, 0.04 / n)
    //   + hats every 125 ms (differentiated noise, 25 ms decay, 0.12).
    // Same processor state as the shots above (4 bands at -30 dB threshold, band 2 selected),
    // 1360 x 896 at 2x, 1.28 s of audio in 2048-sample chunks, captured after the last refresh.
    {
        Rig r;
        REQUIRE (r.editor != nullptr);
        for (int i = 0; i < 4; ++i) r.proc.getBandSlots().createBand();
        const float edges[4][2] { { 20.0f, 120.0f }, { 120.0f, 400.0f }, { 400.0f, 1800.0f }, { 2000.0f, 6000.0f } };
        for (int slot = 1; slot <= 4; ++slot)
        {
            setPlain (r.proc, id (slot, schema::band::fLo), edges[slot - 1][0]);
            setPlain (r.proc, id (slot, schema::band::fHi), edges[slot - 1][1]);
            setPlain (r.proc, id (slot, schema::band::thresh), -30.0f);
        }

        MusicFixture music;

        test::OfflineRenderer renderer (r.proc);
        REQUIRE (renderer.prepare (48000.0, 512, {}));
        r.editor->setSize (1360, 896);
        int samplesRendered = 0;   // reported with the read-out, so the record states the real duration
        for (int i = 0; i < 30; ++i)
        {
            juce::AudioBuffer<float> b (2, 2048);
            for (int k = 0; k < 2048; ++k)
            {
                const float x = music.next();
                b.setSample (0, k, x);
                b.setSample (1, k, x);
            }
            renderer.render (b, nullptr, { 512 });
            samplesRendered += b.getNumSamples();
            r.editor->refreshFromProcessor();
        }
        r.editor->selectSlot (2);
        r.editor->refreshFromProcessor();
        save (*r.editor, "music_default");
        save (r.editor->getSpectrum(), "music_default_spectrum_only");
        // The whole editor at the default and the minimum window size, same state and signal.
        r.editor->setSize (ui::PluginEditor::defaultWidth, ui::PluginEditor::defaultHeight);
        r.editor->refreshFromProcessor();
        save (*r.editor, "music_editor_default_size");
        r.editor->setSize (ui::PluginEditor::minWidth, ui::PluginEditor::minHeight);
        r.editor->refreshFromProcessor();
        save (*r.editor, "music_editor_min_size");
        r.editor->setSize (1360, 896);
        for (int i = 0; i < 4; ++i)   // the analyzer again after the resizes (each refresh is a new frame)
        {
            juce::AudioBuffer<float> b (2, 2048);
            for (int k = 0; k < 2048; ++k) { const float x = music.next(); b.setSample (0, k, x); b.setSample (1, k, x); }
            renderer.render (b, nullptr, { 512 });
            samplesRendered += b.getNumSamples();
            r.editor->refreshFromProcessor();
        }

        // A visible peak read-out on this material: the pointer steps right from 40 Hz (8 px
        // steps, mid-height, never on a handle) and stays one second at each spot until the first
        // spot with a qualifying peak; the frequency shown is whatever the analyzer measured.
        auto& v = r.editor->getSpectrum();
        double nowMs = 20000.0;
        v.setClockForTesting ([&nowMs] { return nowMs; });
        bool shown = false;
        for (float x = v.xForFrequency (40.0); x < v.plotBounds().getRight() && ! shown; x += 8.0f)
        {
            v.hoverExit();
            v.hoverAt ({ x, v.plotBounds().getY() + v.plotBounds().getHeight() * 0.55f });
            nowMs += 999.0;
            v.updatePeakHover();
            CHECK_FALSE (v.isPeakCalloutVisible());
            nowMs += 1.0;
            v.updatePeakHover();
            shown = v.isPeakCalloutVisible();
        }
        CHECK (shown);
        if (shown)
        {
            save (*r.editor, "music_hover_visible");
            save (v, "music_hover_visible_spectrum_only");
            juce::File (dir).getChildFile ("music_hover_readout.txt")
                .replaceWithText ("Broadband/music fixture (see EditorTests.cpp), 48 kHz, 4 bands at -30 dB.\n"
                                  "Rendered before the hover: " + juce::String (samplesRendered) + " samples ("
                                  + juce::String (samplesRendered / 48000.0, 3) + " s; 1.28 s for music_default, "
                                  "then 4 more 2048-sample chunks after the resized captures).\n"
                                  "Read-out " + juce::String (v.getPeakCalloutHz(), 2) + " Hz, call-out bounds "
                                  + v.getPeakCalloutBounds().toString() + "\n");
        }
        v.hoverExit();
        v.setClockForTesting ({});
    }

    // Read-out avoidance: the pointer on a band's body shows its read-out along the top of the
    // plot; a peak right under it must not be labelled on top of it. The output analyzer is fed
    // directly with a full-scale 3 kHz test tone at 48 kHz (no processor), one band 1.5-9 kHz.
    // First the same hover without the read-out (the preferred placement), then with it.
    {
        Rig r;
        REQUIRE (r.editor != nullptr);
        r.proc.getBandSlots().createBand();
        setPlain (r.proc, id (1, schema::band::fHi), 9000.0f);
        setPlain (r.proc, id (1, schema::band::fLo), 1500.0f);
        setPlain (r.proc, id (1, schema::band::fHi), 9000.0f);
        r.editor->setSize (1360, 896);
        r.editor->selectSlot (1);
        r.editor->refreshFromProcessor();

        auto& v = r.editor->getSpectrum();
        auto& a = v.outputAnalyzerForTesting();
        a.setSampleRate (48000.0);
        a.reset();
        std::vector<float> tone (8192);
        for (size_t i = 0; i < tone.size(); ++i)
            tone[i] = (float) std::sin (juce::MathConstants<double>::twoPi * 3000.0 * (double) i / 48000.0);
        a.push (tone.data(), (int) tone.size());
        a.compute (1000.0f);

        double nowMs = 30000.0;
        v.setClockForTesting ([&nowMs] { return nowMs; });
        const juce::Point<float> p { v.xForFrequency (3000.0), v.plotBounds().getCentreY() + v.plotBounds().getHeight() * 0.1f };
        v.hoverAt (p);
        nowMs += 1000.0;
        v.updatePeakHover();
        CHECK (v.isPeakCalloutVisible());
        save (v, "readout_avoid_0_no_readout_spectrum_only");
        const auto unobstructed = v.getPeakCalloutBounds();
        v.hoverExit();

        v.mouseMove (juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                       &v, &v, juce::Time::getCurrentTime(), p, juce::Time::getCurrentTime(), 0, false));
        nowMs += 1000.0;
        v.updatePeakHover();
        const auto readout = v.getBandReadoutBounds();
        CHECK_FALSE (readout.isEmpty());
        CHECK (unobstructed.intersects (readout));
        CHECK_FALSE (v.getPeakCalloutBounds().intersects (readout));
        save (v, "readout_avoid_1_with_readout_spectrum_only");
        save (*r.editor, "readout_avoid_1_with_readout");
        juce::File (dir).getChildFile ("readout_avoid.txt")
            .replaceWithText ("3 kHz full-scale test tone fed to the output analyzer at 48 kHz; band 1 = 1.5-9 kHz; pointer on the band body.\n"
                              "Without read-out: call-out " + unobstructed.toString() + "\n"
                              "Read-out backing: " + readout.toString() + "\n"
                              "With read-out: visible=" + juce::String ((int) v.isPeakCalloutVisible())
                              + " suppressed=" + juce::String ((int) v.isPeakCalloutSuppressed())
                              + " call-out " + v.getPeakCalloutBounds().toString() + "\n");
        v.hoverExit();
        v.setClockForTesting ({});
    }
}

// Paint cost of the editor and its spectrum display, for comparing looks (software renderer,
// median of 40 paints at 1x and at 2x pixel scale, 8 bands, after real audio). Prints only.
//   tl_tests "[.perf]"
TEST_CASE ("Editor paint cost", "[.perf]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    for (int i = 0; i < 8; ++i) r.proc.getBandSlots().createBand();
    test::OfflineRenderer renderer (r.proc);
    REQUIRE (renderer.prepare (48000.0, 512, {}));
    renderer.render (test::makeNoise (2, 24000, 3u, 0.7f), nullptr, { 512 });
    r.editor->refreshFromProcessor();
    r.editor->selectSlot (2);
    r.editor->refreshFromProcessor();

    juce::Component* spectrum = nullptr;
    std::function<void (juce::Component&)> find = [&] (juce::Component& c)
    {
        for (auto* child : c.getChildren())
        {
            if (dynamic_cast<ui::SpectrumView*> (child) != nullptr) spectrum = child;
            find (*child);
        }
    };
    find (*r.editor);
    REQUIRE (spectrum != nullptr);

    const auto median = [] (juce::Component& c, juce::Rectangle<int> area, float scale)
    {
        std::vector<double> ms;
        for (int i = 0; i < 40; ++i)
        {
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            auto image = c.createComponentSnapshot (area, true, scale);
            ms.push_back (juce::Time::getMillisecondCounterHiRes() - t0);
        }
        std::sort (ms.begin(), ms.end());
        return ms[ms.size() / 2];
    };
    // The editor painted over the spectrum's area: what a 30 Hz spectrum repaint costs, with
    // everything behind it.
    const auto spectrumArea = r.editor->getLocalArea (spectrum, spectrum->getLocalBounds());
    for (float scale : { 1.0f, 2.0f })
    {
        const double editorMs = median (*r.editor, r.editor->getLocalBounds(), scale);
        const double regionMs = median (*r.editor, spectrumArea, scale);
        std::printf ("paint cost at %.0fx: whole editor %.2f ms, spectrum repaint %.2f ms\n", (double) scale, editorMs, regionMs);
    }
}

// The Band tab's secondary row ends with two drop-downs whose captions are left-aligned. At the
// minimum width they used to get the 4 px minimum gap, so "STEREO MODE" and "DIRECTION" read as one
// phrase. They must keep a clear break, fit their captions without truncation and stay inside the
// inspector, at the minimum and the default size.
TEST_CASE ("Inspector: Stereo Mode and Direction captions stay apart at every size", "[ui][editor][inspector]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    r.proc.getBandSlots().createBand();
    r.editor->refreshFromProcessor();
    r.editor->selectSlot (1);

    for (auto size : { juce::Point<int> (ui::PluginEditor::minWidth, ui::PluginEditor::minHeight),
                       juce::Point<int> (ui::PluginEditor::defaultWidth, ui::PluginEditor::defaultHeight) })
    {
        INFO ("editor " << size.x << " x " << size.y);
        r.editor->setSize (size.x, size.y);
        r.editor->refreshFromProcessor();
        auto& inspector = r.editor->getInspector();

        auto* stereoBox = findById (*r.editor, id (1, schema::band::stereoMode));
        auto* directionBox = findById (*r.editor, id (1, schema::band::dynDir));
        REQUIRE (stereoBox != nullptr);
        REQUIRE (directionBox != nullptr);
        auto* stereo = stereoBox->getParentComponent();
        auto* direction = directionBox->getParentComponent();
        REQUIRE (dynamic_cast<ui::ParamCombo*> (stereo) != nullptr);
        REQUIRE (dynamic_cast<ui::ParamCombo*> (direction) != nullptr);

        const auto sb = inspector.getLocalArea (stereo, stereo->getLocalBounds());
        const auto db = inspector.getLocalArea (direction, direction->getLocalBounds());
        INFO ("stereo " << sb.toString() << ", direction " << db.toString());
        CHECK (db.getX() - sb.getRight() >= 12);
        CHECK (inspector.getLocalBounds().contains (sb));
        CHECK (inspector.getLocalBounds().contains (db));

        // Each caption is drawn whole (never cut to three letters), so with the gap above the two
        // captions cannot touch: a caption never draws past its own bounds.
        for (auto [combo, full] : { std::pair { stereo, juce::String ("STEREO MODE") }, std::pair { direction, juce::String ("DIRECTION") } })
        {
            ui::CaptionLabel* caption = nullptr;
            for (auto* child : combo->getChildren())
                if (auto* c = dynamic_cast<ui::CaptionLabel*> (child)) caption = c;
            REQUIRE (caption != nullptr);
            CHECK (caption->getDrawnText() == full);
            CHECK (caption->getRight() <= combo->getWidth());
        }
    }
}

TEST_CASE ("Analyzer tabs: keyboard focus adds its own ring and keeps the selected cyan outline", "[ui][editor][focus]")
{
    // Wiring: the analyzer's view tabs are the outlined variant and take focus; other switches are not.
    {
        Rig r;
        REQUIRE (r.editor != nullptr);
        auto* spectrumTab = dynamic_cast<juce::TextButton*> (findById (*r.editor, "action_viewSpectrum"));
        REQUIRE (spectrumTab != nullptr);
        CHECK ((bool) spectrumTab->getProperties().getWithDefault (ui::style::outlined, false));
        CHECK (spectrumTab->getWantsKeyboardFocus());
        CHECK (spectrumTab->getToggleState());
        auto& os = control<ui::Segment> (*r.editor, schema::global::oversampling);
        CHECK_FALSE (os.hasOutlinedSelection());
        CHECK_FALSE ((bool) os.getCell (0)->getProperties().getWithDefault (ui::style::outlined, false));
    }

    // Drawing: hasKeyboardFocus needs a desktop window, so the focused state goes through the same
    // production routine drawButtonBackground calls, with focus set explicitly.
    const auto cell = juce::Rectangle<float> (2.0f, 1.0f, 80.0f, 24.0f);
    const auto render = [&] (bool on, bool focused, bool outlined)
    {
        juce::Image img (juce::Image::ARGB, 84, 26, true);
        juce::Graphics g (img);
        g.fillAll (ui::theme::analyzerSurface);
        ui::TlLookAndFeel::drawSegmentCellBackground (g, cell, { on, true, false, focused, outlined });
        return img;
    };
    const int x = 42;
    const int focusRow = 1;    // the cell's own edge: cell.reduced (0.5), 1 px
    const int pillRow = 3;     // the pill edge: cell.reduced (2.5), where the selected outline sits
    const auto bright = [] (juce::Colour c) { return c.getBrightness(); };

    const auto selected = render (true, false, true);
    const auto selectedFocused = render (true, true, true);
    // The selected cyan outline is identical with and without focus.
    CHECK (selectedFocused.getPixelAt (x, pillRow) == selected.getPixelAt (x, pillRow));
    const auto edge = selected.getPixelAt (x, pillRow);
    CHECK (edge.getFloatBlue() > edge.getFloatRed() + 0.15f);   // cyan, not the pale focus colour
    // Focus adds a separate pale ring outside it, with a darker gap between the two.
    const auto ring = selectedFocused.getPixelAt (x, focusRow);
    INFO ("ring " << ring.toDisplayString (true) << ", edge " << edge.toDisplayString (true));
    CHECK (bright (ring) > bright (selected.getPixelAt (x, focusRow)) + 0.5f);
    CHECK (ring.getFloatRed() > 0.8f);                           // pale, not cyan
    CHECK (bright (selectedFocused.getPixelAt (x, 2)) < bright (ring) - 0.3f);

    // An unselected analyzer tab with focus shows the same ring.
    CHECK (bright (render (false, true, true).getPixelAt (x, focusRow)) > bright (render (false, false, true).getPixelAt (x, focusRow)) + 0.5f);

    // Ordinary filled switches keep their focus treatment: a dark stroke on the lit pill, nothing outside.
    const auto filled = render (true, false, false);
    const auto filledFocused = render (true, true, false);
    CHECK (bright (filledFocused.getPixelAt (x, pillRow)) < bright (filled.getPixelAt (x, pillRow)) - 0.3f);
    CHECK (filledFocused.getPixelAt (x, focusRow) == filled.getPixelAt (x, focusRow));
}

// Real keyboard focus needs a desktop window, so this capture runs only on request, under a display:
//   TL_SCREENSHOT_DIR=/some/dir xvfb-run -a tl_tests "[.focus-screenshot]"
TEST_CASE ("Analyzer tab focus screenshots", "[.focus-screenshot]")
{
    const auto dir = juce::SystemStats::getEnvironmentVariable ("TL_SCREENSHOT_DIR", {});
    if (dir.isEmpty()) SKIP ("TL_SCREENSHOT_DIR is not set");

    Rig r;
    REQUIRE (r.editor != nullptr);
    r.editor->setSize (ui::PluginEditor::defaultWidth, ui::PluginEditor::defaultHeight);
    r.editor->addToDesktop (0);
    r.editor->setVisible (true);
    auto* tab = dynamic_cast<juce::TextButton*> (findById (*r.editor, "action_viewSpectrum"));
    REQUIRE (tab != nullptr);
    REQUIRE (tab->getToggleState());

    auto& tabs = r.editor->getViewTabs();
    const auto area = r.editor->getLocalArea (&tabs, tabs.getLocalBounds()).expanded (10, 6);
    const auto save = [&] (const juce::String& name)
    {
        r.editor->repaint();
        const auto image = r.editor->createComponentSnapshot (area, false, 4.0f);
        juce::File file (juce::File (dir).getChildFile (name + ".png"));
        file.deleteFile();
        juce::FileOutputStream out (file);
        REQUIRE (out.openedOk());
        REQUIRE (juce::PNGImageFormat().writeImageToStream (image, out));
    };

    juce::Component::unfocusAllComponents();
    REQUIRE_FALSE (tab->hasKeyboardFocus (false));
    save ("analyzer_tab_selected_unfocused");

    tab->grabKeyboardFocus();
    REQUIRE (tab->hasKeyboardFocus (false));
    save ("analyzer_tab_selected_focused");

    // An unselected analyzer tab with focus, beside the selected one.
    auto* dynTab = dynamic_cast<juce::TextButton*> (findById (*r.editor, "action_viewDynamics"));
    REQUIRE (dynTab != nullptr);
    dynTab->grabKeyboardFocus();
    REQUIRE (dynTab->hasKeyboardFocus (false));
    REQUIRE (tab->getToggleState());
    save ("analyzer_tab_unselected_focused");

    juce::Component::unfocusAllComponents();
    r.editor->removeFromDesktop();
}

// Compiled captures of the integrated candidate, one per compressor model of band 2 (LOW,
// 120-400 Hz). Each model gets a fresh instance, the same four bands at -30 dB threshold (as the
// music shots), band 2 selected, and the same 1.28 s of the broadband/music fixture through the
// real processor at 48 kHz; the model's own controls stay at their defaults.
//   TL_SCREENSHOT_DIR=/some/dir tl_tests "[.screenshot]"
TEST_CASE ("Editor screenshots: the three compressor models", "[.screenshot]")
{
    const auto dir = juce::SystemStats::getEnvironmentVariable ("TL_SCREENSHOT_DIR", {});
    if (dir.isEmpty()) SKIP ("TL_SCREENSHOT_DIR is not set");

    const auto save = [&dir] (juce::Component& c, const juce::String& name)
    {
        const auto image = c.createComponentSnapshot (c.getLocalBounds(), false, 2.0f);
        juce::File file (juce::File (dir).getChildFile (name + ".png"));
        file.deleteFile();
        juce::FileOutputStream out (file);
        REQUIRE (out.openedOk());
        REQUIRE (juce::PNGImageFormat().writeImageToStream (image, out));
    };

    juce::String record ("Compressor model captures: band 2 (120-400 Hz) model as named, four bands at -30 dB "
                         "threshold, 1.28 s of the broadband/music fixture at 48 kHz, editor at the default size.\n");
    const char* names[] { "precision", "fet_classic", "opto_leveler" };
    for (int m = 0; m < 3; ++m)
    {
        Rig r;
        REQUIRE (r.editor != nullptr);
        auto& ed = *r.editor;
        for (int i = 0; i < 4; ++i) r.proc.getBandSlots().createBand();
        const float edges[4][2] { { 20.0f, 120.0f }, { 120.0f, 400.0f }, { 400.0f, 1800.0f }, { 2000.0f, 6000.0f } };
        for (int slot = 1; slot <= 4; ++slot)
        {
            setPlain (r.proc, id (slot, schema::band::fLo), edges[slot - 1][0]);
            setPlain (r.proc, id (slot, schema::band::fHi), edges[slot - 1][1]);
            setPlain (r.proc, id (slot, schema::band::thresh), -30.0f);
        }
        setPlain (r.proc, id (2, schema::band::model), (float) m);
        ed.setSize (ui::PluginEditor::defaultWidth, ui::PluginEditor::defaultHeight);
        ed.refreshFromProcessor();
        ed.selectSlot (2);

        test::OfflineRenderer renderer (r.proc);
        REQUIRE (renderer.prepare (48000.0, 512, {}));
        MusicFixture music;
        for (int i = 0; i < 30; ++i)
        {
            juce::AudioBuffer<float> b (2, 2048);
            for (int k = 0; k < 2048; ++k) { const float x = music.next(); b.setSample (0, k, x); b.setSample (1, k, x); }
            renderer.render (b, nullptr, { 512 });
            ed.refreshFromProcessor();
        }

        // The editor shows this model everywhere: parameter, card, inspector switch and controls.
        CHECK (juce::roundToInt (plain (r.proc, id (2, schema::band::model))) == m);
        CHECK (ed.getColumn (2).getModelBox().getSelectedItemIndex() == m);
        CHECK (ed.getInspector().getModelSwitch().getSelectedItemIndex() == m);
        CHECK ((int) ed.getInspector().getShownModel() == m);

        save (ed, juce::String ("model_") + names[m] + "_editor");
        save (ed.getInspector(), juce::String ("model_") + names[m] + "_inspector");
        record << names[m] << ": card shows \"" << ed.getColumn (2).getModelText() << "\", inspector switch lit \""
               << ed.getInspector().getModelSwitch().getItemText (ed.getInspector().getModelSwitch().getSelectedItemIndex())
               << "\"\n";
    }
    juce::File (dir).getChildFile ("model_captures.txt").replaceWithText (record);
}
