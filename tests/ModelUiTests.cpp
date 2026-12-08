// Integration of the M3-A band models with the Soft Glass editor: the card's model selector and
// the inspector's model switch bind the same bN_model parameter; the Band tab shows the model's
// own controls; what a model ignores or forces is greyed and never written. Every test drives the
// real bindings (attachments, parameters, state, undo), not labels.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <map>
#include <memory>

#include "PluginProcessor.h"
#include "support/OfflineRenderer.h"
#include "ui/PluginEditor.h"

using namespace tl;
using Catch::Matchers::WithinAbs;
using Model = ui::BandInspector::Model;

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
using EditorHolder = std::unique_ptr<juce::AudioProcessorEditor, EditorCloser>;
EditorHolder openEditor (PluginProcessor& p) { return EditorHolder (p.createEditorAndMakeActive()); }

struct Rig
{
    PluginProcessor proc;
    EditorHolder holder { openEditor (proc) };
    ui::PluginEditor* editor = dynamic_cast<ui::PluginEditor*> (holder.get());

    void reopen()
    {
        holder.reset();
        holder = openEditor (proc);
        editor = dynamic_cast<ui::PluginEditor*> (holder.get());
        REQUIRE (editor != nullptr);
    }
};

std::string id (int slot, const char* suffix) { return schema::bandParamId (slot, suffix); }
float plain (PluginProcessor& p, const std::string& paramId) { return p.getState().getRawParameterValue (paramId)->load(); }

/** Host automation: a value, no gesture. */
void hostSet (PluginProcessor& p, const std::string& paramId, float v)
{
    auto* prm = p.getState().getParameter (paramId);
    REQUIRE (prm != nullptr);
    prm->setValueNotifyingHost (prm->convertTo0to1 (v));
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

juce::ComboBox& cardSelector (ui::PluginEditor& ed, int slot) { return ed.getColumn (slot).getModelSelector(); }

/** What a user's pick in the card's drop-down does (the popup's result goes through the combo). */
void pickOnCard (ui::PluginEditor& ed, int slot, Model m)
{
    cardSelector (ed, slot).setSelectedItemIndex ((int) m, juce::sendNotificationSync);
}

/** A click on a cell of the inspector's model switch. */
void clickInspectorModel (ui::PluginEditor& ed, Model m)
{
    auto* cell = ed.getInspector().getModelSwitch().getCell ((int) m);
    REQUIRE (cell != nullptr);
    REQUIRE (cell->onClick != nullptr);
    cell->onClick();
}

bool shown (juce::Component& c) { return c.isVisible() && c.getParentComponent() != nullptr && c.getParentComponent()->isVisible(); }

juce::Component& knobOf (ui::PluginEditor& ed, int slot, const char* suffix)
{
    return *control<juce::Slider> (ed.getInspector(), id (slot, suffix)).getParentComponent();
}

juce::Component& switchOf (ui::PluginEditor& ed, int slot, const char* suffix)
{
    // ParamSwitch -> ParamSegment (carries the parameter id) -> cells
    auto& seg = control<ui::Segment> (ed.getInspector(), id (slot, suffix));
    return *seg.getParentComponent();
}

/** Checks the inspector's Band tab shows exactly the panel of `m` for `slot`. */
void checkPanel (ui::PluginEditor& ed, int slot, Model m)
{
    auto& insp = ed.getInspector();
    INFO ("slot " << slot << " model " << (int) m);
    CHECK (insp.getShownModel() == m);
    CHECK (insp.getModelSwitch().getSelectedItemIndex() == (int) m);
    CHECK (cardSelector (ed, slot).getSelectedItemIndex() == (int) m);
    CHECK (ed.getColumn (slot).getModelText() == ui::BandColumn::modelLabels()[(int) m]);

    const bool precision = m == Model::Precision, fet = m == Model::FetClassic, opto = m == Model::OptoLeveler;
    // Shared on every model.
    CHECK (shown (knobOf (ed, slot, schema::band::thresh)));
    CHECK (shown (knobOf (ed, slot, schema::band::makeup)));
    CHECK (shown (knobOf (ed, slot, schema::band::range)));
    CHECK (shown (knobOf (ed, slot, schema::band::mix)));
    // Precision's own.
    for (auto* s : { schema::band::ratio, schema::band::attack, schema::band::release, schema::band::knee })
    {
        INFO (s);
        CHECK (shown (knobOf (ed, slot, s)) == precision);
    }
    // The models' own.
    CHECK (shown (switchOf (ed, slot, schema::band::fetRatio)) == fet);
    CHECK (shown (knobOf (ed, slot, schema::band::fetAttack)) == fet);
    CHECK (shown (knobOf (ed, slot, schema::band::fetRelease)) == fet);
    CHECK (shown (switchOf (ed, slot, schema::band::optoMode)) == opto);
    CHECK (shown (knobOf (ed, slot, schema::band::modelColour)) == ! precision);

    // Truthful legends for the shared controls.
    auto& thr = control<juce::Slider> (insp, id (slot, schema::band::thresh));
    auto& mk = control<juce::Slider> (insp, id (slot, schema::band::makeup));
    const auto band = "Band " + juce::String (slot) + " ";
    CHECK (thr.getTitle() == band + (opto ? "Peak Reduction (Threshold)" : "Threshold"));
    CHECK (mk.getTitle() == band + (fet ? "Output (Makeup)" : opto ? "Gain (Makeup)" : "Makeup"));
}

/** The controls a model ignores or forces (SPEC section 6), on every tab. */
const std::vector<const char*> kIgnored { schema::band::ratio, schema::band::knee, schema::band::attack, schema::band::release,
                                          schema::band::detMode, schema::band::detBlend, schema::band::rmsTime,
                                          schema::band::scSource, schema::band::lookahead, schema::band::adaptRel,
                                          schema::band::freqRel, schema::band::transient, schema::band::dynDir };

juce::Component& ignoredControl (ui::PluginEditor& ed, int slot, const char* suffix)
{
    auto* c = findById (ed.getInspector(), juce::String (id (slot, suffix)));
    REQUIRE (c != nullptr);
    return *c;
}
} // namespace

TEST_CASE ("Model selector: card pick -> parameter -> inspector panel, for every model", "[ui][editor][model]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 3; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (2);
    checkPanel (ed, 2, Model::Precision);

    for (auto m : { Model::FetClassic, Model::OptoLeveler, Model::Precision, Model::OptoLeveler, Model::FetClassic })
    {
        pickOnCard (ed, 2, m);
        CHECK (plain (r.proc, id (2, schema::band::model)) == (float) (int) m);   // the parameter changed
        CHECK (plain (r.proc, id (1, schema::band::model)) == 0.0f);              // no other band did
        CHECK (plain (r.proc, id (3, schema::band::model)) == 0.0f);
        ed.refreshFromProcessor();
        checkPanel (ed, 2, m);
    }
}

TEST_CASE ("Model selector: inspector click -> parameter -> card, and the panel changes at once", "[ui][editor][model]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (1);

    for (auto m : { Model::OptoLeveler, Model::FetClassic, Model::Precision })
    {
        clickInspectorModel (ed, m);
        CHECK (plain (r.proc, id (1, schema::band::model)) == (float) (int) m);
        checkPanel (ed, 1, m);                                   // no refresh needed: the click re-lays the tab
        CHECK (cardSelector (ed, 2).getSelectedItemIndex() == 0); // the other card is untouched
    }
}

TEST_CASE ("Model selector: host automation updates the card and the inspector", "[ui][editor][model]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < 2; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (2);

    for (auto m : { Model::FetClassic, Model::OptoLeveler, Model::Precision })
    {
        hostSet (r.proc, id (2, schema::band::model), (float) (int) m);
        CHECK (cardSelector (ed, 2).getSelectedItemIndex() == (int) m);   // attachment: at once
        ed.refreshFromProcessor();                                       // the editor's timer tick
        checkPanel (ed, 2, m);
    }

    // Automation of an unselected band changes its card only.
    hostSet (r.proc, id (1, schema::band::model), (float) (int) Model::OptoLeveler);
    ed.refreshFromProcessor();
    CHECK (cardSelector (ed, 1).getSelectedItemIndex() == (int) Model::OptoLeveler);
    checkPanel (ed, 2, Model::Precision);
    ed.selectSlot (1);
    checkPanel (ed, 1, Model::OptoLeveler);
}

TEST_CASE ("Model selector: state recall updates cards and inspector; close and reopen keeps it", "[ui][editor][model][state]")
{
    juce::MemoryBlock saved;
    {
        PluginProcessor src;
        for (int i = 0; i < 4; ++i) src.getBandSlots().createBand();
        hostSet (src, id (1, schema::band::model), 1.0f);
        hostSet (src, id (1, schema::band::fetRatio), 2.0f);      // 12:1
        hostSet (src, id (2, schema::band::model), 2.0f);
        hostSet (src, id (2, schema::band::optoMode), 1.0f);      // Limit
        hostSet (src, id (4, schema::band::model), 1.0f);
        src.getStateInformation (saved);
    }

    Rig r;
    REQUIRE (r.editor != nullptr);
    for (int i = 0; i < 4; ++i) r.proc.getBandSlots().createBand();
    hostSet (r.proc, id (1, schema::band::model), 2.0f);           // different values before the load
    hostSet (r.proc, id (3, schema::band::model), 1.0f);
    r.editor->refreshFromProcessor();
    r.editor->selectSlot (1);
    checkPanel (*r.editor, 1, Model::OptoLeveler);

    r.proc.setStateInformation (saved.getData(), (int) saved.getSize());
    r.editor->refreshFromProcessor();
    const Model expected[] { Model::FetClassic, Model::OptoLeveler, Model::Precision, Model::FetClassic };
    for (int slot = 1; slot <= 4; ++slot)
    {
        INFO ("slot " << slot);
        CHECK (cardSelector (*r.editor, slot).getSelectedItemIndex() == (int) expected[slot - 1]);
        r.editor->selectSlot (slot);
        r.editor->refreshFromProcessor();
        checkPanel (*r.editor, slot, expected[slot - 1]);
    }
    r.editor->selectSlot (1);
    CHECK (control<ui::Segment> (r.editor->getInspector(), id (1, schema::band::fetRatio)).getSelectedItemIndex() == 2);
    r.editor->selectSlot (2);
    CHECK (control<ui::Segment> (r.editor->getInspector(), id (2, schema::band::optoMode)).getSelectedItemIndex() == 1);

    // Close and reopen: same state, same panels; opening changed nothing.
    juce::MemoryBlock before, after;
    r.proc.getStateInformation (before);
    r.reopen();
    r.editor->refreshFromProcessor();
    for (int slot = 1; slot <= 4; ++slot)
    {
        r.editor->selectSlot (slot);
        r.editor->refreshFromProcessor();
        checkPanel (*r.editor, slot, expected[slot - 1]);
    }
    r.proc.getStateInformation (after);
    CHECK (before == after);
}

TEST_CASE ("Model selector: a user preset recalls the models into cards and inspector", "[ui][editor][model][presets]")
{
    const juce::TemporaryFile tempDir;
    const auto dir = tempDir.getFile();
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    PresetManager presets (r.proc, dir);    // the real preset path, in a temporary directory
    for (int i = 0; i < 3; ++i) r.proc.getBandSlots().createBand();
    hostSet (r.proc, id (1, schema::band::model), 1.0f);
    hostSet (r.proc, id (1, schema::band::fetAttack), 120.0f);
    hostSet (r.proc, id (3, schema::band::model), 2.0f);
    REQUIRE (presets.saveUser ("Mixed models").wasOk());

    // Change everything the preset holds, through the editor.
    ed.refreshFromProcessor();
    pickOnCard (ed, 1, Model::Precision);
    pickOnCard (ed, 2, Model::OptoLeveler);
    pickOnCard (ed, 3, Model::FetClassic);
    ed.selectSlot (1);
    ed.refreshFromProcessor();
    checkPanel (ed, 1, Model::Precision);

    REQUIRE (presets.loadByName ("Mixed models").wasOk());
    ed.refreshFromProcessor();
    const Model expected[] { Model::FetClassic, Model::Precision, Model::OptoLeveler };
    for (int slot = 1; slot <= 3; ++slot)
    {
        ed.selectSlot (slot);
        ed.refreshFromProcessor();
        checkPanel (ed, slot, expected[slot - 1]);
    }
    CHECK_THAT (plain (r.proc, id (1, schema::band::fetAttack)), WithinAbs (120.0, 0.5));
    dir.deleteRecursively();
}

TEST_CASE ("Model selector: undo and redo of a model change", "[ui][editor][model][undo]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    REQUIRE (r.proc.getBandSlots().createBand() == 1);
    r.proc.getBandSlots().clearHistory();
    ed.refreshFromProcessor();
    ed.selectSlot (1);

    const auto undo = [&ed] { REQUIRE (ed.keyPressed (juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0))); };
    const auto redo = [&ed]
    {
        REQUIRE (ed.keyPressed (juce::KeyPress ('z', juce::ModifierKeys (juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier), 0)));
    };

    pickOnCard (ed, 1, Model::FetClassic);          // card: one gesture
    ed.refreshFromProcessor();
    clickInspectorModel (ed, Model::OptoLeveler);   // inspector: one gesture
    ed.refreshFromProcessor();
    checkPanel (ed, 1, Model::OptoLeveler);
    REQUIRE (r.proc.getBandSlots().canUndo());

    undo();
    ed.refreshFromProcessor();
    CHECK (plain (r.proc, id (1, schema::band::model)) == 1.0f);
    checkPanel (ed, 1, Model::FetClassic);
    undo();
    ed.refreshFromProcessor();
    CHECK (plain (r.proc, id (1, schema::band::model)) == 0.0f);
    checkPanel (ed, 1, Model::Precision);
    redo();
    ed.refreshFromProcessor();
    checkPanel (ed, 1, Model::FetClassic);
    redo();
    ed.refreshFromProcessor();
    checkPanel (ed, 1, Model::OptoLeveler);
}

TEST_CASE ("Model selector: ignored controls are greyed with a reason and keep their values", "[ui][editor][model]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    REQUIRE (r.proc.getBandSlots().createBand() == 1);
    ed.refreshFromProcessor();
    ed.selectSlot (1);

    // Non-default Precision settings, so that a reset or a forced value would show.
    const std::map<const char*, float> settings { { schema::band::ratio, 6.0f }, { schema::band::knee, 3.0f },
                                                  { schema::band::attack, 4.0f }, { schema::band::release, 300.0f },
                                                  { schema::band::detMode, 2.0f }, { schema::band::detBlend, 40.0f },
                                                  { schema::band::rmsTime, 25.0f }, { schema::band::scSource, 1.0f },
                                                  { schema::band::lookahead, 3.0f }, { schema::band::adaptRel, 50.0f },
                                                  { schema::band::freqRel, 30.0f }, { schema::band::transient, 20.0f },
                                                  { schema::band::dynDir, 1.0f } };
    for (auto& [s, v] : settings) hostSet (r.proc, id (1, s), v);
    std::map<const char*, float> stored;
    for (auto& [s, v] : settings) stored[s] = plain (r.proc, id (1, s));
    ed.refreshFromProcessor();

    const auto tabs = { "action_inspectorTab_band", "action_inspectorTab_detector", "action_inspectorTab_timing" };
    for (auto m : { Model::FetClassic, Model::OptoLeveler })
    {
        pickOnCard (ed, 1, m);
        ed.refreshFromProcessor();
        for (auto* s : kIgnored)
        {
            INFO ("model " << (int) m << " control " << s);
            auto& c = ignoredControl (ed, 1, s);
            CHECK_FALSE (c.isEnabled());
            const auto tip = ui::BandInspector::getTooltipOf (*c.getParentComponent());
            CHECK (tip.contains (m == Model::FetClassic ? "FET Classic" : "Opto Leveler"));
            CHECK (tip.contains ("kept for Precision"));
            CHECK (plain (r.proc, id (1, s)) == stored[s]);          // never written
        }
        // Visible greyed controls on each tab (Ratio / Knee / Attack / Release are replaced).
        for (auto* tab : tabs)
        {
            control<juce::Button> (ed, tab).onClick();
            for (auto* s : { schema::band::dynDir, schema::band::detMode, schema::band::scSource, schema::band::lookahead, schema::band::transient })
            {
                auto& c = ignoredControl (ed, 1, s);
                if (shown (c)) CHECK_FALSE (c.isEnabled());
            }
        }
        control<juce::Button> (ed, "action_inspectorTab_band").onClick();
        CHECK (ed.getInspector().getModelNoteText().contains ("kept"));
        // The sidechain warning belongs to Precision (the model detects the main input).
        CHECK_FALSE (ed.getInspector().isSidechainWarningShown());
    }

    pickOnCard (ed, 1, Model::Precision);
    ed.refreshFromProcessor();
    for (auto* s : kIgnored)
    {
        INFO ("Precision " << s);
        CHECK (plain (r.proc, id (1, s)) == stored[s]);
        CHECK_FALSE (ui::BandInspector::getTooltipOf (*ignoredControl (ed, 1, s).getParentComponent()).contains ("kept for Precision"));
    }
    for (auto* s : { schema::band::ratio, schema::band::knee, schema::band::attack, schema::band::release, schema::band::detMode,
                     schema::band::scSource, schema::band::adaptRel, schema::band::freqRel, schema::band::transient, schema::band::dynDir,
                     schema::band::lookahead, schema::band::rmsTime, schema::band::detBlend })
        CHECK (ignoredControl (ed, 1, s).isEnabled());
    CHECK (ed.getInspector().getModelNoteText().isEmpty());
    CHECK (ed.getInspector().isSidechainWarningShown());     // External, nothing connected: Precision warns again
}

TEST_CASE ("Model selector: eight bands with mixed models", "[ui][editor][model]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < schema::kActiveSlots; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();

    const auto modelOf = [] (int slot) { return (Model) (slot % 3); };
    for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
    {
        if (slot % 2 == 0) pickOnCard (ed, slot, modelOf (slot));
        else hostSet (r.proc, id (slot, schema::band::model), (float) (int) modelOf (slot));
    }
    ed.refreshFromProcessor();
    for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
    {
        CHECK (plain (r.proc, id (slot, schema::band::model)) == (float) (int) modelOf (slot));
        ed.selectSlot (slot);
        ed.refreshFromProcessor();
        checkPanel (ed, slot, modelOf (slot));
    }
}

TEST_CASE ("Model selector: panels fit at minimum, default and larger sizes and at every window scale", "[ui][editor][model]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    for (int i = 0; i < schema::kActiveSlots; ++i) r.proc.getBandSlots().createBand();
    ed.refreshFromProcessor();
    ed.selectSlot (3);

    // The window scale (75 to 150 %) transforms one layout; device-pixel scale (HiDPI 2x) changes no
    // layout and is covered by the 2x screenshots.
    for (int scale : { 100, 75, 150 })
    {
        ed.setUiScalePercent (scale);
        for (auto size : { std::pair { ui::PluginEditor::minWidth, ui::PluginEditor::minHeight },
                           std::pair { ui::PluginEditor::defaultWidth, ui::PluginEditor::defaultHeight },
                           std::pair { ui::PluginEditor::maxWidth, ui::PluginEditor::maxHeight } })
        {
            ed.setSize (ui::PluginEditor::scaled (size.first, scale), ui::PluginEditor::scaled (size.second, scale));
            for (auto m : { Model::Precision, Model::FetClassic, Model::OptoLeveler })
            {
                INFO ("scale " << scale << " size " << size.first << "x" << size.second << " model " << (int) m);
                hostSet (r.proc, id (3, schema::band::model), (float) (int) m);
                ed.refreshFromProcessor();
                auto& insp = ed.getInspector();

                // Every visible control of the Band tab is inside the inspector and none overlaps another.
                std::vector<juce::Rectangle<int>> boxes;
                for (auto* c : insp.getChildren())
                {
                    if (! c->isVisible() || c == &insp.getModelSwitch()) continue;
                    if (dynamic_cast<ui::ParamKnob*> (c) == nullptr && dynamic_cast<ui::ParamCombo*> (c) == nullptr
                        && dynamic_cast<ui::ParamSwitch*> (c) == nullptr)
                        continue;
                    CHECK (insp.getLocalBounds().contains (c->getBounds()));
                    CHECK (c->getWidth() >= 32);
                    boxes.push_back (c->getBounds());
                }
                CHECK (boxes.size() >= 10);
                for (size_t i = 0; i < boxes.size(); ++i)
                    for (size_t j = i + 1; j < boxes.size(); ++j)
                        CHECK_FALSE (boxes[i].intersects (boxes[j]));
                CHECK_FALSE (insp.getModelSwitch().getBounds().intersects (control<juce::Slider> (insp, id (3, schema::band::thresh)).getParentComponent()->getBounds()));

                // Stepped ratio and mode cells stay usable targets (24 x 24).
                for (auto* suffix : { schema::band::fetRatio, schema::band::optoMode })
                {
                    auto& seg = control<ui::Segment> (insp, id (3, suffix));
                    for (int i = 0; i < seg.getNumItems(); ++i)
                    {
                        CHECK (seg.getCell (i)->getWidth() >= 24);
                        CHECK (seg.getCell (i)->getHeight() >= 24);
                    }
                }

                // The card selector of every band is on its card.
                for (int slot = 1; slot <= schema::kActiveSlots; ++slot)
                {
                    auto& col = ed.getColumn (slot);
                    auto& sel = col.getModelSelector();
                    CHECK (sel.isVisible());
                    CHECK (col.getLocalBounds().contains (sel.getBounds()));
                    CHECK (sel.getHeight() >= 20);
                }
            }
        }
    }
    ed.setUiScalePercent (100);
}

TEST_CASE ("Model selector: opening the editor does not change the audio of model bands", "[ui][editor][model]")
{
    const auto configure = [] (PluginProcessor& p)
    {
        for (int i = 0; i < 3; ++i) p.getBandSlots().createBand();
        hostSet (p, id (1, schema::band::fLo), 40.0f);
        hostSet (p, id (1, schema::band::fHi), 300.0f);
        hostSet (p, id (1, schema::band::model), 1.0f);
        hostSet (p, id (1, schema::band::fetRatio), 1.0f);
        hostSet (p, id (1, schema::band::thresh), -36.0f);
        hostSet (p, id (2, schema::band::fLo), 300.0f);
        hostSet (p, id (2, schema::band::fHi), 3000.0f);
        hostSet (p, id (2, schema::band::model), 2.0f);
        hostSet (p, id (2, schema::band::thresh), -36.0f);
        hostSet (p, id (3, schema::band::fLo), 3000.0f);
        hostSet (p, id (3, schema::band::fHi), 16000.0f);
        hostSet (p, id (3, schema::band::thresh), -36.0f);
    };

    const auto noise = test::makeNoise (2, 48000, 7u, 0.7f);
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
        ed->refreshFromProcessor();                  // meters, panel switches, tooltips
        ed->selectSlot (1 + block % 3);              // the inspector rebinds model controls
        if (block % 7 == 0) ed->setSize (ui::PluginEditor::minWidth + (block * 11) % 500, ui::PluginEditor::defaultHeight);
    });

    CHECK (test::bitIdentical (reference, out));
    CHECK_FALSE (test::bitIdentical (reference, noise));
}

TEST_CASE ("Model views: dynamics curve follows the model, sidechain view shows the forced main input", "[ui][editor][model][dynamics][routing]")
{
    Rig r;
    REQUIRE (r.editor != nullptr);
    auto& ed = *r.editor;
    REQUIRE (r.proc.getBandSlots().createBand() == 1);
    hostSet (r.proc, id (1, schema::band::thresh), -30.0f);
    hostSet (r.proc, id (1, schema::band::range), 40.0f);
    hostSet (r.proc, id (1, schema::band::ratio), 2.0f);
    ed.refreshFromProcessor();
    ed.selectSlot (1);

    juce::Component* dyn = findById (ed, "action_viewDynamics");
    REQUIRE (dyn != nullptr);
    ui::DynamicsView* view = nullptr;
    std::function<void (juce::Component&)> find = [&] (juce::Component& c)
    {
        for (auto* ch : c.getChildren())
        {
            if (auto* d = dynamic_cast<ui::DynamicsView*> (ch)) view = d;
            find (*ch);
        }
    };
    find (ed);
    REQUIRE (view != nullptr);
    view->setSelectedSlot (1);

    // Precision 2:1 above the knee: slope 1/2.
    const double p0 = view->outputLevelDb (0.0), p1 = view->outputLevelDb (10.0);
    CHECK_THAT (p1 - p0, WithinAbs (5.0, 0.05));

    // FET Classic 20:1 (threshold +3 dB, knee 3 dB): slope 1/20 well above the knee, unity below it.
    hostSet (r.proc, id (1, schema::band::model), 1.0f);
    hostSet (r.proc, id (1, schema::band::fetRatio), 3.0f);
    CHECK_THAT (view->outputLevelDb (10.0) - view->outputLevelDb (0.0), WithinAbs (0.5, 0.05));
    CHECK (view->outputLevelDb (-40.0) == -40.0);
    // Feedback law: G = k/(1+k) (x - T_R) above the knee.
    CHECK_THAT (view->outputLevelDb (0.0), WithinAbs (0.0 - 19.0 / 20.0 * (0.0 - (-27.0)), 0.01));
    // Operating point for a measured reduction lies on the curve.
    const double in = view->inputLevelForReduction (-12.0);
    CHECK_THAT (view->outputLevelDb (in) - in, WithinAbs (-12.0, 0.05));

    // Opto Leveler Compress: 3:1, knee 10 dB, threshold = band threshold.
    hostSet (r.proc, id (1, schema::band::model), 2.0f);
    CHECK_THAT (view->outputLevelDb (10.0) - view->outputLevelDb (0.0), WithinAbs (10.0 / 3.0, 0.05));
    // Range still caps the model's reduction.
    hostSet (r.proc, id (1, schema::band::range), 6.0f);
    CHECK_THAT (view->outputLevelDb (12.0) - 12.0, WithinAbs (-6.0, 1e-9));

    // Sidechain view: External stays stored, but a model band's wire comes from the main input.
    auto* routingPtr = [&] () -> ui::RoutingView*
    {
        ui::RoutingView* found = nullptr;
        std::function<void (juce::Component&)> f = [&] (juce::Component& c)
        {
            for (auto* ch : c.getChildren())
            {
                if (auto* rv = dynamic_cast<ui::RoutingView*> (ch)) found = rv;
                f (*ch);
            }
        };
        f (ed);
        return found;
    }();
    REQUIRE (routingPtr != nullptr);
    hostSet (r.proc, id (1, schema::band::scSource), 1.0f);
    routingPtr->refresh ({ 1 });
    REQUIRE (routingPtr->getRoutes().size() == 1);
    CHECK_FALSE (routingPtr->getRoutes()[0].external);
    CHECK (routingPtr->getRoutes()[0].externalKept);
    CHECK_FALSE (routingPtr->getRoutes()[0].sidechainMissing);
    CHECK (plain (r.proc, id (1, schema::band::scSource)) == 1.0f);
    hostSet (r.proc, id (1, schema::band::model), 0.0f);
    routingPtr->refresh ({ 1 });
    CHECK (routingPtr->getRoutes()[0].external);
    CHECK (routingPtr->getRoutes()[0].sidechainMissing);
}

TEST_CASE ("Focus ring: outlined tabs keep their selection edge, filled switches unchanged", "[ui][theme]")
{
    using LnF = ui::TlLookAndFeel;
    // Filled switches: as before (background ring on the lit pill, cyan on an unlit cell).
    CHECK (LnF::segmentFocusRing (true, false).colour == ui::theme::background);
    CHECK (LnF::segmentFocusRing (false, false).colour == ui::theme::accent);
    CHECK (LnF::segmentFocusRing (true, false).inset == 0.5f);
    // Outlined (analyzer view tabs): never the selection's cyan (a focused unlit tab would look
    // selected), never the background (it would erase the lit tab's cyan edge), and inset so the
    // edge stays whole.
    for (bool lit : { true, false })
    {
        const auto ring = LnF::segmentFocusRing (lit, true);
        CHECK (ring.colour != ui::theme::accent);
        CHECK (ring.colour != ui::theme::background);
        CHECK (ring.inset > 1.5f);
    }

    // Painted: a lit outlined cell keeps cyan on its edge while focused, and its focus ring shows.
    ui::Segment seg;
    seg.setItems ({ "Spectrum", "Dynamics" });
    seg.setOutlinedSelection (true);
    seg.setSelectedItemIndex (0, juce::dontSendNotification);
    seg.setBounds (0, 0, 220, 30);
    ui::TlLookAndFeel lnf;
    seg.setLookAndFeel (&lnf);
    auto* cell = seg.getCell (0);
    juce::Image plainImg (juce::Image::ARGB, cell->getWidth(), cell->getHeight(), true);
    {
        juce::Graphics g (plainImg);
        lnf.drawButtonBackground (g, *cell, {}, false, false);
    }
    // Focus cannot be grabbed off screen; the painted ring is the segmentFocusRing tested above.
    const auto edge = plainImg.getPixelAt (cell->getWidth() / 2, 2);
    CHECK (edge.getGreen() > edge.getRed());   // the cyan selection edge is drawn
    seg.setLookAndFeel (nullptr);
}
