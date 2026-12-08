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
| macOS, Windows, AU, VST3 in a DAW, Cubase | NOT RUN (no such host here) |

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
- Known cosmetic limit: at the minimum width the Stereo Mode / Direction captions touch.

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
