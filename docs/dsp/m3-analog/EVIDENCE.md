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
| 6 FET attack through the band | INVALID (method) | 20 µs: worst t63 0.646 ms; 800 µs: 0.729 ms (4:1) vs 0.667 ms (20:1), ratio 1.09 |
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
| 10b Switch from Precision with Direction Up | reported, known limitation | largest gain step 8.30 dB: a cut-only model cannot continue an upward gain, so the new model starts neutral (SPEC.md §7) |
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
by a cut-only model; this is recorded as a known limitation, not fixed.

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
