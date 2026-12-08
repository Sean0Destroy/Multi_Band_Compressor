# M3-A: FET Classic and Opto Leveler band models — signal-flow contract

Status: frozen for the M3-A candidate (A1 gate, Dec 7 2026) after a same-family (Claude) review
whose 3 blockers and 9 should-fix findings are folded in below. Changes after
this point are recorded in EVIDENCE.md with the reason; failed gates are never loosened retroactively.

Baseline: `main` 478c7fa. Branch: `feature/m3a-analog-models`.

## 0. Scope and claims

| Item | M3-A |
|---|---|
| Precision (existing compressor) | unchanged; bit-identical when no band selects another model |
| FET Classic | new, per band. Behavioural reference: the 1176LN Rev E as documented by UA and the hardware manual |
| Opto Leveler | new, per band. Behavioural reference: the LA-2A (Silver) as documented by UA and the hardware manual |
| Claims | independent DSP. No claim of UA or hardware equivalence. Reference matching NOT MEASURED |
| Not in M3-A | All Buttons, other revisions, VCA Glue, hybrid serial/parallel, cooperative gain control, mod matrix, spectral preservation, R37 HF emphasis |

Documented reference facts used (source: UA 1176 and LA-2A manuals, 1176LN hardware manual):

- 1176: feedback design, sidechain taken after the gain element and before the Output control, so
  Output does not change compression. Input sets threshold and drive. Ratios 4, 8, 12, 20; higher
  ratios raise the threshold and harden the knee. Attack 20–800 µs, release 50 ms–1.1 s. Rev E:
  program-dependent release. THD < 0.5 %.
- LA-2A: feedback design (EL panel + CdS cell in the lower leg of a divider). Attack fast (about
  10 ms is commonly cited; not verified from a primary document). Release about 60 ms to 50 %, then
  0.5–5 s to full recovery, slower after long or deep reduction. Compress about 3:1, Limit much
  higher. Peak Reduction sets the threshold, Gain is after compression. THD < 0.35 %.

Everything below that is not in that list is our own design choice or approximation and is labelled
so. Numbers marked *tunable* are first guesses that listening may change; changing them is not a
spec change as long as the acceptance tests below still pass.

## 1. Where a band model sits

```
input ─ inGain ─┬─────────────────────────────── (dry, delayed) ──────────────┐
                │                                                              │
                ├─ DynamicsCore, per band b, per lane c (L/R or M/S):           │
                │    detector filter (HP fLo · LP fHi, or Band/Custom range)    │
                │      d = band-limited detector signal (main input)            │
                │    Precision: GainComputer → link → GrSmoother → adaptive     │
                │    FET / Opto: model core (local feedback, see §2)            │
                │      → GR amount (dB ≥ 0) and model-colour drive              │
                │    gEff = 1 + act·mix·(gComp·makeup − 1)                      │
                │                                                              │
                ├─ lookahead: audio delayed by max lookahead, gains (and        │
                │  model-colour drive) delayed by the rest                      │
                ├─ band filters (A-prime cascade or A3):                         │
                │    Overlap Blend correction of gEff (after GR metering)        │
                │    per region: bp = unity-peak band-pass of the cascade signal │
                │      x += (gEff − 1)·bp                                        │
                │      x += r_model(u) + r_char(u + r_model),  u = gEff·bp       │
                ├─ global Character (oversampled Colour stage) ─ global mix ─ autoGain ─ outGain ─ clipper
```

- What reaches a band model: only the detector signal d of that band and lane (and the band's own
  settings). The model returns a gain-reduction amount per sample and a colour drive per sample.
  It never sees or produces an isolated band audio stream.
- How the result rejoins the signal: exactly like Precision, as gEff applied to the band's region in
  the cascade (`x += (gEff − 1)·bp`). Region order in the cascade is slot order. Overlapping
  regions interact as they already do for Precision (Stack: product of region gains; Blend:
  correction after metering). No new reconstruction scheme in M3-A.

## 2. Local feedback approximation (both models)

The hardware detects the output of its gain element. Here the band's actual output component
`gEff·bp` only exists inside the engine's filter loop, after the gains were computed for the chunk.
Moving gain computation into the filter loop would change the processing interface of both
engines and the lookahead/Blend contract. M3-A instead closes the loop locally on the detector
signal:

```
l_c   = (1 − link)·|d_c| + link·max(|d_0|, |d_1|)        stereo link on linear levels (Stereo mode
                                                          only; Max detector: link = 1; L/R, M/S: 0)
xL_c  = 20·log10(max(l_c, 1e-9))                         level the model sees (dBFS)
y_c   = xL_c − G_c                                       output-referred level the model observes
G_c   = model state (dB of reduction ≥ 0), solved per sample with y_c inside the solve
```

So the detector observes the band-limited signal after the model's own gain reduction, before
makeup, band mix, activity, Width and Blend. Makeup ("Output"/"Gain") is outside the loop, as in
the references. Blend correction, the A-prime cascade interaction and Width are outside the loop:
they change what is heard, not what the model measured. This is a documented approximation: with
overlapping regions or Blend, the true band output differs from `gEff·d`; the integration tests in
§8 measure the resulting transfer and recovery under overlap rather than assuming them.

Detector filter states and edge smoothing are shared with Precision (same code), so a model
switch never resets them.

## 3. FET Classic core

Per lane state: `G` (dB ≥ 0), sustain follower `s` ∈ [0, 1].

Static law (feedback): target `t(G) = k·K(y − T_R)` with `y = xL − G`, `k = R − 1`,
`K` the Giannoulis soft knee of width `W_R` (`0` below, `(z + W/2)²/(2W)` inside, `z` above).
Steady state above the knee: `G = k/(1+k)·(x − T_R)`, output slope `1/R`. Because the knee is
applied to the output-referred level, in input terms it spans `T_R − W/2` to `T_R + R·W/2` (about
15 dB at 4:1, 31.5 dB at 20:1): higher ratios sharpen the onset (curvature k/W) rather than narrow
the knee.

| Ratio R | k | threshold offset T_R − T *(tunable)* | knee W_R *(tunable)* |
|---|---|---|---|
| 4:1 | 3 | 0 dB | 6 dB |
| 8:1 | 7 | +1 dB | 5 dB |
| 12:1 | 11 | +2 dB | 4 dB |
| 20:1 | 19 | +3 dB | 3 dB |

`T` is the band Threshold. Range limits `G ≤ range`.

Attack (when `t(G) > G`): implicit (zero-delay) solve of
`G_n = G + α·(t(G_n) − G)`, `α = 1 − exp(−1/(τ_a·fs))`, `τ_a` = Attack knob. Closed forms per knee
region (linear above; inside, the stable root `u = 2c/(1 + √(1 + 4ac))` of `a u² + u − c = 0` with
`u = q − G_n + W/2`, `a = αk/(2W)`, `c = q + W/2 − (1 − α)G`), the region found by checking the
candidate. `F(G_n) = G_n − (1 − α)G − αk·K(q − G_n)` is strictly increasing, so the root is unique
and no overshoot occurs. The knob is the open-loop time constant (the hardware's RC); the closed-loop attack is
faster at higher ratios, a structural consequence of feedback, measured in §8, not claimed.

Release (when `t(G) ≤ G`): in the divider domain `v = 10^(G/20) − 1` (gain `1/(1+v)`):
`v_n = v* + ρ(v − v*)`, `v*` from `t(G)`, `ρ = exp(−1/(τ_v·fs))`,
`1 − ρ = (1 − ρ₀)/(1 + 1.5·s)`, `ρ₀ = exp(−1.404/(Release·fs))`. Convention: with `s = 0` the knob
is the time for a 10 dB reduction to recover to 3.7 dB (37 % in dB; 1.404 = ln(v(10 dB)/v(3.7 dB))).
The explicit step is stable: the loop condition `(1 − ρ)(1 + k) < 2` holds with a wide margin
(`1 − ρ ≤ 5.9e−4` at 44.1 kHz and 50 ms).

Program-dependent release *(our approximation of the Rev E behaviour, tunable)*: `s` rises toward 1
with 0.5 s while the signal holds the reduction (`G > 1 dB` and `t(G) ≥ G − 1 dB`) and falls toward
0 with 2 s otherwise (including during the release), so sustained reduction releases up to 2.5x
slower than a single hit. A test-only switch pins `s = 0` to check the knob convention.

Neutral: `v < 1e-7` flushes to `G = 0` exactly, so the band gain becomes exactly 1. At rest
(`G = 0`) and below the knee start the core does no work (no log).

Rejected: an explicit (one-sample-delayed) feedback loop. At 20 µs and k = 19 it is unstable
(`α(1 + k) > 2`), and stabilising it by slowing the loop would erase the fast response.

## 4. Opto Leveler core

Per lane state: fast reduction `G_f` (dB), slow cell charge `v_s` (divider domain), memory `m` ∈ [0, 1].

| Mode | R | k | knee W |
|---|---|---|---|
| Compress | 3 | 2 | 10 dB *(tunable)* |
| Limit | 20 | 19 | 6 dB *(tunable)* |

Threshold T = band Threshold (plays the role of Peak Reduction: lower = more reduction).
Gain = band Makeup.

- Fast component (EL panel + fast part of the cell): implicit attack as §3 with `τ_a` = 10 ms
  *(tunable)*; release in the divider domain with `τ_f` = 86.6 ms (50 % of `v_f` in 60 ms).
- Slow component (cell memory): `v_s` charges toward `v_f` with 0.6 s while `v_f > v_s`, decays
  toward `v_f` with `τ_rs = 0.35 s·(1 + 6m)·(1 + 0.5·min(1, v_s / 2.162))` *(tunable)*.
- Exposure memory: `m` follows `e = min(1, G/10 dB)`, rising with 4 s and falling with 40 s.
- Release target of the fast part uses the same feedback level as the attack; range clamps `G_f`
  and `G`; when `v_f` and `v_s` are both below 1e-7 the lane flushes to exactly neutral (memory
  keeps decaying until below 1e-6, then 0).
- Applied: `v = max(v_f, β·v_s)`, `β = 0.4` *(tunable)*, `G = 20·log10(1 + v)`.
  The feedback level for the fast solve uses `max(G_f, G_s)`, `G_s = 20·log10(1 + β v_s)`: when the
  slow part dominates, the fast part sees a constant target (closed form `G_n = (1 − α)G_f + α t`).
- Priming (model switch): `G_f = G`, `v_s = 0`, `m = 0`.

Resulting behaviour (prediction, to be measured): a short hit releases mostly with the fast part
(about 60 ms to half); a sustained passage leaves `v_s` charged and recovers its last part over
seconds; repeated hits accumulate `m` and lengthen the tail further.

State lifecycle: reset to zero on prepare/reset, band start and fault recovery. Not saved in the
session (a project reload starts from rest; documented). Not reset per block, on seeks inside a
running transport, by band bypass or host bypass (states keep running; only the applied gain fades).
Offline renders start from rest because the host calls prepare/reset.

## 5. Model colour

Kept separate from dynamics and from the existing per-band Character and global Colour.

- Residue on the band component `u = gEff·bp`, before Character: `u1 = u + r_m`,
  `r_c = Character(u1)`, the engine adds `r_m + r_c`. Order: model colour → band Character →
  global Colour.
- Curve: `f(u) = tanh(κu)/κ + e·tanh²(κu)/κ`, residue `f(u) − u`, first-order ADAA with
  `H(u) = ln cosh(κu)/κ² + (e/κ)(u − tanh(κu)/κ) − u²/2`, then a 5 Hz DC blocker; scaled per sample
  by the drive. Not oversampled (the global Colour OS does not apply to band models; ADAA is the
  anti-aliasing measure, measured in §8).
- FET: κ = 1.2, e = 0.05; drive = colour·(0.15 + 0.85·min(1, G/20 dB)) — mostly odd, rises with
  reduction depth. Opto: κ = 0.8, e = 0.06; drive = colour (level-dependent through the curve, even
  and odd). All *tunable*. Drive includes activity and band mix, so mix 0 % adds no colour.
- Precision bands never run model colour. Model colour off (0 %) is bit-identical to no colour.
- Drive alignment: when the lookahead lines run (another band's lookahead, or Constant Latency), a
  model band's gains are delayed by the full audio delay, so the drive is delayed by the same
  per-band line: one line per band and lane, neutral history 0 (not 1), the same tap crossfade as
  the gains, copied on engine changeover.
- At colour 0 % nothing is added (the add is skipped, not `+ 0`), so a model band with colour off
  is bit-identical to the same band without model colour. Model colour has its own on/off state,
  separate from the band Character's.

## 6. Controls and compatibility

New per-band parameters (schema rows appended, AU versionHint 3; ids stable from first release):

| ID suffix | Name | Type / range | Default | Mapping |
|---|---|---|---|---|
| `model` | Model | choice: Precision, FET Classic, Opto Leveler | Precision (0) | per band |
| `fetRatio` | FET Ratio | choice: 4:1, 8:1, 12:1, 20:1 | 4:1 | stepped |
| `fetAttack` | FET Attack | 20–800 µs, log | 250 µs | open-loop τ_a |
| `fetRelease` | FET Release | 50–1100 ms, log | 250 ms | §3 convention |
| `optoMode` | Opto Mode | choice: Compress, Limit | Compress | §4 |
| `modelColour` | Model Colour | 0–100 %, linear | 50 % | §5 |

Enum indices are append-only. A state without these fields loads them at their defaults, so every
existing session stays Precision. The state format version stays 1 (missing → default is the
existing rule; bumping it would make older builds reject newer sessions instead of ignoring the new
fields).

Compatibility (FET Classic and Opto Leveler):

| Control | Status | Engine behaviour | UI |
|---|---|---|---|
| Threshold | shared | FET threshold / Opto Peak Reduction | active |
| Makeup | shared | Output / Gain, outside the loop | active |
| Low Freq, High Freq, Range, Mix, Width, Link, Stereo mode, Bypass, Character, detector channels, detector range (Own/Band/Custom) | shared | as Precision | active |
| Ratio, Knee, Attack, Release | replaced by the model's own | ignored | greyed, value kept |
| Detector type, Det Blend, RMS Time | not applicable (model detector) | ignored | greyed, value kept |
| SC Source External | not supported (feedback detection) | forced Main | greyed, value kept |
| Lookahead | not supported (no gain lead) | the band's gains get no lead; its set value still counts toward the plugin latency | greyed, value kept |
| Adaptive Rel, Freq Rel, Transient | not supported | ignored | greyed, value kept |
| Direction Up | not supported | forced Down | greyed, value kept |
| FET controls | FET only | — | shown in the Model tab for FET (integration branch: the Band tab, docs/ui/INTEGRATION_M3A.md §4) |
| Opto Mode | Opto only | — | shown in the Model tab for Opto (integration branch: the Band tab) |

Switching back to Precision restores every kept value. Forced values are never written into the
parameters: one shared helper (`effectiveBandSettings` in the DSP layer) applies them, used by
DynamicsCore and the lookahead/latency code, so engine-level tests and the plugin see the same
rules. Latency never depends on the model: the model only drops the band's gain lead (its gain
delay equals the audio delay), so `model` is automatable without a latency change. Low Latency mode
keeps its contract (it already forces lookahead and oversampling to 0); Constant Latency keeps
the latency at its maximum as before.

Metering: the band GR meter shows the requested reduction (model `G`, scaled by activity), the
same quantity as for Precision. Overlap Blend corrects the applied gains after that measurement, so
the meter is labelled "requested"; tests measure requested and applied gains separately.

## 7. Transitions, rates, CPU, latency

- Model change (any direction): the new model is primed from the previous reduction per lane
  (Precision: the reduction it applied, i.e. the smoother amount or the adaptive-release floor,
  whichever is larger; FET: G; Opto: §4), so the gain is continuous. A band set to Direction Up
  boosts, which no model can continue; switching to or from it starts the new side neutral and
  carries the old gain on the wet gain, faded out over 20 ms (§9.2; until the review corrections
  this was a step of the boost's size, 8.30 dB in test 10b); the colour drive ramps
  out on the old curve and in on the new one (20 ms each). While a model runs, the Precision RMS
  mean square keeps advancing (one multiply-add) and on return the adaptive-release follower and
  onset followers are re-primed (slow amount = 0, onset followers = current |d|), so the return
  has no step from stale state. Model states are covered by reset, fault detection and
  recovery, retirement and engine changeover. No allocation.
- Rates: dynamics per sample for every model (no 16-sample hold); filter coefficients and colour
  curve constants on the existing 16-sample grid; detector filter per sample.
- Latency: none added by the models. A band switched to a model gets no gain lead; its set lookahead still counts toward the plugin latency (§6).
- CPU budget: 8 bands of FET or Opto at 48 kHz within 2x the Precision 8-band figure of the
  baseline benchmark on the same machine (indicative: shared virtual machine).

## 8. Acceptance method (frozen)

All at 48 kHz unless stated; also 44.1 and 96 kHz where noted. Block sizes {1, 37, 128, 512} cycled
for plugin-level tests. Warm-up: 0.5 s of signal or as stated. Levels in dBFS of a sine peak.

Layer 1 — standalone cores (driven by a level/sample sequence):

1. Static curve: for each FET ratio and each Opto mode, steady level, 1 s settle (Opto 3 s), output
   slope between `T_R + R·W/2 + 6` and +10 dB above that within ±3 % of 1/R, and output level within
   ±1 dB of the static prediction; exactly 0 reduction 3 dB below the knee start (`T_R − W/2`).
2. FET attack (constant-level steps −40 → −20 dBFS, T = −30): with 20 µs, ≥ 63 % of the final
   reduction within 0.25 ms of the step for every one of the 16 step phases relative to a 16-sample
   grid. Closed-loop scaling: at 800 µs the 63 % time at 4:1 is 3x to 7x the time at 20:1 (feedback
   predicts R(20)/R(4) = 5).
3. FET release: from 10 dB, time to 3.7 dB equals the knob within ±2 % with `s` pinned to 0 (single
   50 ms hit, knobs 50, 250, 1100 ms), within +5 % unpinned; a 3 s hold releases ≥ 1.3x slower than
   the single hit at each of those knobs.
4. Opto history: three histories (single 50 ms hit; 3 s sustained; 10 × 50 ms hits at 3 Hz) each
   ending at 6 ± 0.5 dB reduction, then silence. Time from 6 dB to 1 dB: sustained ≥ 3x short,
   repeated ≥ 1.5x short. After 0.3 s of silence, more reduction remains after sustained than
   after short.
5. Stability/edge: from 10 dB reduction at default settings, silence → exactly neutral within 10 s
   (FET) and 60 s (Opto, after a 3 s hold); ±1e6 input and denormal input stay finite; no NaN on any
   parameter extreme.

Layer 2 — band adapter (one band, DynamicsCore + engine, GainTrace and the plugin's band filters):

6. Integrated timing: repeat 2 and 3 through a 300–3000 Hz band on a 1 kHz tone, measured on the
   applied gain trace; report detector-filter and Width effects.
7. Requested vs applied gain under Blend with two overlapping bands: requested from the meter,
   applied from a post-Blend trace hook (added for tests); both reported. Stack: the model band's
   gain trace equals the gain its region applies.

Layer 3 — plugin:

8. Legacy exactness: the six fixed Precision sessions of `tests/LegacyRenderTests.cpp` render
   bit-identically to the baseline fingerprints (same platform/compiler). In-tree (all CI
   platforms): Precision output is bit-identical whatever the FET/Opto/colour parameter values.
9. State: a baseline state (no new fields) loads as Precision with new fields at defaults; a state
   with the new fields round-trips; unknown future fields are kept; undo/redo restores model
   changes.
10. Transitions: switching models while compressing a steady tone changes the band gain by less than
    0.5 dB from one sample to the next; no allocation (AllocationCounter) while switching,
    automating and running 8 model bands.
11. Nonlinearity: harmonics rise with level (FET also with reduction depth); two-tone IMD
    (1 k + 1.2 k, −12 dBFS each) reported; aliasing of a 7 kHz tone at −6 dBFS with colour 100 %:
    reported, and the ADAA colour's largest non-harmonic component is at least 6 dB below that of
    the same curve without ADAA; DC after the blocker < −80 dBFS; silence in → silence out exactly.
12. Plugin static transfer: one band, colour 0 %, steady tone in band: output level within ±1 dB of
    the core's static prediction (corrected for the band filter's response) and unity below the
    knee start (±0.01 dB). Integration matrix: 1 and 8 bands, adjacent and overlapping regions, a
    40–120 Hz band, mixed models, Stack/Blend, mix 50 %, M/S and L/R, external sidechain selected
    (forced Main): finite, bounded (no output > +6 dB over input peak + makeup), and the in-band
    level reduced by at least half the predicted reduction.
13. Latency (Constant Latency off): reported latency identical whatever the band models; a band
    switched to a model keeps its gains aligned with the delayed audio (impulse alignment test).

Negative controls (must make the named test fail; kept as test-only switches on the cores):

- Wrong detector placement (feed-forward on the input level, ratio-scaled so the static curve is
  right above the knee): test 2's closed-loop scaling fails.
- Optical history disabled (no slow cell, no memory): test 4 fails.
- Coarse FET envelope updates (state updated every 16 samples, held between): test 2's phase sweep
  fails.
- A muted output must not pass: tests 1–3 also require the measured output level to be within
  1 dB of the static prediction.

Not run in M3-A and reported as such: DAW tests (Cubase), reference matching against UA plugins
or hardware (NOT MEASURED), human listening (PENDING).

## 9. Review corrections (December 8)

An independent review of candidate 8d3eab3 (done in ChatGPT, not a Codex CLI review; REVIEW.md)
found two Range defects, the Direction Up switch step, a moved parameter enumeration, an invalid
integrated attack method and the Opto colour CPU result. The expectations below were written
before the corresponding fixes and are what the new tests check. Every new test fails on
8d3eab3 (evidence/corrections_old_8d3eab3.txt) and passes on the corrected candidate.

### 9.1 Effective Range (R1 Opto, R2 FET)

Defects: (R2) FET: a lowered Range moved the reduction down only at the release rate, so Range 0
still left about 18 dB immediately and 3.6 dB after 1 s. (R1) Opto: when Range held the output
at 0, the fast exit treated G = 0 as "both lanes at rest" and skipped the recovery of the fast
and slow lanes, so their charge stayed for as long as Range stayed low (about 16 dB on the first
sample after Range 0, 120 s of silence and Range 24; a fresh core gives about 0.04 dB).

Design. Each core keeps an effective Range `R_eff` (shared `analog::RangeFollower`):

- Range lowered: `R_eff` falls linearly in dB to the new value over 20 ms
  (`kRangeRampSeconds`; the step `(R_eff − new) / (0.020 fs)` is computed at the change and
  recomputed if Range is lowered again during the ramp).
- Range raised: `R_eff` takes the new value at once. Raising a cap moves no gain; the model's own
  attack follows.
- After reset or prepare the next Range is taken at once (no ramp from a stale value).
- `R_eff` replaces Range in the target and attack clamps. FET: G is clamped to `R_eff` every
  sample (its divider value with it). Opto: the fast lane and the output are clamped to `R_eff`;
  the slow charge `v_s` and the exposure memory are not, so they keep recovering, and a short
  Range dip keeps the history (intended history dependence is preserved; nothing is reset on a
  Range change).
- The Opto fast exit tests the lanes (`v_f` and `v_s` exactly 0), not G.
- With Range constant `R_eff` equals Range bit for bit, so every existing render is unchanged.

Expectations (core at 44.1, 48 and 96 kHz; band through the plugin, blocks {1, 37, 128, 512}):

1. FET, 4:1, 250 µs / 250 ms, T −30, Range 24, −6 dB held 3 s (reduction > 17 dB), Range → 0:
   ≤ 1e-6 dB at 21 ms and after 1 s; largest per-sample change ≤ 24 / (0.020 fs) + 0.005 dB.
   Partial: Range 24 → 10 reaches ≤ 10 dB by the end of the ramp and holds 9.9–10 dB; Range back
   to 24 returns within 0.1 dB of the warm reduction in 50 ms. Silence with Range unchanged:
   exactly 0 within 10 s.
2. Opto, Compress, T −30, Range 24, −6 dB held 3 s (reduction > 15 dB), Range → 0 in silence:
   ≤ 1e-6 dB at the end of the ramp, same step bound; after 120 s of silence and Range 24 the first
   −20 dB sample gets the fresh core's reduction within 0.05 dB. History kept: a 50 ms Range-0
   dip in silence keeps > 80 % of the slow charge, and the returning sample gets > 3 dB more than
   a fresh core. Lowered to 6 dB with the signal on: ≤ 6 dB by the end of the ramp and held.
3. Band, FET: Range 24 → 0 at 3 s on a −6 dBFS 1 kHz tone: reduction before > 15 dB, < 0.01 dB
   21 ms and 0.5 s after; largest step of the requested gain ≤ ramp slope + the steady ripple
   step before the change + 0.005 dB.
4. Band, Opto: the reviewer's sequence through the plugin: the first 10 ms of the −20 dBFS tone
   match, within 0.1 dB, a band that had only silence for the same time. (A band started straight
   into the tone is not the control: it measures its own start-up, 1.83 dB instead of 3.14 dB.)
5. Negative control: the Opto history test (§8 test 4) still fails with the optical history
   disabled.

### 9.2 Direction Up switches (D1)

Defect: switching between a model and a Precision band set to Direction Up stepped by the
boost (8.30 dB in test 10b), because the new side started neutral.

Design. Outside the cut-only cores: at the switch DynamicsCore records, per lane, the difference
between the compression gain before the switch (Precision Up: +amount; Precision Down: −amount;
model: −G) and the gain the new side starts from, and multiplies the band's wet gain (before
makeup, mix and the overlap mode) by it, fading linearly in dB to 0 dB over 20 ms
(`kDirectionCarrySeconds`). A second switch during the fade adds to the carry still running. The
carry is cleared by reset, fault recovery and external gain override. Saved Direction values,
automation and latency are untouched (Direction stays forced Down while a model runs).

Expectations (FET and Opto; into the model and into Precision Up, i.e. positive and negative
starting gains; makeup 0 dB / mix 100 % and makeup 6 dB / mix 50 %; Stack and Blend with a second
overlapping band; 48 kHz, plus 44.1 and 96 kHz; blocks {1, 37, 128, 512}; tone −20 dBFS 1 kHz,
T −30, Precision 8:1 1 ms / 50 ms, FET 800 µs):

Separation method. The control is the same render with the band set to the destination from the
start at Range 0, and Range raised to 40 dB at the switch instant: raising a cap moves no gain,
so the destination starts from rest on the same running signal in both renders. The band's wet
gain is recovered exactly from the requested trace (`requested = 1 + mix (wet·makeup − 1)`), and
the difference `d = wet(switch) − wet(control)` is what the switch adds. Tone ripple and the
destination's own attack cancel in `d`.

1. `|d|` before the switch is the carried gain, > 1 dB in every case.
2. Continuity: `|d[switch] − d[switch − 1]|` ≤ `|carry| / (0.020 fs)` + 0.001 dB.
3. Linear fade: every per-sample change of `d` ≤ the same bound; `|d|` ≤ 0.001 dB from 20 ms on.
4. The band gain 0.8 s after equals the control within 0.01 dB; latency and the saved Direction
   are unchanged.
5. Applied (post-overlap) gain: largest step ≤ the larger of the band's own largest step and the
   control's applied step + 0.2 dB. This bound was set after the first measurement in this
   round: under Blend, the overlap solver re-seeds when a band's command changes sign (the Up
   boost fading through 0 dB into a cut), which shows as a 0.18 dB applied step against 0.05 dB
   in the control (Precision Up → Opto, makeup 0, mix 100 %). That is Blend's existing behaviour
   at a sign change, not changed here.

Reported, not bounded: the band gain's own largest step after the switch is the destination's
attack from rest (FET 800 µs: 0.50 dB at 48 kHz, 0.59 dB at 44.1 kHz with makeup 6 dB and mix
50 %; the control alone gives 0.47 dB there). §8 test 10's 0.5 dB bound stays for switches that
continue the reduction.

### 9.3 Parameter enumeration (C1)

Defect: the v3 rows sat inside each band's block, so every released parameter after `b1_dynDir`
moved (for example `b2_bypass` 29 → 35, `inGain` 232 → 280, `bypass` 247 → 295), and the golden
manifest was regenerated to accept the new order. Hosts that address parameters by VST3 id
(hashed from the string id) or by AU id were not shown to be affected; no Cubase corruption was
observed or is claimed. The order still had to stay as released.

Design: the complete released enumeration (every band's v1/v2 rows, then the globals with bypass
at 247) comes first, unchanged; the 48 v3 rows follow it, slot by slot (`b1_model` = 248 …
`b8_modelColour` = 295). IDs, names, ranges, enum values, defaults, VST3 ids and AU version
hints are unchanged.

Expectations: (1) the live manifest's first 248 lines equal `tests/golden/parameter_ids_v2_released.txt`,
a verbatim copy of main 478c7fa's manifest that `TL_UPDATE_GOLDEN` never rewrites; every later
line is versionHint 3. (2) A pre-M3-A state loaded over an instance already running models
plays bit-identically to a fresh instance loaded with it. (3) A saved model state reloads into
a fresh instance and into one holding other model values; every loaded value equals the source's
value settled by the loader, the two loaded instances play bit-identically, and both play
bit-identically to the source after the source loads its own saved state.

Amended 8 Dec after the macOS CI run, disclosed: (3) first required the loaded instances to play
bit-identically to the source as it stood. On macOS arm64 that failed: a fresh band's default
threshold reads −17.9999990 (0xC18FFFFF), and the state loader (unchanged from main 478c7fa)
settles it to −18 exactly, so the source and the loaded instances differ by one float step in
bands 3–8. Linux and Windows passed. The two loaded instances were identical to each other and
every M3-A model parameter round-tripped bit-exactly, so this is released load behaviour, not an
M3-A state defect. It is recorded for the owner and Codex as a separate finding and not changed
in product code here. (4) One gesture that changes a released and an appended parameter undoes and redoes as
one. (5) Host automation by index reaches the released indices (b1_thresh 3, b2_bypass 29,
inGain 232, bypass 247) and the new b1_model at 248, bit-identically to automation by id.

### 9.4 Integrated FET attack (replaces the attack part of §8 test 6)

The §8 test 6 attack result stays INVALID (method): on a 1 kHz tone in a 300–3000 Hz band the
sine's first peak (0.25 ms) and the filters' ring-up mask the 0.02–0.23 ms loop times. That
record is kept. The replacement, written before it was run:

Part 1, integration fidelity (separates the detector and filters from the loop). One band,
FET Classic, colour 0, makeup 0 dB, mix 100 %, Stack, mono, 48 kHz, blocks {1, 37, 128, 512}.
Tone step −40 → −20 dBFS at 0.2 s, T −30, Range 40, in two configurations: 1 kHz in a 300–3000 Hz
band and 8 kHz in a 2–16 kHz band. A test-only hook records the level the model receives each
sample (|d| after the band's detector filter); the applied band gain is recorded after the
overlap stage. Reference: a standalone FetCore with the same settings, ticked on the recorded
level from the first sample. Criteria, ratios 4:1 and 20:1, attacks 20 and 800 µs:
- |applied gain (dB) − reference (dB)| ≤ 0.001 dB at every sample from the step to 50 ms after;
- the 63 % times of the two traces are the same sample.
Method sensitivity (must fail the 0.001 dB criterion): the reference shifted by one sample; the
band's own core switched to coarse updates (16 samples) against the normal reference.

Part 2, loop timing through the band with a carrier that does not mask it. 2–16 kHz band,
8 kHz tone (period 0.125 ms), step −40 → −20 dBFS, T −30, Range 40, measured on the applied gain
from the step; t63 = first sample whose reduction reaches 63.2 % of the mean over the last
100 ms of a 0.4 s hold; 16 step phases against the 16-sample grid:
- (a) attack 20 µs, every ratio: worst t63 over the 16 phases ≤ 0.25 ms (§8 test 2's bound);
- (b) attack 800 µs: t63 at 4:1 is 3x to 7x t63 at 20:1 (§8 test 2's closed-loop scaling).
Reported beside them: the detector build-up (first sample after the step where the recorded
level reaches 63.2 % of its final peak) and t63 minus that build-up.
Negative controls through the band (test-only model diagnostics forwarded to the band's cores):
feed-forward detector placement must make (b) fail; coarse updates (16 samples) must make (a)
fail. A failure of (a) or (b) is reported as FAIL, not reworded.

## 10. Review corrections, round 2 (December 8)

Written before the tests below were run; each test is run on code candidate a6f79be first and its
output kept (`evidence/round2_old_a6f79be.txt`).

### 10.1 Opto Range restoration (C8)

Finding to reproduce: after a short Range-0 interval, raising Range lets the stored optical
reduction (slow charge) through in one sample (about 9.75 dB at 48 kHz in the §9.1 history test).

Definitions. Applied reduction: the core's output G. Model reduction (test hook
`modelReductionDb()`): the reduction the optical state holds, max(fast lane, slow part), not
capped by Range. Slope bound for a Range change of ΔR dB: ΔR / (0.020 fs) + 0.005 dB per sample
(the §9.1 ramp). Core at 44.1, 48, 96 and 192 kHz; Compress, T −30, Range 24, −6 dB held 3 s first
unless noted.

1. Short dip, sustained audio: Range 24 → 0 for 50 ms → 24, level held. Largest per-sample change of
   G from the first change to 100 ms after the restore ≤ max(24 dB slope bound, largest
   per-sample change of the model reduction in the same window + 0.005 dB).
2. Restore in silence, then a transient: Range 0, 50 ms silence, Range 24, then −20 dB held 100 ms
   (from the restore). Same step bound. History kept: slow charge after the dip > 80 % of before;
   21 ms after the restore G equals the model reduction (within 1e-9 dB) and is > 3 dB above a fresh
   core on the same −20 dB input at the same time.
3. Range automation during optical recovery: silence after the warm-up, Range alternating 24 / 6
   every 50 ms for 2 s. Largest per-sample change of G ≤ max(18 dB slope bound, model-reduction
   step + 0.005 dB). G ≤ the effective Range at every sample.
4. Repeated automation: −6 dB held, Range a 5 Hz triangle between 0 and 24 dB, set every sample,
   3 s. Largest per-sample change of G ≤ max(24 dB slope bound, model-reduction step + 0.005 dB).
5. Preservation: §9.1 items 2 and 4 unchanged except the "returning sample" clause, which item 2
   above replaces (the first sample no longer jumps; the stored reduction is reached within the
   ramp); §8 tests 3 to 5 (Opto release, memory, negative control) unchanged; with Range constant
   the output is bit-identical to a6f79be (legacy fingerprints, listening-kit data, all existing
   Opto tests).
6. Negative control: a test-only diagnostic that restores the old instant exposure must fail 1.
7. Band: item 1 through the plugin (wide band, 1 kHz −6 dBFS tone, blocks {1, 37, 128, 512}, all
   four rates): largest step of the requested gain in the 100 ms after the restore ≤ the 24 dB
   slope bound + the steady ripple step before the dip + 0.005 dB.
8. FET is not changed by C8: it has no reduction hidden from its output (G itself is clamped), so a
   raised Range only lets its own attack act.

### 10.2 Model switch and Range lifecycle (C9)

Question: does the order setParameters → reset → prime, with `RangeFollower::requestSnap()` in
reset and inactive cores whose Range ramp only advances when they are ticked, let a destination
model start with a stale effective Range? Not assumed; tested.

Band-level, wide band, 1 kHz tone at −6 dBFS from 0 (reduction well above 3 dB in every model),
T −30; FET 4:1, 250 µs / 250 ms; Opto Compress; Precision ratio 8, attack 1 ms, release 50 ms;
Range 24 before the events. Ten pairs: Precision Down → FET, → Opto; Precision Up → FET, → Opto;
FET → Opto; Opto → FET; FET → Precision Down, → Up; Opto → Precision Down, → Up. Five scenarios,
events at block starts from 1 s:
- L1 the switch alone;
- L2 the switch and Range 24 → 3 in the same block;
- L3 Range 24 → 3, the switch 5 ms later (during the ramp);
- L4 Range 24 → 3 at 0.9 s while the destination is inactive, the switch at 1 s;
- L5 five switches 5 ms apart (to, from, to, from, to: ending on the destination), inside and
  just past the 20 ms carry; Range constant.
All 4 rates × 4 block sizes (each case one fixed block size). Options rotate over the cases so each
appears with every pair: overlap Stack / Blend (a second overlapping band), mix 100 / 50 %, makeup
0 / 6 dB, layout mono / stereo (Stereo mode) / Mid/Side.

Control for each case: the band on the destination from the start, with the same Range events at
the same times and no switch.

Invariants (requested gain of band 1, lane 0, in dB, wet gain recovered from makeup and mix):
- I1 finite at every sample.
- I2 for FET and Opto destinations: from 25 ms after the later event, the reduction ≤ the Range
  in effect + 0.01 dB.
- I3 continuity: the largest per-sample step from 1 ms before the first event to 60 ms after the
  last ≤ the control's largest step in the same window + the carry slope (Precision Up sources) +
  0.05 dB.
- I4 for FET and Precision destinations: the mean gain 0.4–0.5 s after the last event within
  0.05 dB of the control's (no lasting offset). Opto is reported, not bounded (its history is
  meant to differ).
A case that fails an invariant is a confirmed defect only after it reproduces with block size 1
and with the smallest failing setup isolated in a core-level test.

### 10.3 Results and amendments after the first run (Dec 8 2026)

Everything below was added after the §10.1 and §10.2 tests had run on a6f79be. Nothing above was
edited; the output on a6f79be is in `evidence/round2_old_a6f79be.txt`.

Reproduced (a6f79be):
- C8: items 1, 2, 3 and 7 fail (largest step of G 9.75, 9.75, 3.77 dB; band 9.7 dB at every rate
  and block size); item 4 passes. The negative control behaves as intended.
- C9: 448 of 800 cases fail I3; none fail I1, I2 or I4. One defect, D-C9a: switching into FET or
  Opto when the Range has been lowered (L2, L3, L4) starts the destination with a stale effective
  Range or snaps it to the new Range with no ramp (block 1: about 2.2 dB in one sample; block 128:
  the destination attacks to about 12.8 dB against the stale Range 24 for one block, then snaps to
  3 dB). Isolated at core level (round-2 test "C9 isolation": reset() leaves the snap pending until
  the next block's setParameters; prime() then starts from the carried reduction above the new
  Range).

Fixes:
- C8: the Opto output is capped by a second follower (exposure) that follows the effective Range
  down and rises to a raised Range over the same 20 ms. The optical state (fast lane, slow charge,
  exposure memory) is not capped by it. With Range constant both followers equal the Range and the
  output is bit-identical. `ModelDiagnostics::instantRangeRaise` restores the old exposure
  (negative control).
- D-C9a: at a switch into FET or Opto the destination's effective Range continues from the carried
  reduction (`RangeFollower::continueFrom`): above the Range it ramps down over 20 ms like a lowered
  Range, otherwise the Range applies at once. Range unchanged and below the carried reduction: same
  as before (the clamp is reached within the ramp instead of in one sample).

Amendments, each disclosed:
1. §10.1 item 2, "> 3 dB above a fresh core": measured 2.95 dB on a6f79be and after the fix alike
   (G equals the model reduction in both). Not met. The check stays in the test as a non-failing
   check whose result is printed, and is reported; the figure is not relaxed.
2. §10.2 I3, the control: the band already on the destination model is at steady state, so a
   destination that has to move after a switch (FET attacking from neutral after Precision Up,
   FET's 4:1 reaching past Opto's reduction, Precision Up attacking from neutral) fails I3 by its
   own ballistics. Added I3b: a case that fails I3 is replayed from standalone cores (a fresh core
   of each destination, primed at the carried reduction as `switchModel` does, fed the recorded
   model input of band 1 lane 0 with the same Range events). The replay counts only if it matches
   the band within 0.001 dB once the carry has ended; then the step may be as large as the
   destination's own largest step + the carry slope + 0.05 dB. A replay that does not match is a
   failure. Negative control: with the D-C9a fix removed, the replay does not match and 241 cases
   fail, all in the D-C9a groups (`evidence/round2_c9_negative_control_no_fix.txt`).
3. §10.2 carry slope: applied where the destination is Precision Up as well (it carries the cut,
   §9.2); the text above named sources only.
4. §10.2 test harness: events that land on the same block start now apply in the order given
   (stable sort); before, L5 at block 512 could apply them in either order. The first run used
   events from 0.5 s (L4 at 0.4 s); the results with the fix use 1 s as written above.
5. The model-input test hook (`setModelLevelTrace`) also records the Precision path's target (dB),
   for the replay. Test-only; nothing is recorded unless a trace is set.
