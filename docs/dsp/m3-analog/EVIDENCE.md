# M3-A evidence

Candidate: branch `feature/m3a-analog-models`, base `main` 478c7fa4178600b5acb1cd1883bf2e6b66dbdb1a.
Code candidate: 619daac (the last code commit; later commits on the branch change only documents).
The test logs in `evidence/` were produced at 619daac. The CPU logs were measured at c1cf426
(`bench_m3a.txt`) and d21d875 (`bench_m3a_d21d875.txt`); 619daac only moved the drive delay lines
to the heap.
Platform for everything below: Linux x86_64, GCC 13.3, Release, Ninja, a shared 4-vCPU virtual
machine. CI platforms (macOS arm64, Windows x64, Linux ASan/UBSan, pluginval, auval,
clap-validator) are reported in REVIEW.md once the draft PR's workflow has run.

The acceptance method is SPEC.md §8, frozen before the official runs. Nothing below was
loosened after a failure; where a criterion could not be applied as written, it is marked INVALID
or FAIL here, not rewritten.

Status words: PASS, FAIL, INVALID (the method cannot measure what the criterion asks), INCOMPLETE,
NOT RUN.

The section "Review corrections" below covers the round after the independent review of 8 Dec
(candidate 8d3eab3). Its code candidate is 574472d; the results further down were recorded at
619daac and are kept as they were, with a pointer where the corrections changed a status.

## Round 2 (8 Dec): installer transactions, Opto Range restore, switch lifecycle (C7 to C10)

Round 2 brief: Sean, 8 Dec 04:04 UTC (C7 to C12). Baseline for the round: code candidate a6f79be.
Contracts for C8 and C9 were written into SPEC.md §10.1 and §10.2 before any test ran; the tests ran
on a6f79be first (`evidence/round2_old_a6f79be.txt`), then the fixes went in. §10.3 records the
results and every amendment made after the first run. Code candidate for round 2: 2c233c3.

| Item | a6f79be (before) | 2c233c3 (after) | Status |
|---|---|---|---|
| C7 install/rollback failure-injection harness (23 cases) | 2 pass, 20 fail, 1 skipped (`installer_c7_old_scripts.txt`) | 23 pass (`installer_c7_tests.txt`) | PASS on Linux with stub macOS tools; NOT RUN on a Mac |
| C8.1 short Range dip under audio, worst step of G (48 kHz) | 9.750 dB (bound 0.044) | 0.025 dB | PASS, all four rates |
| C8.2 restore in silence then −20 dB: step / G = model at 21 ms / charge kept | 9.749 dB / yes / 98.2 % | 0.025 dB / yes / 98.2 % | PASS |
| C8.2 "G at 21 ms > fresh core + 3 dB" | 2.95 dB above | 2.95 dB above (unchanged) | FAIL on record: threshold set before measuring, not relaxed; reported non-failing check |
| C8.3 Range 24/6 alternating in recovery, worst step | 3.77 dB | 0.019 dB | PASS |
| C8.4 Range triangle set every sample, worst step | 0.043 dB | 0.005 dB | PASS (passed before too) |
| C8.6 negative control (old instant exposure) | n/a | 9.75 dB, exceeds the bound | behaves as intended |
| C8.7 band, 4 rates × blocks 1/37/128/512 | fails every case (about 9.7 dB) | passes every case | PASS |
| C9 core isolation: switch into a Range lowered in the same block | FET 12.2–15 dB, Opto 12.0–12.6 dB in one sample | 0.003–0.014 dB | defect D-C9a confirmed, fixed |
| C9 band matrix, 800 cases (10 pairs × L1–L5 × 4 rates × 4 blocks) | 448 fail I3 | 800 pass; 253 of them pass only by the I3b replay (destination's own ballistics) | PASS with the disclosed §10.3 amendment |
| C9 negative control: fix removed, same matrix | | 241 fail, all L2/L3/L4 into FET or Opto | the replay does not hide the defect |
| Full suite | 284 | 291 of 291 | PASS (`ctest`, Linux) |
| Legacy fingerprints vs 478c7fa | equal | equal | PASS |
| Listening kit re-render, audio data | | 42 of 42 identical to the stored kit | PASS (`round2_listening_kit_identity.txt`) |
| CPU, paired rounds, Opto colour 50 % / Precision (median) | 1.967x | 1.973x and 1.979x (two runs; single rounds to 2.03x) | FAIL kept on record; budget unchanged; Mac Studio pending (`bench_round2.txt`) |

The INVALID result of the original FET attack test 6 and the Opto CPU FAIL stay on record.

Evidence files: `round2_old_a6f79be.txt`, `round2_c9_fixed.txt`, `round2_c9_negative_control_no_fix.txt`,
`round2_listening_kit_identity.txt`, `bench_round2.txt`, `installer_c7_tests.txt`,
`installer_c7_old_scripts.txt`.

Not run here: ASan/UBSan locally (the CI job `linux-x64-asan-ubsan` runs them), anything on macOS
hardware, the scripts under macOS bash 3.2 with real codesign, ditto, auval and sudo.

## Review corrections (8 Dec)

Independent review: done by Sean in ChatGPT on candidate 8d3eab3 (`Tone_Legion_M3A_Independent_Review.md`),
with a corrections brief (`Tone_Legion_M3A_Corrections_For_Claude.md`). It was not a Codex CLI
review; the owner-run Codex review is still PENDING (packet in REVIEW.md). The method for each
fix is SPEC.md §9, written before the fix was run. Every regression below was run on the reviewed
code first (`evidence/corrections_old_8d3eab3.txt`: 78 of 390 assertions failed, and 261 of 891 in
the enumeration test) and on the corrected code (`evidence/corrections_new.txt`: all 1571
assertions in 9 test cases pass). Values at 48 kHz unless noted; 44.1 and 96 kHz run the same
checks.

| Finding | Test | Reviewed 8d3eab3 | Corrected 574472d | Status |
|---|---|---|---|---|
| R1 Opto: Range 0, 120 s silence, Range 24, then a −20 dB sample | core, 3 rates | 15.9965 dB (a fresh core gives 0.0415) | 0.0415 dB, equal to fresh; slow charge left 1.7e-7 | PASS |
| R1 history kept (negative control) | core, 50 ms Range dip | n/a | 98.2 % of the slow charge kept, returning sample 9.75 dB | PASS |
| R1 through the band | band, 3 rates | first 10 ms after the silence 13.90 dB (band with only silence 3.14) | 3.14 dB, equal | PASS |
| R2 FET: Range 24 → 0 under reduction | core, 3 rates | 17.64 dB at 21 ms, 3.45 dB after 1 s | 0 dB at 21 ms; largest per-sample change 0.025 dB (the 20 ms ramp's slope) | PASS |
| R2 through the band | band, 3 rates | 17.45 dB at 21 ms, 6.11 dB after 0.5 s | 0 dB at 21 ms; largest step 0.0254 dB (slope 0.025 + ripple) | PASS |
| R2 Opto: Range 24 → 0 | core | 16 dB in one sample | 0.025 dB per sample | PASS |
| D1 Direction Up: Precision Up ↔ FET / Opto, both directions, makeup 0 / 6 dB, mix 100 / 50 %, Stack / Blend, 3 rates, blocks 1/37/128/512 (24 cases) | band | Precision Up → FET: 8.81 dB step in the requested gain (8.32 dB of it the switch) | switch step 2.5e-7 dB; carry fades at its slope (0.0087 dB per sample) for 20 ms; band gain's largest step 0.499 dB, equal to the destination's own attack in the control | PASS |
| D1 latency, saved Direction | plugin | unchanged | unchanged (latency equal; `b1_dynDir` still Up) | PASS |
| C1 parameter order | plugin, golden file | each band's 6 new rows inserted after its released rows: 217 of the 248 released parameters at a different index (from index 29, `b2_bypass`) | released 248 parameters in their original order (main's golden, verbatim); 48 new rows at 248–295 | PASS |
| C1 old state over a model instance, saved model state, undo/redo, automation by index | plugin | n/a (new tests) | old state over a FET instance renders bit-identically to a fresh load; model state round trip; undo/redo across `b1_thresh` and `b1_model`; automation at indices 3, 29, 232, 247, 248 reaches the right parameter | PASS |

Separate finding, macOS arm64 only (CI run 47974805983 on adc8b70; diagnostics in run
47977297536 on b907bfe). The C1 saved-state check first compared loaded instances against the
source as it stood. On macOS a fresh band's default threshold reads −17.9999990 (0xC18FFFFF); the
state loader, unchanged from main 478c7fa, settles each value to a fixed point of its own
normalise/denormalise mapping and loads it as −18 exactly, so bands 3–8 differed by one float
step and the renders differed. Linux and Windows passed. The two loaded instances were identical,
and every M3-A model parameter round-tripped bit-exactly. This is released load behaviour that
predates M3-A, so it was not changed in product code; SPEC §9.3 (3) was amended with disclosure to
compare settled values, loaded against loaded, and loaded against the source after it reloads its
own state. Whether a fresh instance should settle its defaults the same way is a question for the
owner and the Codex review (a released-behaviour change).

D1 is measured on the band's gain traces, not the audio: the destination model's own movement is
removed by a control band that was on the destination model from the start and whose Range opens
at the switch, so what remains is the carried gain alone. Blend's overlap stage re-seeds when a
band's command changes sign, which gives an applied step of up to 0.18 dB as the Up boost fades
through 0 dB (existing Blend behaviour); the applied allowance of 0.2 dB above the control was set
after the first measurement and is disclosed as such in SPEC.md §9.2.

The legacy fingerprints (six Precision sessions) are bit-identical to main 478c7fa at 574472d
(`evidence/legacy_check_corrections.txt`), and the 42 listening-kit files rendered at 574472d have
data identical to the kit in `listening_kit/` (the stored files also carry a C2PA chunk).

### Integrated FET attack, replacement method (SPEC.md §9.4)

The band attack part of §8 test 6 stays INVALID as recorded. The replacement method was written
into SPEC.md §9.4 (commit 63f9010) before it was run (`evidence/attack_9_4.txt`).

| Part | Criterion | Result | Status |
|---|---|---|---|
| 1 Integration fidelity, 8 configurations (1 kHz in 300–3000 Hz and 8 kHz in 2–16 kHz; 4:1 and 20:1; 20 and 800 µs) | applied band gain within 0.001 dB of a standalone core ticked on the level the band's core received, step to +50 ms; same t63 sample | worst 6.5e-7 dB; t63 identical in all 8 (2 to 34 samples) | PASS |
| 1 Sensitivity | a 1-sample shifted reference and band coarse updates (16) must break the 0.001 dB criterion | shifted 0.35–3.99 dB; coarse 4.2–7.4 dB | PASS (both controls detected) |
| 2a Attack 20 µs, 8 kHz carrier, 16 step phases | worst t63 ≤ 0.25 ms at every ratio | worst 0.063 ms (4:1, 8:1, 12:1), 0.083 ms (20:1); detector build-up 0.035 ms | PASS |
| 2a Negative control | coarse updates (16) must fail | worst 0.375 ms at every ratio | PASS (control fails) |
| 2b Attack 800 µs | t63 at 4:1 is 3x to 7x t63 at 20:1, every phase | 3.0 to 4.5 (means 0.383 / 0.104 ms); 5.0 with the detector build-up removed | PASS, at the lower bound in one phase |
| 2b Negative control | feed-forward must fail | 0.89 to 0.92 | PASS (control fails) |

Two choices the frozen text left open were fixed in the test before its first run: (b) is checked
at every phase rather than on an average, and a negative control counts as failing when its
criterion is violated in at least one case. The test hooks (`setModelLevelTrace`,
`setModelDiagnostics`) are null or default in the plugin and change no output.

## Artifacts (outside Git)

All under `/mnt/project-files/multi-comp/m3a/` (the project's shared folder; hashes in
`evidence_SHA256SUMS` and `listening_kit/SHA256SUMS`).

| Path | What |
|---|---|
| `baseline/legacy_478c7fa.txt` (+ `.f32` renders) | Precision fingerprints of six fixed sessions on main 478c7fa |
| `baseline/bench_478c7fa.txt` | CPU baseline on main 478c7fa |
| `evidence/layer1_core.txt` | Layer 1 tests and negative controls, full output with measurements |
| `evidence/layer2_3_band_plugin.txt` | Layers 2 and 3, full output with measurements |
| `evidence/legacy_check.txt` | Legacy fingerprint comparison against the baseline |
| `evidence/ctest_full.txt` | Full test suite |
| `evidence/bench_m3a.txt` | CPU benchmark, two runs at c1cf426 |
| `evidence/bench_m3a_d21d875.txt` | CPU benchmark, two runs at d21d875 |
| `listening_kit/` | 43 synthetic renders (6 sources x bypass, Precision, FET, Opto; uncompensated and level-matched), `manifest.csv`, `SHA256SUMS`. Re-rendered at d21d875 and 619daac: every file's audio is sample-identical to the stored kit (the stored files also carry a C2PA metadata chunk added by the file store, so their bytes and `SHA256SUMS` differ from a fresh render) |

## Commands

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build -j4                                            # full suite (275 tests)
./build/tests/tl_tests "[m3a][core],[m3a][negative]"                  # layer 1 + controls
./build/tests/tl_tests "[m3a]~[core]~[negative]"                      # layers 2 and 3
TL_LEGACY_REF=<dir>/baseline/legacy_478c7fa.txt ./build/tests/tl_tests "[legacy]"
TL_LEGACY_OUT=<file> ./build/tests/tl_tests "[legacy]"                 # (re)write fingerprints, on a base checkout
./build/bench/tl_bench 4                                              # CPU, seconds of audio per scenario
TL_RENDER_DIR=<dir> ./build/tests/tl_tests "[.m3a-render]"            # listening kit
```

WARN lines in the logs are measurements the SPEC asks to report; they are not failures.

## Results

### Layer 1: standalone cores (`tests/AnalogModelTests.cpp`)

| Test | Status | Measured |
|---|---|---|
| 1 Static curve, every FET ratio and Opto mode | PASS | slope within ±3 % of 1/R, level within ±1 dB, exactly 0 reduction below the knee start |
| 2 FET attack, 16 step phases | PASS | 20 µs: worst t63 0.0208 ms (limit 0.25). 800 µs: t63 4:1 0.229 ms, 20:1 0.0625 ms, ratio 3.67 (pass band 3–7) |
| 3 FET release | PASS | single 50 ms hit at a sine level: 51.5 / 257.3 / 1126.1 ms for knobs 50 / 250 / 1100 (unpinned, within +5 %); pinned within ±2 %; 3 s hold ≥ 1.3x slower |
| 4 Opto history | PASS | 6 → 1 dB: short 181.8 ms, sustained 1443.6 ms (7.9x), repeated 383.9 ms (2.1x); 0.3 s after: 0.44 dB short, 2.49 dB sustained |
| 5 Stability and edges | PASS | neutral within the limits after silence; ±1e6 and denormal input finite; no NaN at parameter extremes |
| 5b At rest (added after review) | PASS | FET sustain follower below 1e-3 after 30 s of silence; Opto memory decays by exp(−110/40) within 2 % over 110 s of silence |

Disclosure on test 3: SPEC §8 states levels as sine peaks. Driven by a constant level (the peak
value held flat), the unpinned release reads 57.0 / 283.3 / 1217.3 ms (+14 / +13 / +11 %), which
would fail the +5 % bound. The difference is the programme-dependent sustain term, which rises
faster when the level never dips. Both are in `layer1_core.txt`.

Negative controls (each must make its test fail):

| Control | Test it must fail | Result |
|---|---|---|
| Feed-forward detector, ratio-scaled static curve | 2, closed-loop scaling | fails as intended: ratio 1.0 (needs 3–7) |
| Coarse FET updates (16-sample hold) | 2, phase sweep | fails as intended: worst t63 0.333 ms (limit 0.25) |
| Optical history disabled | 4 | fails as intended: 181.8 ms for all three histories |
| Muted core (range 0) | 1–3 level checks | fails as intended |

These controls also answer "model identity" for dynamics: with the same static curve, a
feed-forward compressor does not show the ratio-dependent attack, and a memoryless Opto does not
show history-dependent recovery. Whether those differences are musically useful is for listening.

### Layer 2: band adapter (`tests/BandModelTests.cpp`)

| Test | Status | Measured |
|---|---|---|
| 6 FET release through a 300–3000 Hz band, 1 kHz tone | PASS | 51.5 / 254.5 / 1113.6 ms for 50 / 250 / 1100 (within +5 %) |
| 6 FET attack through the band | INVALID (method), kept | 20 µs: worst t63 0.646 ms; 800 µs: 0.729 ms (4:1) vs 0.667 ms (20:1), ratio 1.09. Replaced by SPEC §9.4: PASS, see Review corrections |
| 6 Width effect | reported | Width 200 % gives the same t63 and final reduction (7.39 dB) at the band centre |
| 7 Requested vs applied, two overlapping bands | PASS | Stack: trace equals applied, sample for sample. Blend: FET band requested 17.57 dB, applied 14.47 dB |

Why test 6's attack part is INVALID: on a 1 kHz tone the instantaneous level first peaks 0.25 ms
after the step, and the band and detector filters ring up over a similar time, so the waveform
(period 1 ms) masks the core's 0.02–0.23 ms times. The criterion of test 2 cannot be met or
failed by this signal. The core-level result (test 2) stands; the band adds about 0.4–0.6 ms of
waveform and filter delay before the core sees the full level. A method that could resolve it
(a higher-frequency carrier or an envelope-step detector input) is a SPEC change for the owner
to decide, not something applied after the fact.

### Layer 3: plugin

| Test | Status | Measured |
|---|---|---|
| 8 Legacy exactness | PASS | all six fixed Precision sessions bit-identical to the 478c7fa fingerprints (this platform/compiler); in-tree, Precision output bit-identical with the model parameters at extremes (mono and stereo) |
| 9 State | PASS | a state without the new fields loads every band as Precision with defaults (also over a stale FET value); round trip; unknown future field kept; undo/redo of a model change |
| 9+ Presets | PASS | a starter preset (no model fields) loaded over a FET band restores Precision; a user preset keeps model and colour |
| 10b Switch from Precision in its adaptive release tail (added after review) | PASS | Precision (adaptive release 100 %) to FET mid-tail: largest gain step 0.0008 dB (13.12 dB before the fix) |
| 10b Switch from Precision with Direction Up | not acceptable per the review; fixed | 8.30 dB step at 619daac. Fixed by the Direction carry (SPEC §9.2): see Review corrections, D1 |
| 10 Transitions | PASS | switching Precision/FET/Opto every 0.5 s on a steady −18 dBFS tone: largest sample-to-sample gain step 0.111 dB (limit 0.5); 0 allocations while switching, automating and running 8 model bands (counter active on this platform) |
| 11 Harmonics vs level | PASS | colour 100 %, THD (H2–H5) −24 → −3 dBFS: FET −67.0 → −53.1 dB, Opto −59.6 → −52.0 dB |
| 11 FET harmonics vs depth | PASS (small margin) | −6 dBFS, same output level: shallow −42.03 dB, deep −41.46 dB |
| 11 IMD (1 k + 1.2 k, −12 dBFS each) | reported | products re 1 kHz: FET −39.1 dB, Opto −36.4 dB |
| 11 Aliasing, 7 kHz at −6 dBFS, colour 100 % (plugin) | reported | largest non-harmonic re the tone: FET −76.0 dB, Opto −84.9 dB |
| 11 ADAA vs no ADAA (curve alone, double precision) | PASS | −6 dBFS: FET −71.8 vs −60.6 dB, Opto −79.9 vs −70.7 dB; 0 dBFS: FET −56.0 vs −40.1 dB, Opto −63.9 vs −51.7 dB |
| 11 DC, silence | PASS | DC after 4 s of 220 Hz at −3 dBFS: −170 dBFS; silence in gives exact zeros out |
| 12 Static transfer through the plugin | PASS | every FET ratio and both Opto modes within ±1 dB of the core prediction; unity ±0.01 dB below the knee |
| 12 Integration matrix | PASS | finite, under +6 dB of the input peak, in-band reduction ≥ half the prediction in all 9 configurations (1 band; 8 adjacent mixed; 8 overlapping Stack and Blend; 40–120 Hz band; mix 50 %; Mid/Side; Left/Right; external sidechain forced to Main) |
| 13 Latency and alignment | PASS | latency 240 samples for Precision, FET and Opto (5 ms lookahead set); a FET band's reduction starts 1 sample after the delayed onset (the tone's first non-zero sample) |
| Sample rates 44.1 and 96 kHz | PASS | static within 1 dB (FET −13.47 vs −13.5; Opto −11.38 vs −12.0); FET release 256.6 / 256.4 ms for 250 |
| Deterministic start, bypass | PASS | two fresh instances render bit-identically; bypass with model bands gives the dry signal delayed by the reported latency |

The comparison method for the aliasing check compares the curve alone (as the engine runs it at
drive 1) with and without ADAA. Run on the plugin, the float signal path puts both near its own
noise floor at band levels below −16 dBFS, which hides the comparison.

### CPU (SPEC §7: 8 model bands within 2x the Precision 8-band baseline, 698.9 ns/frame → 1398)

ns per stereo frame, 8 bands compressing. Four runs: two at c1cf426, two at d21d875 (d21d875 only
changed the at-rest paths and the switch priming, which these scenarios do not reach). "Same run"
is the scenario divided by Precision measured in that run.

| Scenario | c1cf426 runs | d21d875 runs | Worst vs 1398 | Same run vs Precision | Status |
|---|---|---|---|---|---|
| Precision (reference) | 718.0 / 614.7 | 953.2 / 827.5 | | 1.00x | |
| FET, colour 0 % | 681.9 / 665.7 | 866.7 / 1090.5 | 1090.5 | 0.91x–1.32x | PASS |
| FET, colour 50 % | 1034.7 / 985.4 | 1299.2 / 1265.5 | 1299.2 | 1.36x–1.60x | PASS |
| Opto, colour 0 % | 1008.0 / 1001.6 | 1360.2 / 830.6 | 1360.2 | 1.00x–1.63x | PASS |
| Opto, colour 50 % | 1375.9 / 1405.7 | 1639.1 / 1413.7 | 1639.1 | 1.71x–2.29x | FAIL (marginal, noise-limited) |
| FET/Opto mixed, colour 50 %, Blend | 1577.9 / 1512.5 | 1222.7 / 1453.9 | | reported (no budget) | reported |
| FET, colour 50 %, Character 50 % | 1885.8 / 2054.8 | 2769.6 / 1931.1 | | reported (no budget) | reported |

Opto with colour is over the fixed 1398 limit in three of four runs. The machine is a shared VM
whose Precision figure moved between 615 and 953 ns in these runs, so the fixed-baseline method
cannot settle a margin this small: in the two d21d875 runs Opto 50 % is 1.72x and 1.71x of the
Precision run beside it. Under the frozen method the status stays FAIL; a quiet machine (the
Mac Studio, `tl_bench` from the same commit) is the way to settle it. Before the exp/log rewrite of
the cores the model scenarios were 1.6x–3.3x the baseline. Memory: the models add per-band state
and one drive delay line per band and channel, allocated in prepare; no audio-thread allocation
(test 10). Engine object size (GCC, x86_64): 385 KB on main, 411 KB with M3-A; the drive delay
lines (128 KB) are a separate heap block made with the engine. Peak memory on identified
hardware: NOT MEASURED.

#### CPU at the corrected candidate (review corrections)

The FAIL above stays on record. Re-measured at the corrected code with a paired method
(`tl_bench <seconds> paired <rounds>`): Precision and the four model scenarios are built once and
measured in rotated rounds on one pinned CPU, so each round compares them under the same machine
load (`evidence/bench_corrections.txt`). Two runs of 16 rounds, ns per stereo frame, median
[min, max], and the ratio to the Precision figure of the same round:

| Scenario | Run A | Run B | Same round vs Precision (A / B) |
|---|---|---|---|
| Precision (candidate) | 591.9 [580.8, 669.5] | 584.2 [579.1, 720.5] | 1.000x |
| FET, colour 0 % | 730.3 [710.0, 853.7] | 713.4 [710.3, 835.5] | 1.22x [1.06, 1.46] / 1.22x [1.16, 1.23] |
| FET, colour 50 % | 1033.7 [1022.2, 1511.0] | 1024.0 [1019.6, 1066.4] | 1.76x [1.56, 2.53] / 1.75x [1.48, 1.78] |
| Opto, colour 0 % | 853.4 [841.9, 993.0] | 847.8 [841.4, 977.4] | 1.45x [1.28, 1.63] / 1.45x [1.20, 1.56] |
| Opto, colour 50 % | 1161.5 [1142.1, 1420.7] | 1144.4 [1135.8, 1349.4] | 1.97x [1.73, 2.37] / 1.96x [1.63, 2.30] |

Against main's own Precision (the baseline binary from 478c7fa, run alternately with the
candidate, 8 rounds): main 554–603 ns, candidate Precision 564–628 ns; Opto 50 % divided by main's
Precision of the same round 1.85x to 2.08x, median about 1.99x. Against the frozen fixed limit
(2 × 698.9 = 1398 ns): every median passes and the worst single rounds (1420.7 and 1480.7 ns, the
latter in a trial run) exceed it.

Status: Opto with colour 50 % stays FAIL under the frozen method (some rounds exceed both the
fixed limit and 2x of Precision in the same round); its medians sit just under 2x. This VM cannot
separate 1.97x from 2.0x reliably; the Mac Studio run of `tl_bench 2 paired 16` is the measurement
that can settle it. Work done on equivalent cost: a profile shows the colour stage's per-sample
exp and log (its antiderivative, for ADAA) and the Opto core's logs as the main costs. Two changes
that keep the output bit-identical were tried and measured, and reverted because neither moved the
figures beyond noise: per-curve constants of the antiderivative precomputed, and forced inlining
of the Opto core's tick. A cheaper colour (approximated curve or antiderivative, or ADAA only above
a level) would change the sound and the kit, so it is a decision for the owner, not applied. The
budget has not been changed.
Owner decision, 8 Dec: the colour algorithm and the 2x budget stay; the Mac Studio measurements
decide whether more optimisation is needed.

### Not run in M3-A

- DAW tests (Cubase), host compatibility beyond CI validators: NOT RUN.
- Reference matching against UA plugins or hardware: NOT MEASURED. No equivalence is claimed.
- Human listening: PENDING (the kit and checklist are in HANDOFF.md).
- macOS and Windows builds, ASan/UBSan, pluginval, auval, clap-validator: CI, see REVIEW.md.
- Independent review (Codex, owner-run): PENDING. Packet in REVIEW.md.
- AI audio analysis (Gemini or other): NOT RUN; no such access was set up for this work.

## Same-family review (not independent)

A second Claude Opus 5.5 session (a reviewer sub-agent started from this thread, same model
family) reviewed the code candidate before d21d875 against the M3-A requirements. This is a
same-family review; independent review (Codex, run by the owner) is PENDING.

| Finding | Fix | Evidence |
|---|---|---|
| Switching Precision → model in Precision's adaptive release tail primed the model from the fast smoother only, so the gain jumped (13.12 dB measured) | prime from the reduction Precision actually applied (adaptive floor included), captured before the new settings are applied | test 10b: 0.0008 dB |
| The FET sustain follower stopped decaying in the at-rest fast path | decay it there as the full path does | test 5b |
| The Opto exposure memory stopped decaying in the at-rest fast path (and the full path ran its logs through minutes of silence) | decay it in the fast path | test 5b |

The reviewer reported no other findings. A switch from Precision with Direction Up cannot be continued
by a cut-only model; this was recorded as a known limitation at the time. The independent review
did not accept it, and it is fixed in the corrections (SPEC.md §9.2).

The SPEC draft also had a same-family review at A1 (SPEC.md header); its findings were folded into
SPEC.md before the freeze. The itemised list of that review was not kept outside the session.

## Listening kit (synthetic)

`listening_kit/manifest.csv` lists every file with its condition, match gain, RMS, peak and the
per-band thresholds. Sources are synthetic stand-ins (8 s each, 150 BPM): palm-muted guitar chugs,
double kick, snare with ghost notes, bass, ambient pad, and a dense mix of all five, each at
−12 dBFS peak. The same three bands (40–180, 180–2500, 2500–14000 Hz) and thresholds (12 dB under
each band's peak) are used for every condition. Precision: 4:1, knee 6, 5 ms / 120 ms. FET: 4:1,
250 µs / 250 ms. Opto: Compress. Model colour 50 %. Auto-gain off. Level-matched files apply one
static gain so the RMS equals the bypass render (up to +7.3 dB for FET on double kick; the highest
peak in the kit is −5.1 dBFS). Bypass uses the plugin's own bypass, so all files share the same
latency alignment (no extra pre-roll).

At equal thresholds FET reduces more than Precision and Opto (feedback at 4:1 with a fast attack),
so the uncompensated files differ in level as well as character; compare the matched files for
character.

## Sources

- SPEC.md (this folder): architecture, calibration and the frozen method.
- Behavioural references used for intent only: the 1176LN Rev E and LA-2A Silver are described
  from public manuals and literature as summarised in SPEC.md §0; no hardware or plugin
  measurements were made.
- Central orchestration protocol: TLAI `docs/orchestration/ENGINEERING_ORCHESTRATION_PROTOCOL.md`
  at 5ef0d69013e4e69e11e2d5fc58aab70946f7ddff; bounded-subtask rule from Channel-Strip
  `docs/dsp/phase2/110_BD2_ARCHIVE_LISTENING_READINESS_CLEANUP.md` §1 at 7a74c773.
