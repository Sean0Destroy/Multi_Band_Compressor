# M3-A notes staged for later TLAI ingestion

Staged here, in Multiband, for a later TLAI ingestion. TLAI itself and its schema were not changed.
Source repository: Sean0Destroy/Multi_Band_Compressor, branch `feature/m3a-analog-models`, code
at 619daac. Evidence states use TLAI's words: hypothesis, literature-supported,
experimentally verified (this repo's tests, one platform), independently reproduced (none yet).
Human listening: none yet for any note. Commercial reuse: all code here is original to the repo.

## N1. Feedback FET compressor: attack scales with ratio when the static curve does not

- What: a feedback core (detector sees the output of its own gain element, solved implicitly each
  sample) with a ratio-scaled static curve gives an attack time that shortens as the ratio rises;
  a feed-forward core with the same static curve does not.
- Evidence: experimentally verified. 800 µs setting, t63 at 4:1 0.229 ms vs 20:1 0.0625 ms (ratio
  3.67); feed-forward control ratio 1.0. `tests/AnalogModelTests.cpp` core 2 and negative controls.
- Applies to: any "feedback character" compressor where ratio should change feel, not only slope.
- Limits: behavioural, not a circuit model; no hardware comparison.

## N2. Coarse envelope updates are detectable by a step-phase sweep

- What: stepping the input at 16 phases within a block catches a gain computer updated every N
  samples (worst-case t63 grows with N); a single step at phase 0 does not.
- Evidence: experimentally verified. 16-sample hold: worst t63 0.333 ms vs 0.0208 ms per-sample.
- Applies to: any fast-attack detector test.

## N3. Optical "memory" needs a history-dependent test, not a fixed release time

- What: a two-part release (fast share plus a slow share whose time grows with accumulated
  exposure) separates short, repeated and sustained histories at the same starting reduction.
- Evidence: experimentally verified. 6 → 1 dB: short 181.8 ms, repeated 383.9 ms, sustained
  1443.6 ms; the memoryless control gives 181.8 ms for all three.
- Applies to: opto, tube and other programme-dependent levellers.
- Limits: time constants are tunable first guesses (literature-supported in shape only: the LA-2A
  manual's two-stage recovery).

## N4. Release measured on a sine vs a constant level differs by 10 to 15 %

- What: a programme-dependent sustain term rises faster on a held constant than on a sine of the
  same peak, so the same core reads 51.5 / 257.3 / 1126.1 ms on a sine burst and 57.0 / 283.3 /
  1217.3 ms on a constant (knobs 50 / 250 / 1100 ms).
- Evidence: experimentally verified.
- Applies to: any release acceptance test. State the test signal in the spec before measuring.

## N5. Band-level attack below about 0.5 ms cannot be measured on a 1 kHz carrier

- What: the carrier's own quarter period (0.25 ms) and the band and detector filters' ring-up add
  0.4 to 0.6 ms before the core sees full level, so a 20 µs core reads 0.646 ms through a band.
- Evidence: experimentally verified (method limit). Core-level attack must be tested on the core.
- Applies to: multiband and filtered-detector compressors.

## N6. Requested vs applied gain diverge under overlapping-band blending

- What: with overlapping bands summed by a blend correction, a band's applied reduction is less
  than its computed reduction (17.57 dB requested, 14.47 dB applied in one case); in a plain stack
  they are equal. Tests must read the applied gain after blending, not the gain computer.
- Evidence: experimentally verified (test-only applied-gain trace).

## N7. CPU: dB/linear conversions dominate small per-sample cores

- What: replacing pow/log10 with exp/log and keeping the linear divider value beside the dB value
  (one conversion per sample) cut model scenarios from 1.6x–3.3x of the reference compressor to
  about 1.0x–2.0x. One exp can serve both tanh and ln cosh in an ADAA antiderivative.
- Evidence: experimentally verified on a shared VM (noisy; ratios within one run are more
  reliable than absolute figures).

## N8. Judge ADAA on the curve in double precision, not through a float plugin at low level

- What: at band levels below about −16 dBFS a float signal path puts both the ADAA and the plain
  curve at its own noise floor, hiding the difference; comparing the curve alone in double at
  −6 and 0 dBFS shows it (FET −71.8 vs −60.6 dB, Opto −79.9 vs −70.7 dB at −6 dBFS).
- Evidence: experimentally verified.

## N9. Switching between gain computers: prime from the applied gain

- What: when a band switches compressor type, prime the new computer from the reduction the old
  one actually applied (including any adaptive or slow floor), read before the new settings
  overwrite the old state. Priming from the fast smoother alone gave a 13.12 dB step; the fix
  gives 0.0008 dB. An upward-expanding source cannot be continued by a cut-only target.
- Evidence: experimentally verified (`tests/BandModelTests.cpp` 10b).

## N10. Fixed-size buffers inside DSP objects can break tests on Windows only

- What: adding 128 KB of fixed delay lines to an engine object took two stack-constructed
  engines past Windows' 1 MB default stack (SIGSEGV in two existing tests) while Linux and macOS
  (8 MB) passed. Large fixed buffers belong in a heap block made with the object; running the
  suite under `ulimit -s 1024` on Linux reproduces the Windows limit cheaply.
- Evidence: experimentally verified (CI run on PR 23; fix 619daac).

## N11. A cap on a gain computer needs its own lifecycle

- What: a Range (maximum reduction) applied only as a clamp on the output hides state that keeps
  its old value behind the cap. Lowering it must move the applied gain along a short ramp (here
  20 ms, linear in dB), not in one sample; raising it moves no gain and can act at once. Slow
  internal states that model history (an optical cell's charge, an exposure memory) should keep
  evolving under the cap, or they return stale when it opens (16 dB measured after 120 s of
  silence). Exits that skip work "at rest" must test the hidden states, not the capped output.
- Evidence: experimentally verified (`tests/M3aCorrectionTests.cpp`, `M3aCorrectionPluginTests.cpp`).

## N12. Switching from an upward expander to a cut-only computer: carry the difference

- What: a cut-only target cannot continue an upward gain. Carry the old gain minus the new gain
  as a separate factor that fades linearly in dB over a fixed time, applied to the wet gain before
  makeup, mix and overlap; clear it on reset and when gains are imposed externally. Measure the
  switch in the gain domain against a control that differs only by the switch, so the
  destination's own attack and the tone's ripple cancel.
- Evidence: experimentally verified (24 cases, 3 rates, 4 block sizes; step at the switch 2.5e-7 dB).

## N13. Released parameter order is a host contract

- What: hosts and formats may store automation and state by index. New parameters go after the
  released ones, never inside a released block, and a verbatim copy of the released manifest is
  checked as a prefix so a later edit cannot silently reorder it.
- Evidence: experimentally verified (golden prefix test); indirect evidence for host behaviour.

## N14. Band-level timing: separate the detector from the loop

- What: a carrier with a period near the time being measured masks it. Record the level the core
  actually receives and compare the band's applied gain with a standalone core ticked on that
  level (integration fidelity, to 0.001 dB), then measure loop timing on a carrier whose period is
  well below the times of interest, with negative controls that must fail. Write the method and
  its tolerances before running it.
- Evidence: experimentally verified (SPEC §9.4; 8 kHz carrier in a 2–16 kHz band).

## N15. Install scripts for musicians' Macs

- What: select bash explicitly (zsh does not split unquoted words), validate every built bundle
  in a staging copy before touching installed ones, back up and verify the backup file by file,
  swap with a copy beside the target, check every codesign and auval exit code, restore
  automatically on failure, and print success only at the end.
- Evidence: dry run on Linux with stand-in tools; not yet run on a Mac.
