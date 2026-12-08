# Integration: M3-A band models in the Soft Glass editor (C11, UI part of C12)

Branch `integration/m3a-soft-glass-round2`. Worker record; visual acceptance stays with the owner
(nothing here claims it). Same model family, no Codex review.

Primary M3-A integration candidate (owner decision, 8 Dec): draft PR 24 at 630b191, frozen for
Cubase testing. `integration/m3a-soft-glass` (7e8123a), another session's merge of PR 22 1e86645
with the round 1 DSP only, is superseded: checked on 8 Dec, it holds no change this candidate needs
(see `docs/dsp/m3-analog/HANDOFF.md`). It is kept as pushed.

## 1. Inputs

| Input | Ref | SHA |
|---|---|---|
| DSP (PR 23) | `feature/m3a-analog-models` | `34c1397` |
| UI (PR 22, draft) | `origin/claude/happy-hamilton-sjg1nb` | `40cdcfe`, then its head `1e86645` merged in (round 2) |
| Common base | `main` | `478c7fa` |
| DSP round 2 (C7 to C10), merged in afterwards | `feature/m3a-analog-models` | `c50cf7a` (merge `1254f87`) |

Read: `CLAUDE.md` / `AGENTS.md` (both sides), `docs/ui/MULTIBAND_UI_MILESTONE.md`,
`docs/dsp/m3-analog/SPEC.md` section 6 (compatibility table).

## 2. Conflict resolutions

| File | From PR 22 | From PR 23 | Resolution |
|---|---|---|---|
| `AGENTS.md`, `CLAUDE.md` | structure, protocol revision, build/test, screenshot method, review rules, reviewer role (AGENTS only) | M3-A pointers (SPEC/EVIDENCE/REVIEW/HANDOFF), Channel-Strip doc 110 §1, TLAI note, Precision-must-not-change, append-only IDs, owner gates | one file each with both milestones' pointers and a pointer to this record |
| `source/ui/BandInspector.{h,cpp}` | whole layout: meter well, title, Band tab model switch above Threshold/Ratio/Attack/Release, Knee/Makeup side block, secondary row, caption gap | per-band model parameters, Model tab, greying of ignored controls, model tooltips | PR 22 layout kept. The placeholder switch is bound to `bN_model`. PR 23's Model tab is folded into the Band tab (the approved design puts the switch and the model's controls there); its controls become the model panels (section 4). PR 23's greying kept and extended (Ratio/Attack/Release, which PR 22 moved into the inspector) |
| `source/ui/BandColumn.{h,cpp}` | compact card, PRECISION pill | greying of card Ratio/Attack/Release knobs | the card has no knobs any more (PR 22), so PR 23's card greying is dropped; the read-only pill becomes a bound drop-down |
| `tests/EditorTests.cpp` | view tabs, placeholder-model test, music fixture, screenshots | Model-tab test, model IDs in the audit | audit: model IDs kept, `action_compressorModel` / `action_inspectorTab_model` removed (both widgets are now the parameter); the placeholder test and the Model-tab test are replaced by `tests/ModelUiTests.cpp` |
| `tests/CMakeLists.txt` | `SpectrumHoverTests.cpp` | M3-A test files | union, plus `ModelUiTests.cpp` |

Also touched (no conflict): `Controls.{h,cpp}` (`ParamSwitch`, `ParamSegment::clearParameter`,
`ParamKnob::setCaption`, focus ring), `DynamicsView.{h,cpp}`, `RoutingView.{h,cpp}`.
No file under `source/dsp`, `source/ParameterSchema.*`, `source/StateSerialization.*`,
`source/PluginProcessor.*` or `tests/M3a*.cpp` was edited.

## 3. What is wired to what

- Card selector: a `juce::ComboBox` with an `AudioProcessorValueTreeState::ComboBoxAttachment` to
  `bN_model` (items in the parameter's choice order; labels PRECISION / FET CLASSIC / OPTO LEVELER,
  shortened to FET / OPTO / PREC only when a card is too narrow). Drawn as PR 22's pill plus a chevron.
- Inspector switch: `ParamSegment` (`ParameterAttachment`, one gesture per click) to the selected
  band's `bN_model`. The same parameter as the card: no second model parameter, nothing decorative.
- FET Ratio: `ParamSwitch` (caption + mono `ParamSegment`) to `bN_fetRatio`; Opto mode: `ParamSwitch`
  to `bN_optoMode`; FET Attack / Release: large `ParamKnob`s to `bN_fetAttack` / `bN_fetRelease`;
  Model Colour: side `ParamKnob` to `bN_modelColour`.
- Automation, state load, preset recall and undo reach both selectors through the attachments; the
  inspector re-lays its Band tab on its refresh tick (and at once on its own click).
- Band colour stays the slot colour on card chip, curve, handle and inspector knobs; no model accent
  was added.

## 4. Control availability per model (as implemented)

| Control | Precision | FET Classic | Opto Leveler |
|---|---|---|---|
| Threshold | Threshold | Threshold (no separate Input control exists in the DSP) | Peak Reduction (Threshold) |
| Makeup | Makeup | Output (Makeup): after the compressor, outside its loop | Gain (Makeup) |
| Ratio / Knee / Attack / Release (Precision) | shown | hidden from the Band tab, disabled, value kept | same |
| FET Ratio 4:1 / 8:1 / 12:1 / 20:1 (stepped) | hidden | shown | hidden |
| FET Attack 20-800 µs, FET Release 50-1100 ms | hidden | shown | hidden (no attack/release controls) |
| Compress / Limit | hidden | hidden | shown |
| Model Colour | hidden | shown | shown |
| Range, Mix, Lo/Hi Freq, Width, Character, Link, Stereo Mode | active | active | active |
| Direction | active | greyed, tooltip "only compresses (Down)", value kept | same |
| Detector type, RMS Blend, RMS Time | active (as before) | greyed, value kept | same |
| Source (External) | active | greyed ("detects the band's own input"), value kept | same |
| Channels, Listens To, Follow, Det Low/High | active | active | active |
| Lookahead | active unless Low Latency | greyed ("no lead; still counts toward latency"), value kept | same |
| Adaptive Rel, Freq Rel, Transient | active | greyed, value kept | same |
| Sidechain-not-connected warning | shown when External and nothing connected | not shown (forced main) | not shown |

Every greyed control's tooltip names the model and says the value is kept for Precision; the
Precision tooltip returns when Precision is chosen. Forced values are never written (tested).
A one-line note under the Band/Detector/Timing controls says what the model renames.

Views: the Dynamics view draws a model band's static curve from SPEC §3/§4's feedback law with the
DSP's own constants (`FetCore::kRatios / kThresholdOffsetDb / kKneeDb`, `OptoCore` ratios and knees),
capped by Range, plus Makeup; it is labelled "(STATIC)". The operating point and history use the
existing GR meter (the requested reduction, as for Precision; the UI has no applied-gain telemetry
and none was added). The Sidechain view draws a model band from the main input; a stored External is
labelled "(FET: main input)" / "(Opto: main input)".

Outlined analyzer tabs, keyboard focus: PR 22's own fix (1e86645, a pale ring at the cell edge
outside the cyan selection outline, `TlLookAndFeel::drawSegmentCellBackground`, tested in
`EditorTests.cpp`) replaced this branch's earlier version of the same fix when 1e86645 was merged.

## 5. Tests

New `tests/ModelUiTests.cpp`, 11 cases, all through real bindings: card pick → parameter → panel
(each model); inspector click → parameter → card; host automation; state recall and close/reopen;
user preset save/recall (temporary directory); undo/redo of model changes; ignored controls greyed
with reasons and values unchanged after FET → Opto → Precision; eight bands with mixed models;
panels fit (no overlap, inside the inspector, cells ≥ 24 px) at minimum, default and maximum size at
window scales 100 / 75 / 150 %; editor-open render bit-identical with FET + Opto + Precision bands;
model static curve and routing (the focus-ring case was dropped for PR 22's own test).

| Gate (Linux x64, GCC, Release, `/home/claude/build-int`) | Result |
|---|---|
| build VST3 + CLAP + `tl_tests` | PASS, no warnings in `source/ui` or `tests` |
| `ctest -j3 --output-on-failure` | PASS 323 / 323 |
| `tl_tests "[ui],[undo]"` | PASS 82 cases |
| `tl_tests "[spectrum]"` | PASS 26 cases |
| `tl_tests "[m3a]"` | PASS 25 cases |
| `tl_tests "[.screenshot]"` | PASS 2 cases (37 PR 22 captures + 13 integration captures) |

Round 2 (after merging c50cf7a and PR 22 head 1e86645, Linux x64, GCC 13, Release): `ctest -j4`
PASS 330 / 330 (`evidence/integration_ctest.txt` in the channel folder), legacy fingerprints equal
to 478c7fa, screenshots re-captured from this build. `tests/EditorTests.cpp` from 1e86645 merged as
a union: PR 22's two focus cases and this branch's integration-screenshot case all present.

## 6. Screenshots

`/mnt/project-files/multi-comp/integration/screenshots/` (outside the repo), written by the
`[.screenshot]` case "Integration screenshots" with `TL_INTEGRATION_SCREENSHOT_DIR`: real editor
component snapshots, Linux software renderer, broadband/music fixture of `EditorTests.cpp`,
1360 × 896 at 2x device pixels unless stated. Captions in `screenshots.txt`.

01_precision_selected, 02_fet_classic_selected, 03_opto_leveler_selected,
04_four_bands_mixed_models, 05_eight_bands_mixed_models, 06_spectrum_default_no_callout,
07_spectrum_hover_callout_1s (109.02 Hz after 1000 ms; hidden at 999 ms),
08_dynamics_view_fet_band, 09_sidechain_view, 10_minimum_size (1154 × 820), 11_hidpi_2x,
12a_before_preset_recall, 12b_after_preset_recall.

## 7. Remaining differences from the approved design

- The card pill now has a chevron (it is a real drop-down); otherwise the PR 22 pill.
- FET Classic shows Threshold, not the reference's Input knob; Output is the band Makeup (truthful:
  outside the loop). The side legends show "OUTPUT" / "GAIN" when the full "(Makeup)" text does not
  fit; screen readers and tooltips always carry the full name. At the minimum size the Opto legend
  shortens to "PEAK REDUCTION".
- The model's own controls sit where Precision's do (Ratio place: stepped ratio / mode; Knee place:
  Model Colour); the Opto row has two large controls and leaves space.
- The one-line model note under the secondary row is close to the value text at the minimum size.
- PR 22's remaining differences (`MULTIBAND_UI_MILESTONE.md` §7) are unchanged.
- `docs/dsp/m3-analog/SPEC.md` §6 now notes that on this branch the model controls are on the Band
  tab.

## 8. Not verified

CI for this branch passes at 630b191 (run 47997145739: Linux, Linux ASan/UBSan, Windows, macOS
arm64, with pluginval at strictness 10, clap-validator, auval and the installer smoke tests).
Not verified: any DAW (Cubase included), a real HiDPI display (only 2x component snapshots), screen-reader behaviour, the drop-down popup itself (opened by a real
mouse; tests drive the combo's selection, which is what the popup's result does). Owner visual
acceptance and owner listening are pending.
