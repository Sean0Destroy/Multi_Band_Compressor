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
| W1 spectrum style + hover | worker (Sonnet 5.5) | `source/ui/SpectrumView.*`, `source/ui/PeakHover.*`, `tests/SpectrumHoverTests.cpp`, `tests/SpectrumTests.cpp` | see ledger |
| U2/U3 layout, cards, inspector, header, views, master, integration | orchestrator | all other `source/ui/*`, `CMakeLists.txt`, `tests/EditorTests.cpp`, `tests/CMakeLists.txt` | see ledger |
| U4 evidence | orchestrator, deterministic tools | `docs/ui/evidence/` | see ledger |

## 4. Ledger

(updated at each checkpoint)

## 5. Evidence index

(filled in U4)

## 6. Continuation notes

(filled at checkpoints)
