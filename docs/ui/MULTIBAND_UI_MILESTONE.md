# UI milestone — approved Multiband layout (U0–U4)

Single working record for this milestone: task ledger, visual contract, control map, hover
contract, evidence index and continuation notes. Workflow: Tone Legion Engineering Orchestration
Protocol (see `CLAUDE.md`).

## 0. Baseline (U0)

| Item | Value |
|---|---|
| Repository | `Sean0Destroy/Multi_Band_Compressor` |
| Working branch | `claude/happy-hamilton-sjg1nb` (session branch; owner gate is a draft PR) |
| Base | `main` = `478c7fa4178600b5acb1cd1883bf2e6b66dbdb1a` (working tree clean at start) |
| Concurrent work | `feature/linear-phase` (`7251bbd`, PR #11, unmerged). No analog-model branch exists on the remote (checked with `git ls-remote`, 2026-12-07). Other remote branches are already merged into `main`. |
| Instructions | No root `AGENTS.md` / `CLAUDE.md` before this milestone; pointers added here. |
| Protocol read | central `ENGINEERING_ORCHESTRATION_PROTOCOL.md` @ `5ef0d69013e4e69e11e2d5fc58aab70946f7ddff` (= `main` head); Channel-Strip `AGENTS.md`/`CLAUDE.md` @ `dsp/phase0-authenticity` = `7a74c773bf159610a81d33a40152244a8e66e371`; doc 110 §1 @ `7a74c77` |
| References | `01-approved-default.png` (layout, idle state), `02-hover-style-only.png` (callout style only); 1544 × 1018, kept outside the repo |
| Toolchain | JUCE (submodule `654bdbc`), C++20, CMake + Ninja, GCC (Linux container) |

Carried over from MissionZero: the orchestration workflow only (bounded subtasks, read usage
before continuing, owner-run Codex review, same-family label). Not carried over: its DSP gates,
budgets, "no Bypass button" rule or any product restriction.

### Known gaps at baseline (truthful availability)

| Mock-up element | State on `main` | Decision for this milestone |
|---|---|---|
| Precision / FET Classic / Opto Leveler | Only one per-band compressor exists (no model parameter). Global *Clean / Warm FET* is colour, not a compressor. | Selector shown; **Precision** lit; FET Classic and Opto Leveler disabled, tooltip "Not built yet". Cards show a read-only PRECISION tag (no fake drop-down). Prerequisite: a per-band `model` choice parameter + DSP (separate milestone). |
| FET Input / Output / stepped 4:1–20:1 ratio | No FET contract | Not shown. Precision keeps Threshold, Ratio (continuous), Attack, Release, Makeup. |
| Spectrum / Dynamics / Sidechain tabs | Not present on `main`; `DynamicsView` and `RoutingView` existed before `0fd6d5d` and were removed in the console rework | Restore both from `0fd6d5d^` (real data: transfer curve + GR history; detector routing incl. external sidechain), restyled. |
| Linear phase | Not on `main` (PR #11) | Nothing suggests it. |
| Sidechain spectrum | No sidechain analyzer tap | Sidechain tab shows detector routing + bus state, not a spectrum. |
| Drum Bus preset / 4 bands / meter values | Illustrative | Not added; real state drives everything. |

## 1. Visual contract (U1)

Proportions from the reference, at the 100 % logical size (default 1360 × 900; resizable; the
existing 75–150 % scale steps remain).

```
header 74  [brand]        [<  preset name (centred)  >] [Save]   [A][B] [Low Latency] [100%] [Bypass]
body       ┌ display panel: [Spectrum|Dynamics|Sidechain] tabs + status ─────┐ ┌ master 280 ┐
           │ plot (takes extra height)                                        │ │ meters      │
           ├ band row ~128: 8 compact slots (used, by frequency; then  +  )  ┤ │ M S I TP    │
           ├ inspector (~360): title · Band|Detector|Timing · Solo Listen    ┤ │ In Mix Out  │
           │ [ivory GR needle] [Precision|FET Classic|Opto Leveler]          │ │ Overlap/Auto│
           │                   [ 4 large primary knobs ] [Knee/Makeup]       │ │ Colour+OS   │
           │                   ─ secondary row ─────────────────────────     │ │ Clip/Ceiling│
           └──────────────────────────────────────────────────────────────────┘ └────────────┘
```

Palette, fonts, knobs and materials stay the Soft Glass tokens in `source/ui/Theme.h`; additions
are named tokens (spectrum violet, ivory meter face, amber selection) — no new theme.

### Control map (every mock-up control → implementation)

| Region | Control | Binding |
|---|---|---|
| Header | preset < name > Save, A/B, Low Latency, scale, Bypass | unchanged actions / `lowLatency`, `bypass`; name drawn **centred** with ellipsis |
| Display tabs | Spectrum / Dynamics / Sidechain | `action_view_*` (view state only, not saved) |
| Band card | chip, name, range, GR ladder, PRECISION tag, Byp, × | `select`, GR meter, `bandN_bypass`, `action_removeBand_N` |
| Empty slot | + | `action_addBand` |
| Inspector Band tab, primary | Threshold, Ratio, Attack, Release (large); Knee, Makeup | `bandN_thresh/ratio/attack/release/knee/makeup` |
| Inspector Band tab, secondary | Lo Freq, Hi Freq, Width, Range, Mix, Character, Link, Stereo, Direction | `bandN_fLo/fHi/width/range/mix/character/link/stereoMode/dynDir` |
| Inspector Detector / Timing | unchanged controls (Timing note updated) | unchanged IDs |
| Needle | selected band GR, dB, sqrt scale 0–20 dB, τ = 0.12 s | `NeedleMeter` (existing), ivory face |
| Master | meters, M/S/I/TP, In/Mix/Out, Overlap, Auto Gain, Colour + Drive + Colour OS, Clip + view + Ceiling + Clip OS, SC, Reset | unchanged IDs |

## 2. Peak-hover contract (W1)

States IDLE → PENDING → VISIBLE → (RESET → IDLE). Monotonic ms clock, injectable for tests.
Reveal on the first UI update with `elapsed >= 1000 ms` (999 ms shows nothing). Anchor jitter
6 logical px (distance from the anchor, not accumulated). Peak = local maximum of the displayed
output trace (the teal one) within ±24 px of the pointer, prominence ≥ 6 dB over its
neighbourhood, above the −90 dBFS floor; target kept while the re-found peak stays within
±1/6 octave (hysteresis). Reset on: leaving the plot, movement > 6 px from the anchor, a
different peak, mouse down/drag, any band hit-test under the pointer, view-tab change,
resize/scale, editor close, invalid or silent data. One callout: compact Hz text, short leader,
hollow diamond; kept inside the plot, flipped near edges, never over band handles; not a
component (no input capture). Frequency: parabolic interpolation on the dB of the three bins
around the local maximum, `fs * bin / N`, clamped to Nyquist and 20 kHz.

## 3. Ownership and assignments

| Task | Role / model | Files owned | Status |
|---|---|---|---|
| U0/U1 audit + contract | orchestrator (Opus 5.5) | this file, `AGENTS.md`, `CLAUDE.md` | done |
| W1 spectrum style + hover | worker (Sonnet 5.5) | `source/ui/SpectrumView.*`, `source/ui/PeakHover.*`, `tests/SpectrumHoverTests.cpp`, `tests/SpectrumTests.cpp` | done, `58bf8e0`, merged `ee65982` |
| U2/U3 layout, cards, inspector, header, views, master, integration | orchestrator | all other `source/ui/*`, `CMakeLists.txt`, `tests/EditorTests.cpp`, `tests/CMakeLists.txt` | see ledger |
| U4 evidence | orchestrator, deterministic tools | `docs/ui/evidence/` | see ledger |

## 4. Ledger

| Stage | Commit | Result |
|---|---|---|
| U0/U1 audit, contract, pointers | `cb106e2` | done |
| U2 cards, inspector + ivory meter, view tabs (restored `DynamicsView` / `RoutingView` from `0fd6d5d^`), preset centring | `b08f049` (WIP checkpoint, pushed on request of the stop hook; did not build alone) | done |
| W1 spectrum styling + `PeakHover` | `58bf8e0` (worker branch `claude/ui-w1-spectrum-hover`) | done; 136k worker tokens against a 120k allowance (reported overrun) |
| U3 merge + integration fixes | `ee65982`, `86554da` | done |
| U4 gates, evidence, review packet | see §5 | see final report |

Decisions taken in U3:
- **Peak hover inside a band body:** the contract said any band hit resets. Read literally, that
  blocks every peak inside a band (most of the plot), which contradicts reference 02. Changed to:
  handles (dot, Range arrow, edges) block; the body does not (`SpectrumView::bandBodyBlocksPeakHover = false`, tested).
- **Needle direction:** 0 dB at the left, 20 dB at the right, as the reference (it was the reverse). Same √ spacing and 0.12 s ballistics.
- **Selection colour:** the selected card is amber (`theme::selection`), as the reference; the active compressor model cell too.

### Differences from the visual reference (deliberate)

| Reference | Implementation | Why |
|---|---|---|
| Card model drop-downs (OPTO / FET / PRECISION) | read-only PRECISION tag | only one per-band compressor exists |
| FET Classic lit, Input / Output knobs, 4:1–20:1 ratio buttons | Precision lit; Threshold, Ratio (continuous), Attack, Release; Knee and Makeup in the side block | FET contract not implemented; no relabelling |
| Range / Mix / Character / Stereo / Link row | Lo Freq, Hi Freq, Width, Range, Mix, Character, Link, Stereo Mode, Direction | every existing control kept reachable |
| Auto Gain OFF/ON segment, Colour drop-down, Ceiling drop-down | existing toggle, Clean/Warm FET switch with Colour OS, Ceiling knob with Clip OS | preserved controls and IDs (no state change) |
| Byp / × not shown on cards | kept on every card | band bypass and removal must stay reachable |
| Sidechain tab as a spectrum | detector-routing view | no sidechain analyzer tap exists |
| "Drum Bus", meter values, spectrum shape | real state and signal | illustrative values in the mock-up |

## 5. Evidence index

Screenshots are component snapshots rendered on Linux by `TL_SCREENSHOT_DIR=… build/tests/tl_tests "[.screenshot]"`
(software renderer, 2× pixel scale), not DAW captures. Selected files are in `docs/ui/evidence/`:

| File | Shows |
|---|---|
| `approved_default.png` | 1360 × 896 (reference aspect), 4 bands, band 2 selected, idle: no peak call-out |
| `approved_hover_visible.png` | the same after a 1000 ms dwell near the 235 Hz test tone: one call-out |
| `approved_view_dynamics.png`, `approved_view_sidechain.png` | the other two display views |
| `editor_8_bands_min_size.png` | all eight bands at the minimum window size |
| `approved_scale_125_hidpi.png` | 125 % window scale at 2× device pixels |

### Gates (Linux x64, GCC, Release, this container)

| Gate | Result |
|---|---|
| `cmake --build build --target ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP tl_tests` | PASS, no new warnings in project files |
| `ctest --test-dir build --output-on-failure` | PASS 275 / 275 (baseline CI on `478c7fa`: green on all four jobs, run 45530782016) |
| `tl_tests "[ui],[undo]"` | PASS 60 cases (12 new hover cases, view, model, preset-centring cases) |
| `tl_tests "[.screenshot]"` | PASS, 24 PNGs |
| Audio bit-identity with the editor open (existing test) | PASS (part of ctest) |
| Local runs: Linux only. macOS / Windows / AU: see §8 for CI (validator tools, not DAW). VST3 in a DAW, Cubase | NOT RUN, pending |

### Paint cost (`tl_tests "[.perf]"`, software renderer, median of 40 paints, 8 bands, two runs each)

| | baseline `478c7fa` | this branch |
|---|---|---|
| spectrum repaint, 1× | 4.9–5.7 ms | 5.1–5.4 ms |
| spectrum repaint, 2× | 7.5–7.6 ms | 8.5–9.0 ms |
| whole editor, 1× | 16.7–18.4 ms | 16.7–22.7 ms |
| whole editor, 2× | 41.5–45.3 ms | 47.0–47.7 ms (default window is larger: 1360 × 880 vs 1320 × 862) |

The 30 Hz path is the spectrum repaint: +1.2 ms per frame at 2× from the violet input fill, the amber
region and the texture (drawn as rectangles; a stroked-path version cost +3.5 ms and was replaced).
The audio thread is untouched (no DSP or processor change).

Test signal for the approved shots: white noise (0.08) plus sines at 235 Hz, 1.6 kHz and 6.4 kHz
through the real processor at 48 kHz.

## 6. Continuation notes

- Next owner actions: visual review of `docs/ui/evidence/`, Cubase / macOS / Windows host checks,
  owner-run Codex review (packet in the PR description), merge decision.
- Integration prerequisites still open: a per-band compressor `model` parameter with FET Classic and
  Opto Leveler DSP (then enable the switch cells and turn the card tag into a bound choice); a
  sidechain analyzer tap if a sidechain spectrum is wanted.
- The Stereo Mode / Direction caption collision was fixed in the UI finishing pass (§8).

## 7. Visualizer correction (V0–V2, owner correction of PR #22)

Base: `862e14c` (verified as the remote head before starting). Visual acceptance stays with the
owner; nothing below claims the approved appearance until the owner has seen the captures.

### V0 — mismatch list (reference 01 vs compiled `approved_default.png`, analyzer cropped to the same width)

| # | Area | Reference | Compiled at `862e14c` | Cause in code |
|---|---|---|---|---|
| M1 | Framing | plot is the only dark rectangle, ~10 px under the tabs, axis labels on the module surface | a second rounded well (border, top shadow) inside the display module, 28 px empty band above the plot, 4 px side margins | `SpectrumView::paint` `drawWell` over the whole view; `kTopInset` 28; editor `viewArea` |
| M2 | Plot background | deep navy (~`#0f1d30`) | `#12233a` gradient, lighter | `drawWell` colours |
| M3 | Trace shape | continuous | staircase plateaus below ~250 Hz; tones drawn as flat-topped boxes with vertical walls | `fillTrace`: 1/6-octave box average; where the window holds 0–2 bins `averageLevelDb` falls back to one bin, and a box window takes a tone in and out abruptly (display mapping only, not the FFT) |
| M4 | Output fill | fine teal edge, translucent teal fill fading to the floor, faint texture | slate fill, hairline every 3 px to the floor reads as a fence | `drawSpectrum` alphas / texture alpha |
| M5 | Input trace | subdued violet line, faint fill | violet fill + 0.5-alpha line competes with the output | `drawSpectrum` input branch |
| M6 | Band curves | each band a clear thin line in its colour; only the selected band tinted | unselected bands as faint shaded areas (0.11) with 0.3-alpha lines; faint vertical edge guides on every band | `drawBands` |
| M7 | 0 dB line | plain faint grid line | dashed border-coloured line across the plot | `drawGrid` |
| M8 | Handles | ~18 px, bold number, dark rim; selected has an amber ring | 14 px, 10 px mono number | `drawHandles`, `dotRadius` |
| M9 | Axis text | ~11–12 px, readable | 9 px mono, `textLow` | `drawGrid` |
| M10 | Band identity | band 4 cyan on handle, curve and card | slot 4 green | `theme::slotColour` |
| M11 | Analyzer tabs | selected tab outlined, dark fill | selected tab filled cyan (shared `Segment` style, also used by Band/Detector/Timing, which the reference shows filled) | not changed in this correction (shared control; noted) |

Draw order (spectra → selected region → bands → response → handles → call-out) already matches the
reference and is kept.

Hover findings confirmed in code:
- H1 `PeakHover::update` keeps `targetPeak` from the dwell start, so a peak that moves within the
  1/6-octave hysteresis keeps its old frequency and marker.
- H2 `SpectrumView::findPeakNear` takes the loudest qualifying peak within ±24 px, so a louder
  neighbour steals the target from the one under the pointer.
- H3 `SpectrumView::layoutCallout` has a second pass that accepts a placement overlapping a handle,
  and a last-resort slide that ignores handles.

Signal content: the project has no recording of its own. Visual evidence uses a deterministic,
seeded broadband/musical fixture defined in `tests/EditorTests.cpp` (documented with the captures);
the three-tone fixture is kept for frequency and timing checks only.

### V-task packets

| Task | Owner | Files | Allowance | Stop when |
|---|---|---|---|---|
| V0 | orchestrator | this section | — | mismatch list recorded (done) |
| V1a hover logic | worker | `source/ui/PeakHover.*`, hover part of `source/ui/SpectrumView.{h,cpp}` (`findPeakNear`, `updatePeakHover`, `layoutCallout`, `drawPeakCallout`), `tests/SpectrumHoverTests.cpp` | 70k tokens | H1–H3 fixed, regressions fail the old code, `[spectrum]` tests pass |
| V1b rendering | worker | drawing part of `source/ui/SpectrumView.cpp`, `source/ui/Theme.{h,cpp}` (slot 4/5, plot tokens), display layout lines in `source/ui/PluginEditor.cpp`, screenshot/perf cases in `tests/EditorTests.cpp` | 90k tokens | M1–M10 addressed, captures written, `[ui]` tests pass |
| V2 review + gates | bounded reviewer (read-only) + orchestrator (single build) | review notes; evidence; this file; PR body | reviewer 40k tokens | full gates run, evidence and handoff ready |

### V1 — results

| Task | Owner (actual) | Commit | Observed resource use |
|---|---|---|---|
| V0 mismatch list | orchestrator | `ddf35a2` | not observable for the orchestrator |
| V1a hover logic | worker (Sonnet 5.5) + orchestrator fixes | `06cc9c2` | worker 113k tokens against a 70k allowance (overrun, reported by the harness); orchestrator not observable |
| V1b rendering | orchestrator (changed from a worker: V1a's overrun, and the visual work needed the reference comparison already held) | `9955ceb` | not observable |
| V2 review | bounded reviewer (Sonnet 5.5, read-only, 40k allowance) | findings fixed in the V2 commit | reviewer 94.5k tokens against a 40k allowance (overrun, reported by the harness) |

Orchestrator fixes on top of the V1a worker:
- The worker's crowded-layout test also passed on `862e14c`, so it is a guard, not a regression. Added
  "handles beside the peak force the old fallback; no overlap now": a handle level with the peak on
  each side makes all four old placements collide. It FAILS on `862e14c` (call-out on a handle,
  verified in a worktree build) and passes now (clean suppression).
- Identity preference limited to the jitter radius: after a meaningful move the nearest peak is
  picked afresh (test extended; fails without the condition, verified by a temporary revert).

V1b decisions:
- Trace smoothing: the 1/6-octave box average became a tapered (biweight) power average, window
  +-11.5 % of frequency (about the same noise bandwidth), never narrower than +-1.5 bins. The analyzer
  bins and the FFT are unchanged; a flat spectrum reads its true level. This removes the plateaus and
  the box-shaped tones; peaks keep their position, and the hover frequency still comes from the bins.
- The band read-out moved from a strip above the plot into the plot's top headroom (+18..+12 dB) on a
  backing; the call-out treats that strip as an obstacle while the read-out is up.
- Slot 4 is cyan and slot 5 green (swapped), so eight colours stay distinct; colours follow the slot,
  so reordering keeps identity.

### Evidence (V1/V2)

Real component snapshots, Linux, software renderer, 1360 x 896 at 2x, `TL_SCREENSHOT_DIR=… build/tests/tl_tests "[.screenshot]"`.

| File | Signal | Shows |
|---|---|---|
| `analyzer_compare_reference_vs_compiled.png` | reference 01; music fixture; tone fixture | analyzer crops at the same width (labelled) |
| `music_default.png` | broadband/music fixture | default state, no call-out |
| `music_hover_visible.png`, `music_hover_readout.txt` | same | after 1000 ms dwell: one read-out, kick/bass region; the pointer stepped from 40 Hz until the first qualifying peak. Historical value at V1b (`9955ceb`, 30 chunks = 1.28 s rendered): 51.70 Hz. Current value since F1 (`40cdcfe`): 52.51 Hz, after 34 chunks = 69632 samples = 1.451 s (F1 renders 4 more chunks after the resized captures); see §9 |
| `hover_compare_reference_vs_compiled.png` | reference 02; music fixture | call-out style only |
| `tone_hover_999ms_spectrum_only.png`, `tone_hover_1000ms_spectrum_only.png`, `tone_hover_readout.txt` | three-tone fixture | 999 ms hidden, 1000 ms visible, read-out 235.03 Hz for the 235 Hz tone |
| `approved_default.png`, `approved_hover_visible.png`, views, `editor_8_bands_min_size.png`, `approved_scale_125_hidpi.png` | three-tone fixture | refreshed with the corrected analyzer |

Broadband/music fixture (defined in `tests/EditorTests.cpp`, "Editor screenshots"): synthetic and
deterministic (the project owns no recording): pink noise (Kellet filter, `juce::Random` seed 1234)
+ kick every 500 ms (110 -> 48 Hz) + A1 bass saw (24 harmonics) + A3/C#4/E4 pad + hats every 125 ms,
48 kHz, mono duplicated to stereo, through the real processor in 2048-sample chunks (1.28 s before
`music_default`; 1.451 s before the hover read-out since F1, see §9); four bands
(20-120, 120-400, 400-1800, 2000-6000 Hz) at -30 dB threshold, other parameters default; band 2
selected; captured after the last editor refresh (input and output analyzer taps).

Remaining visual differences from reference 01 (for the owner's acceptance):
- Analyzer tabs: the selected tab is filled cyan (shared `Segment` style); the reference outlines it.
- The output edge has no soft glow (the reference's edge glows faintly); the response curve glow is similar.
- Unselected band curves show their full reach across neighbouring bands; the reference's fade out sooner.
- The module surface is lighter than the reference's (global theme, outside this correction).
- Trace shapes follow the signal: the music fixture is smoother above 2 kHz than the illustration
  (pink noise through the 1/6-octave-wide display average); input above output where the processor
  compresses. Nothing is shaped to imitate the concept.
- Still tracked, not addressed here: Stereo Mode / Direction captions touch at minimum width.

### Paint cost (same `[.perf]` case and fixture in both builds: 8 bands, white noise, software renderer, 40 paints, median)

Base = `862e14c` built in a separate worktree; new = this branch. Snapshot paint measurements only,
not DAW frame rates.

| Measure | base `862e14c` | new | |
|---|---|---|---|
| callgrind instructions, whole `[.perf]` case | 25.38 G | 24.33 G | -4.1 % |
| callgrind, `SpectrumView::paint` inclusive | 11.65 G | 10.61 G | -8.9 % |
| callgrind, `drawSpectrum` + `fillTrace` | 3.24 G | 2.39 G | |
| wall clock, spectrum repaint 1x (3 interleaved runs) | 5.3-5.6 ms | 4.8-7.6 ms | noisy host |
| wall clock, spectrum repaint 2x | 8.2-12.6 ms | 8.9-9.3 ms | noisy host |

A gradient fill per texture hairline measured 2.46 G instructions against 0.42 G for solid
rectangles (callgrind), so the texture stays solid `fillRect` (two segments). Wall-clock timing on this
shared 4-core host varies by +-1.5 ms between runs; the instruction counts are the deterministic comparison.

### V2 — review and gates

Same model family, no Codex review. The reviewer read the diff `862e14c..HEAD` and found no bugs:
- Fixed: the crowded-layout guard could pass with zero overlap checks; it now requires at least one
  shown call-out (15 in the run).
- Fixed: two mangled comments.
- Fixed: removed the hover's redundant full-view repaint request on every update while a call-out
  was visible; the hover now requests a repaint of the old and new call-out area only, and only when
  the call-out changed. (The analyzer's own 30 Hz refresh repaint is unchanged.)
- Noted, not changed: the display trace is a wide average at high frequencies, so a pure tone there
  reads below its bin level and the 6 dB prominence test runs on that smoothed trace. This was already
  true of the former box average; the read-out frequency comes from the bins.
- Noted: slot 4 (cyan) and slot 6 (light blue) are distinct values with similar hue; the slot number
  is always shown with the colour.

| Gate (Linux x64, GCC, Release, this container) | Result |
|---|---|
| `cmake --build build --target ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP tl_tests` | PASS, no warnings in project files |
| `ctest --test-dir build --output-on-failure` | PASS 283 / 283 (was 275; includes the editor-open audio bit-identity, state and preset tests) |
| `build/tests/tl_tests "[ui],[undo]"` | PASS 68 cases |
| `build/tests/tl_tests "[spectrum]"` | PASS 24 cases |
| `TL_SCREENSHOT_DIR=… build/tests/tl_tests "[.screenshot]"` | PASS, 29 PNGs |
| Local runs | Linux x64 only (this container). macOS / Windows results are from CI, see §8 |
| Any DAW (Cubase included) | NOT RUN, pending |

Visual acceptance: pending the owner. Nothing here claims the approved appearance is implemented.

## 8. UI finishing pass (F1) and corrected validation record

Base `a79e97d`. One short task, implemented directly by the orchestrator (no delegation); file
ownership: `source/ui/{BandInspector.cpp, Controls.{h,cpp}, PluginEditor.cpp, SpectrumView.{h,cpp}, Theme.{h,cpp}}`,
`tests/{EditorTests,SpectrumHoverTests}.cpp`, `docs/ui/`. Resource use: not observable for the orchestrator
(unknown). No enforceable token cap exists in this environment; allowances in earlier sections were
targets, not limits.

| Item | Change | Check |
|---|---|---|
| Stereo Mode / Direction captions | `BandInspector::layoutRow`: two adjacent drop-downs get at least a 16 px gap (counted when the row is squeezed). The old gap was 4 px at the minimum AND the default size. | New test "Inspector: Stereo Mode and Direction captions stay apart at every size" (gap >= 12, both inside the inspector, captions drawn whole); fails on `a79e97d` (4 >= 12). Captures `music_editor_min_size.png`, `music_editor_default_size.png`. |
| Texture | near segment 22 % of the plot height at alpha 0.055 (was 35 %, 0.09); far segment alpha 0.014 (was 0.035) | captures |
| Analyzer surface | `theme::analyzerSurface` (`#0d2438`) for the display module only (`drawModule` / `moduleGradient` take a base colour; the default stays `surface`) | pixels ~`#0c2234`–`#182a3f` (reference ~`#072840`) |
| Analyzer tabs | `Segment::setOutlinedSelection` sets a `style::outlined` cell property: lit cell = cyan outline on a dark tint, cyan text. Only the view tabs use it; every other switch keeps the filled pill. | captures |
| Read-out avoidance | `drawReadout`'s layout moved into `bandReadoutLayout`, used by drawing, by the call-out collision (the real backing, not a conservative strip) and by `getBandReadoutBounds()` | New test "the call-out avoids a visible band read-out": real `mouseMove` onto the band body; the read-out-free placement is shown to cover the read-out; with it the call-out is clear (or suppressed). Fails with the collision removed. Captures `readout_avoid_*`. |
| Smoothing calibration | `fillDisplayTraceForTesting` calls the production `fillTrace` | New test "Spectrum display trace: constant bin levels read constant, through the minimum-window boundary": unit impulse -> flat bins through the real analyzer at 44.1/48/96 kHz; every column within 0.01 dB, >= 10 columns each side of the +-1.5-bin boundary. Fails if the minimum window is removed (low columns read 60 dB low). |

Spectrum, band-response geometry and the 1000 ms hover are unchanged.
`SpectrumView::paint` instructions (callgrind, same `[.perf]` case): 10.62 G (`a79e97d`: 10.61 G;
`862e14c`: 11.65 G). These are snapshot paint instruction counts on Linux only; they are not DAW CPU
load or frame rate.

### Validation record (corrected)

| Where | What ran | Result |
|---|---|---|
| Local, Linux x64 (this container, GCC Release) | VST3 + CLAP + `tl_tests` build; `ctest` 286; `[ui],[undo]` 71 cases; `[spectrum]` 26 cases; `[.screenshot]` | PASS at `40cdcfe` |
| GitHub Actions run 47958086588, for head `a79e97d` | tested the generated merge commit `3b357dc` (`a79e97d` merged into `main` `478c7fa`), not the branch head itself | all four jobs success (job breakdown below) |
| CI for head `40cdcfe` | run 47982061532, generated merge commit `9a62330` (`40cdcfe` merged into `478c7fa`) | all four jobs success (see §9) |

CI jobs (`.github/workflows/ci.yml`), two kinds:

- **Platform build/validator jobs** (`build` matrix): `linux-x64` (ubuntu-24.04), `macos-arm64`
  (macos-15), `windows-x64` (windows-2022). Each: configure, build all targets, `ctest`, pluginval VST3
  strictness 10, clap-validator CLAP, auval AU (macOS only); beta packaging steps on macOS/Windows.
- **Sanitizer test job** (`sanitizers`): `linux-x64-asan-ubsan` (ubuntu-24.04): configure, build the
  tests, run them under ASan + UBSan. It builds no plugin bundles and runs no plugin validators.
| Cubase / any DAW | — | NOT RUN, pending |
| Owner visual acceptance | — | pending |

CI evidence is validator-tool evidence (the workflow says so itself), not DAW compatibility.

## 9. Focus correction (F2) and evidence-record corrections

Base `40cdcfe`. Independent review of `a79e97d..40cdcfe` accepted the layout changes and the three
tests and found one styling issue. Implemented directly by the orchestrator (no delegation); file
ownership: `source/ui/Controls.{h,cpp}`, `tests/EditorTests.cpp`, `docs/ui/`. Resource use: not
observable (unknown); no enforceable token cap exists in this environment.

| Item | Change | Check |
|---|---|---|
| Focus on outlined analyzer tabs | The segment-cell background moved unchanged into `TlLookAndFeel::drawSegmentCellBackground` (called by `drawButtonBackground` with `hasKeyboardFocus (false)`). Before: a focused, selected outlined tab drew a dark 1.0 px stroke over its cyan 1.2 px outline. Now an outlined cell keeps its outline and shows focus as a separate pale (`theme::textHi`) 1.0 px ring at the cell's own edge, outside the pill with a dark gap. Unselected outlined tabs get the same ring. Filled switches keep the old treatment (dark stroke on the lit pill, accent stroke on an unlit one). | New test "Analyzer tabs: keyboard focus adds its own ring and keeps the selected cyan outline" (`[ui][editor][focus]`): the real view tabs are outlined and focusable, oversampling is not; the selected outline pixels are identical with and without focus; the ring is pale and separated by a darker gap; filled switches are unchanged. Five checks fail with the old focus drawing. |
| Focus captures | New hidden case "Analyzer tab focus screenshots" (`[.focus-screenshot]`): the compiled editor on an Xvfb desktop, real `grabKeyboardFocus`, asserting `hasKeyboardFocus` | `analyzer_tab_selected_unfocused.png`, `analyzer_tab_selected_focused.png`, `analyzer_tab_unselected_focused.png`, `analyzer_tab_focus_compare.png` (4x crops). Xvfb on Linux, not a DAW window. |
| Music hover record | The screenshot case now counts the samples it renders and writes them into `music_hover_readout.txt` | 52.51 Hz after 69632 samples (1.451 s). The 51.70 Hz / 1.28 s values in §7 are pinned to `9955ceb`. |
| CI wording | §8 separates the three platform build/validator jobs from the sanitizer test job | — |

The committed editor PNGs were not regenerated: this change draws nothing differently without focus,
and a re-run differs only in the needle meter's time-dependent ballistics.

### Validation record (F2)

| Where | What ran | Result |
|---|---|---|
| Local, Linux x64 (this container, GCC Release) | VST3 + CLAP + `tl_tests` build (no warnings); `ctest` 287; `[ui],[undo]` 72 cases; `[spectrum]` 26 cases; `[focus]`; `[.screenshot]` 142 assertions; `[.focus-screenshot]` under `xvfb-run` | PASS |
| CI for `40cdcfe` (previous head) | run 47982061532, generated merge commit `9a62330` (`40cdcfe` merged into `main` `478c7fa`) | success: platform jobs `linux-x64`, `macos-arm64`, `windows-x64` (build, ctest, pluginval, clap-validator, auval on macOS) and sanitizer job `linux-x64-asan-ubsan` (tests under ASan + UBSan) |
| CI for the F2 head | runs on push; tests a new generated merge commit | recorded in the PR description when finished |
| Cubase / any DAW | — | NOT RUN, pending |
| Owner visual acceptance | — | pending |

Review: independent review of `a79e97d..40cdcfe` as reported by the owner; this F2 change has had no
review yet (same model family self-check only, no Codex review).
