# M3-A review packet (for the owner-run Codex review)

Independent review status: PENDING. This packet was prepared by Claude (Opus 5.5). The only review
so far is same-family (a second Claude Opus 5.5 session; EVIDENCE.md, "Same-family review") and
does not count as independent approval.

## What to review

| Item | Value |
|---|---|
| Repository | Sean0Destroy/Multi_Band_Compressor |
| Base | `main` 478c7fa4178600b5acb1cd1883bf2e6b66dbdb1a |
| Branch | `feature/m3a-analog-models` |
| Code candidate | 619daac (last commit that changes code or tests) |
| Head | the branch tip; the commits after 619daac change only `docs/` |
| Diff | `git diff 478c7fa...feature/m3a-analog-models` (29 code/test files, about +3500 / −300, plus docs) |
| Contract | `docs/dsp/m3-analog/SPEC.md` (frozen method in §8) |
| Results | `docs/dsp/m3-analog/EVIDENCE.md` |

Commits, oldest first: 45a3983 cores and engine integration, legacy fingerprint test, SPEC;
2520f22 schema v3 parameters; 231440d inspector Model tab; e48347f binding audit; 7353ef3 layer-1
tests and negative controls; b82adab band and plugin tests plus a test-only applied-gain trace;
c1cf426 cheaper cores, bench scenarios, kit renderer; 3c924e4 kit sources at −12 dBFS; a7b4d8d
presets, deterministic start, bypass, 44.1/96 kHz; d21d875 same-family review fixes; a51f443
docs and agent pointers; 619daac drive delay lines on the heap (Windows CI stack overflow).

Where to look first:

1. `source/dsp/AnalogModels.h`: FetCore (implicit feedback attack, program-dependent release,
   divider-domain release), OptoCore (two-part release with exposure memory), the colour curve and
   its ADAA antiderivative.
2. `source/dsp/DynamicsCore.cpp`: `runModelChunk`, `runModelColour`, `switchModel` and the
   per-band branch that leaves the Precision loop untouched.
3. `source/dsp/BandEngineBase.cpp`: model colour before Character, drive delay lines under
   lookahead, the `setAppliedGainTrace` test hook (null in the plugin).
4. `source/ParameterSchema.cpp`: six v3 rows per band, versionHint 3.
5. `tests/LegacyRenderTests.cpp`, `tests/AnalogModelTests.cpp`, `tests/BandModelTests.cpp`.

## Reproduce

```
git clone https://github.com/Sean0Destroy/Multi_Band_Compressor.git && cd Multi_Band_Compressor
git checkout feature/m3a-analog-models && git submodule update --init --recursive
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build -j4                                       # expect 275/275
./build/tests/tl_tests "[m3a][core],[m3a][negative]"             # layer 1 and negative controls
./build/tests/tl_tests "[m3a]~[core]~[negative]"                 # layers 2 and 3
./build/bench/tl_bench 4                                         # CPU, compare with Precision in the same run
```

Legacy exactness against main: on a checkout of 478c7fa with `tests/LegacyRenderTests.cpp` copied
in, `TL_LEGACY_OUT=/tmp/legacy.txt ./build/tests/tl_tests "[legacy]"`; then on the branch,
`TL_LEGACY_REF=/tmp/legacy.txt ./build/tests/tl_tests "[legacy]"`. Fingerprints are compiler and
platform specific; compare on one machine.

## Risks, by what would hurt most

1. **Existing sessions change sound.** Mitigation: Precision is a separate branch per band;
   six fixed sessions are bit-identical to 478c7fa, and Precision output is bit-identical with the
   new parameters at their extremes. Check: does any Precision path read a v3 parameter, or run
   model code (colour, drive delay) when no band selects a model?
2. **Parameter order.** The v3 rows sit inside each band's block, as the v2 rows (Width,
   Direction) already did, so host parameter indices after each band's v2 rows shift. IDs, ranges,
   defaults and VST3 hashed IDs of every existing row are unchanged (golden manifest: 0 existing
   rows changed, 48 added). Check: any host or format path that stores parameters by index.
3. **Real-time safety.** No allocation in the audio thread (counter-checked while switching and
   automating). Check: the switch path, the drive delay lines, denormal handling in the at-rest
   paths.
4. **Opto CPU with colour** is at or over the 2x budget on this VM (EVIDENCE.md, CPU). Check: any
   cheaper equivalent of the per-sample log/exp in OptoCore.
5. **Test 6 band-level attack is INVALID as specified** (1 kHz carrier masks sub-ms attack).
   Check: whether the core-level test 2 plus the band release test is enough, or a SPEC change is
   needed.
6. **Switch from Precision with Direction Up** jumps (8.3 dB measured): a cut-only model cannot
   continue an upward gain. Documented, not fixed.
7. **Tunables** (SPEC "tunable" numbers: Opto time constants and memory, FET sustain, colour
   curve) are first guesses for listening, not measurements of hardware.
8. **Platforms.** All measurements are Linux x86_64 GCC 13. macOS arm64, Windows x64, sanitizers
   and validators come only from CI (below).

## CI

Filled in from the draft PR's workflow run; see the PR checks for the run linked to the head
commit. A push alone is not proof that the workflow ran.

## Questions for the Codex review

1. Is the FET feedback loop (detector sees the band signal after the model's own reduction, solved
   implicitly per sample) correct and stable for every ratio and attack, including at 44.1 and
   192 kHz?
2. Does `switchModel` keep gain continuous in every direction between Precision, FET and Opto,
   apart from the documented Direction Up case?
3. Is there any path where a v3 parameter or model state changes Precision output, latency or
   reported tail?
4. Is the ADAA antiderivative right (including its fallback near zero input difference), and is
   the colour stage's DC blocker placed correctly with respect to Mix and Blend?
5. Are the negative controls strong enough: would a wrong detector tap, a memoryless Opto or a
   coarse FET envelope really fail the tests, and would a muted output fail?
6. State migration: older states, presets without model fields, unknown future fields, undo.

## Questions for Sean

1. CPU: accept Opto with colour at about 1.7x–2.3x of Precision on this VM, measure on the Mac
   Studio, or ask for a cheaper Opto?
2. Test 6: accept the core-level attack test plus band-level release, or change the band method
   (for example a higher carrier or an envelope step)?
3. Listening and merge remain yours (HANDOFF.md).
