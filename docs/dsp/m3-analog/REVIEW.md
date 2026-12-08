# M3-A review packet (for the owner-run Codex review)

Independent review status. One independent review has been done: by Sean, in ChatGPT, on candidate
8d3eab3 (8 Dec). It was not a Codex CLI review. It found the Range defects (R1, R2), the Direction
Up switch step (D1), the parameter-order change (C1), the band attack method (test 6) and the CPU
status, and the installer's reliance on bash word splitting under zsh; the corrections are on this
branch (EVIDENCE.md, "Review corrections"; SPEC.md §9). Round 2 (C7 to C10: installer
transactions, Opto Range restore, model switch and Range lifecycle, validation) followed on 8 Dec
(EVIDENCE.md, "Round 2"; SPEC.md §10.3). The owner-run Codex review is still
PENDING and is what this packet is for. This packet was prepared by Claude (Opus 5.5); the earlier
same-family review (a second Claude Opus 5.5 session) does not count as independent approval.

## Integrated candidate (round 2)

The same DSP merged with the Soft Glass UI on branch `integration/m3a-soft-glass-round2` (separate
draft PR 24; PR 22 and PR 23 left as they are). The Codex review is scoped to this exact candidate:
**630b191** (commits after it change only `docs/`). Inputs: PR 23 head 5a8f0c9 (code 2c233c3), PR 22
reviewed at 40cdcfe, head 1e86645 merged in, base 478c7fa. Diff for the UI side:
`git diff origin/claude/happy-hamilton-sjg1nb...integration/m3a-soft-glass-round2 -- source/ui tests`.
Record: `docs/ui/INTEGRATION_M3A.md` (conflict resolutions, what is bound to what, per-model control
table, tests, screenshots, gaps). Extra questions for this candidate:

1. Are the card drop-down and the inspector switch both real attachments to the same `bN_model`,
   with no path that writes the parameter outside a gesture (undo, automation)?
2. Could opening, closing or resizing the editor change audio (the bit-identity test renders with
   and without an editor open)?
3. Does any greyed control still reach the DSP of a model that ignores it?

## What to review

| Item | Value |
|---|---|
| Repository | Sean0Destroy/Multi_Band_Compressor |
| Base | `main` 478c7fa4178600b5acb1cd1883bf2e6b66dbdb1a |
| Branch | `feature/m3a-analog-models` |
| Reviewed by ChatGPT | 8d3eab3 |
| Code candidate | 2c233c3 (round 2; last commit that changes code, tests, the bench or the scripts) |
| Head | the branch tip; the commits after 2c233c3 change only `docs/` |
| Round 1 code candidate | a6f79be |
| Round 2 only | `git diff a6f79be..2c233c3` |
| Corrections only | `git diff 8d3eab3..feature/m3a-analog-models` |
| Diff | `git diff 478c7fa...feature/m3a-analog-models` (code, tests, bench, docs, review scripts) |
| Contract | `docs/dsp/m3-analog/SPEC.md` (frozen method in §8; corrections in §9) |
| Results | `docs/dsp/m3-analog/EVIDENCE.md` |

Commits, oldest first: 45a3983 cores and engine integration, legacy fingerprint test, SPEC;
2520f22 schema v3 parameters; 231440d inspector Model tab; e48347f binding audit; 7353ef3 layer-1
tests and negative controls; b82adab band and plugin tests plus a test-only applied-gain trace;
c1cf426 cheaper cores, bench scenarios, kit renderer; 3c924e4 kit sources at −12 dBFS; a7b4d8d
presets, deterministic start, bypass, 44.1/96 kHz; d21d875 same-family review fixes; a51f443
docs and agent pointers; 619daac drive delay lines on the heap (Windows CI stack overflow);
8d3eab3 docs (the candidate the ChatGPT review read). Corrections: ad9cdc6 effective Range ramp
(R1, R2) and Direction carry (D1); 4b5c293 released parameter order kept, v3 rows appended (C1);
63f9010 SPEC §9.3–9.4 written before the attack tests ran; a0e5822 attack tests and their two
test hooks; 574472d paired CPU bench mode; ac6e757 install and rollback scripts for review;
adc8b70 docs; b907bfe diagnostics for a macOS-only saved-state failure; a6f79be that check compares
settled values (SPEC §9.3 (3) amended, disclosed). Round 2: 2c233c3 Range follower that ramps
both ways where asked, Opto exposure follower (C8), `continueRangeFrom` on every model switch
(C9), transactional install and rollback scripts with failure-injection tests (C7), the C8 and
C9 tests and the lifecycle matrix; c50cf7a evidence and ledger.

Where to look first:

1. `source/dsp/AnalogModels.h`: FetCore (implicit feedback attack, program-dependent release,
   divider-domain release), OptoCore (two-part release with exposure memory), the colour curve and
   its ADAA antiderivative.
2. `source/dsp/DynamicsCore.cpp`: `runModelChunk`, `runModelColour`, `switchModel` and the
   per-band branch that leaves the Precision loop untouched.
3. `source/dsp/BandEngineBase.cpp`: model colour before Character, drive delay lines under
   lookahead, the `setAppliedGainTrace` test hook (null in the plugin).
4. `source/ParameterSchema.cpp`: the released 248 rows first, then six v3 rows per band (versionHint 3).
5. `tests/LegacyRenderTests.cpp`, `tests/AnalogModelTests.cpp`, `tests/BandModelTests.cpp`.
6. Corrections: `analog::RangeFollower` and its use in both cores (`AnalogModels.h`); the carry in
   `DynamicsCore::switchModel` and both gain loops; `tests/M3aCorrectionTests.cpp`,
   `tests/M3aCorrectionPluginTests.cpp`, `tests/golden/parameter_ids_v2_released.txt`;
   `docs/dsp/m3-analog/scripts/install-m3a-candidate.sh` and `rollback-m3a-candidate.sh`.
7. Round 2: `analog::RangeFollower` (signed step, `continueFrom`), OptoCore's `exposure` follower
   and `g = min(model, min(range, exposure))`, `DynamicsCore::switchModel` (the two
   `continueRangeFrom` calls after the prime); `tests/M3aRound2Tests.cpp` (C8.1 to C8.7, C9
   isolation), `tests/M3aLifecyclePluginTests.cpp` (the C9 matrix and its replay classifier, I3b),
   `docs/dsp/m3-analog/scripts/tests/` (C7 failure injection).

## Reproduce

```
git clone https://github.com/Sean0Destroy/Multi_Band_Compressor.git && cd Multi_Band_Compressor
git checkout feature/m3a-analog-models && git submodule update --init --recursive
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build -j4                                       # expect 291/291
./build/tests/tl_tests "[m3a][core],[m3a][negative]"             # layer 1 and negative controls
./build/tests/tl_tests "[m3a]~[core]~[negative]"                 # layers 2 and 3
./build/tests/tl_tests "[correction]"                            # review corrections, incl. the 9.4 attack tests
./build/tests/tl_tests "[round2]"                                # C8 and C9
bash docs/dsp/m3-analog/scripts/tests/run-tests.sh            # C7 failure injection (no real install)
./build/bench/tl_bench 4                                         # CPU, all scenarios
taskset -c 2 ./build/bench/tl_bench 2 paired 16                  # CPU, Precision and models in rotated rounds (Linux; drop taskset on macOS)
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
2. **Parameter order.** Corrected: the released 248 parameters keep their indices (main's golden
   manifest is checked verbatim as a prefix) and the 48 v3 rows are appended at 248–295. Check:
   anything else in a host or format path that depends on order (AU parameter IDs, CLAP ids,
   preset or automation lanes saved by index).
3. **Real-time safety.** No allocation in the audio thread (counter-checked while switching and
   automating). Check: the switch path, the drive delay lines, denormal handling in the at-rest
   paths.
4. **Opto CPU with colour** stays FAIL on record: medians 1.96–1.97x of Precision in the same
   round, single rounds up to 2.37x, on a noisy VM (EVIDENCE.md, CPU). Check: any cheaper
   bit-identical form of the colour antiderivative (exp + log per sample) or of OptoCore's logs.
5. **Test 6 band-level attack** stays INVALID as first specified; the replacement method (SPEC §9.4)
   passes, with (b) at its lower bound (3.0) in one phase. Check: is the level hook a fair
   reference, and are the two negative controls strong enough?
6. **Switch from Precision with Direction Up**: corrected by a carried gain that fades over 20 ms
   outside the cut-only cores (SPEC §9.2). Check: the carry's interaction with Blend's re-seed
   (0.18 dB applied step) and with an external-gains override (carry cleared).
7. **Range changes** (R1, R2; round 2 C8, C9): the effective Range ramps down over 20 ms and rises
   at once. Round 2: Opto keeps a second, exposure follower that ramps both ways, so a Range raise
   after long exposure restores over 20 ms (worst step 0.025 dB at 48 kHz, was 9.75), and every
   model switch continues the Range ramp from the carried amount instead of snapping (C9 matrix
   800/800; removing the fix fails 241 cases). Check: any path where a reset or prepare should, or
   should not, snap the effective Range; whether the replay classifier (I3b) could hide a real
   step. One target still misses: C8.2 asks for more than 3 dB above a fresh core 21 ms after the
   raise and gets 2.95 dB (CHECK_NOFAIL, disclosed in SPEC §10.3; not relaxed).
8. **Tunables** (SPEC "tunable" numbers: Opto time constants and memory, FET sustain, colour
   curve) are first guesses for listening, not measurements of hardware.
9. **Saved state on macOS (pre-existing, not M3-A).** A fresh band's default threshold reads
   −17.9999990 on macOS arm64 and loads back as −18 exactly, because the released loader settles
   values (EVIDENCE.md, "Separate finding"). Sound difference is one float step in threshold;
   left unchanged. Check: should a fresh instance settle its defaults the same way?
10. **Platforms.** All measurements are Linux x86_64 GCC 13. macOS arm64, Windows x64, sanitizers
   and validators come only from CI (below).

## CI

Integrated candidate 630b191 (PR 24), workflow `ci` run 47997145739: linux-x64,
linux-x64-asan-ubsan, windows-x64 and macos-arm64 all passed, including pluginval VST3 at
strictness 10 on all three platforms, clap-validator on all three, `auval` on macOS, the Mac pkg
and Windows installer smoke tests, and the tests under ASan/UBSan. Round 2 code 2c233c3 on PR 23
head 5a8f0c9: run 47997064832, all four jobs passed (the earlier run 47995514217 on c50cf7a was
cancelled by that push). Round 1 code candidate a6f79be, workflow `ci` run 47979379558: linux-x64, linux-x64-asan-ubsan,
windows-x64 and macos-arm64 all passed: unit and DSP tests on all three platforms and under
ASan/UBSan; pluginval VST3 at strictness 10 on Linux, Windows and macOS; clap-validator on the CLAP on all
three; `auval -strict` on the AU (macOS); the Mac pkg and Windows installer smoke tests. Not run
in CI: any DAW, and the M3-A install/rollback scripts on a real Mac. The earlier run 47974805983 on adc8b70 failed macos-arm64
only, on the C1 saved-state check (EVIDENCE.md, "Separate finding"); that record is kept. Later
docs-only commits run the same workflow; see the PR checks for the head. A push alone is not proof
that the workflow ran.

## Questions for the Codex review

1. Is the FET feedback loop (detector sees the band signal after the model's own reduction, solved
   implicitly per sample) correct and stable for every ratio and attack, including at 44.1 and
   192 kHz?
2. Does `switchModel` keep gain continuous in every direction between Precision, FET and Opto,
   including Direction Up with the carry, at every makeup, mix and overlap mode?
3. Is there any path where a v3 parameter or model state changes Precision output, latency or
   reported tail?
4. Is the ADAA antiderivative right (including its fallback near zero input difference), and is
   the colour stage's DC blocker placed correctly with respect to Mix and Blend?
5. Are the negative controls strong enough: would a wrong detector tap, a memoryless Opto or a
   coarse FET envelope really fail the tests, and would a muted output fail?
6. State migration: older states, presets without model fields, unknown future fields, undo.
7. The install and rollback scripts: anything that could leave a half-installed plugin, touch the
   wrong bundle, or report success after a failed step on a real Mac? The C7 tests fake `sudo`,
   `codesign` and the build; none ran on a Mac.
8. Round 2: is continuing the Range ramp on a model switch the right behaviour (rather than
   snapping), and does the Opto exposure follower change sound anywhere Range is held constant?
   It is bit-identical there in the tests, which compare whole renders.

## Questions for Sean

Decided on 8 Dec (HANDOFF.md, "Owner decisions"): the Opto colour algorithm and the 2x budget stay
until the Mac Studio benchmark; the C8.2 miss and the INVALID attack result stay on record; the
candidate is frozen for Cubase testing. Still yours: the Mac Studio benchmark, listening, visual
acceptance, the Codex review and any merge.
