# M3-A handoff

## Integrated candidate (round 2): Mac Studio handoff

What it is: the corrected M3-A DSP (round 2, PR 23 head 5a8f0c9, code 2c233c3) merged with the
Soft Glass UI (PR 22, reviewed at 40cdcfe, head 1e86645 merged in) on branch
`integration/m3a-soft-glass-round2`, draft PR 24. The tested candidate is **630b191** (CI run
47997145739: all four jobs pass). Commits after 630b191 change only `docs/`; the code is frozen
there for Cubase testing. The install script installs the exact commit you give it and refuses any
other: give it the branch head (shown by `git rev-parse HEAD` after the fetch below) and check that
its code is 630b191's with
`git diff --quiet 630b191 HEAD -- source tests bench CMakeLists.txt && echo "code = 630b191"`.
PR 22 and PR 23 stay as they are. Nothing is merged to main, released or installed by Claude.

Superseded: `integration/m3a-soft-glass` (7e8123a), an earlier integration pushed by another
session (PR 22 1e86645 with the round 1 DSP 34c1397). Checked on 8 Dec: it has no change that this
candidate needs. Its DSP lacks the round 2 fixes; its UI is another implementation of the same
model selectors and panels (this one adds the model dynamics curve and sidechain view); its
install-script logic test is covered by the C7 failure-injection tests here; the rest is its own
record document and screenshots. The branch is kept, not deleted or merged.

Owner decisions (Sean, 8 Dec; recorded, not reinterpreted):

1. PR 24 (`integration/m3a-soft-glass-round2`, 630b191) is the primary M3-A integration candidate;
   PRs 22 and 23 are kept; 7e8123a is superseded; no branch deleted, nothing merged to main.
2. The Opto colour algorithm and the 2x CPU budget stay; Mac Studio measurements decide whether
   more optimisation is needed.
3. The C8.2 result (2.95 dB against the 3 dB target) stays a recorded failure; the model is not
   retuned for it. Controlled listening may proceed; this is not acceptance of that gate.
4. The original FET attack measurement stays INVALID on record, beside the passing replacement.
5. The implementation is frozen for Cubase testing: no cosmetic changes, DSP research or new
   models. The Codex review stays pending, scoped to this exact candidate.
6. Next development decisions wait on the Mac Studio benchmark, Cubase listening, visual acceptance
   and the independent review. No release, no merge.

Plug-in identity (unchanged from main): name Tone Legion Multiband; bundle ID
`com.tonelegion.multiband`; AU `aufx` / subtype `Tlmb` / manufacturer `Tlgn` (placeholder codes, still
to be registered before a public release). Install paths, the only files the scripts change:

- `/Library/Audio/Plug-Ins/Components/Tone Legion Multiband.component`
- `/Library/Audio/Plug-Ins/VST3/Tone Legion Multiband.vst3`
- `/Library/Audio/Plug-Ins/CLAP/Tone Legion Multiband.clap`

Copies in `~/Library/Audio/Plug-Ins` are reported, never changed; if Cubase finds both, remove the
user-folder copy yourself so only one version loads.

Dependencies: Xcode command line tools (git, clang, codesign), CMake 3.22 or newer on the PATH (CMake 4
works; the script passes `-DCMAKE_POLICY_VERSION_MINIMUM=3.5`), about 3 GB free for the build, an
Apple Silicon Mac, admin password (the system plug-in folders need sudo). JUCE comes in as a git
submodule.

Install (Terminal, Cubase closed). Nothing changes until you run the second line; it backs up what is
installed, verifies the backup, then swaps the three bundles in and verifies them:

```
cd ~/Developer/Multi_Band_Compressor && git fetch origin integration/m3a-soft-glass-round2 && git checkout integration/m3a-soft-glass-round2 && git merge --ff-only origin/integration/m3a-soft-glass-round2
bash docs/dsp/m3-analog/scripts/install-m3a-candidate.sh --branch integration/m3a-soft-glass-round2 --commit <integration PR head>
```

If the clone lives elsewhere, add `--repo <folder>` (the default `~/Developer/Multi_Band_Compressor`
is a guess, not checked). Exit codes: 0 success; 1 failed and the `STATE:` line says what is
installed; 2 failed and the automatic restore failed too (run the rollback); 129/130/143
interrupted (restored; the `STATE:` line says so). SUCCESS is printed only after every check.

Rollback to what was installed before (validates the whole backup before touching anything):

```
bash ~/Developer/Multi_Band_Compressor/docs/dsp/m3-analog/scripts/rollback-m3a-candidate.sh
bash ~/Developer/Multi_Band_Compressor/docs/dsp/m3-analog/scripts/rollback-m3a-candidate.sh --check <backup folder>   # check only
```

Backups made by the earlier (pre-round-2) install script have no format line and are refused by
the new rollback; restore those by hand from the folder they are in, if ever needed.

CPU benchmark on the Mac Studio (settles the open Opto colour 50 % result; the budget stays 2x of
Precision, nothing tuned for it):

```
cd ~/Developer/Multi_Band_Compressor && cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DTL_BUILD_TESTS=OFF -DTL_BUILD_BENCH=ON && cmake --build build-bench --config Release --target tl_bench -j 8
./build-bench/bench/tl_bench 2 paired 16 | tee ~/Desktop/tl_bench_paired_1.txt; ./build-bench/bench/tl_bench 2 paired 16 | tee ~/Desktop/tl_bench_paired_2.txt; ./build-bench/bench/tl_bench 4 | tee ~/Desktop/tl_bench_full.txt
```

Close other heavy apps first; send the three files. The paired mode prints each model's ratio to
Precision in the same round; the FAIL line is Opto colour 50 % above 2.000x.

Cubase checks for this candidate, on your own material (palm-muted djent guitars, double kick,
snare, bass, ambient guitars and synths, a dense metal mix, the mix bus). Loudness-match by ear or
with Cubase's meter before judging, and compare bypass, Precision, FET Classic and Opto Leveler on
the same band. Measurements here do not say anything about how authentic or good they sound.

1. The card's model drop-down and the inspector's model switch change the same band and follow
   each other; automation of a band's Model drives both.
2. Precision, FET Classic, Opto Leveler panels: FET shows Ratio 4:1–20:1, Attack, Release, Colour;
   Opto shows Peak Reduction, Compress/Limit, Gain, Colour and no timing controls; greyed controls
   say why and keep their values when you return to Precision.
3. Round-2 fixes, live: on an Opto band under heavy reduction, pull Range to 0 for a moment and back
   (the reduction should come back as a 20 ms glide, not a thump); switch a band from Precision to
   FET or Opto at the moment you lower Range (no jump).
4. Switching models while audio plays, every direction, including Precision with Direction Up.
5. Save, close, reopen a project; open an older project (all bands Precision, sounding as before).
6. Analyzer hover read-out appears after about one second of rest.
7. Window sizes, including the minimum, and the inspector at each.

Known limitations: the GR meter shows the requested reduction (no applied-gain telemetry);
remaining visual differences from the approved design are listed in `docs/ui/INTEGRATION_M3A.md` §7;
nothing was run on macOS hardware by Claude (CI builds and validates on macOS arm64); the install
scripts were tested only on Linux with stand-in macOS tools; the C8.2 "3 dB" history criterion
is not met (EVIDENCE.md, Round 2); Opto colour 50 % CPU FAIL stays on record.

## Current state

FET Classic and Opto Leveler are selectable per band beside Precision (the existing compressor),
on branch `feature/m3a-analog-models` (draft PR 23; see REVIEW.md for base, head and CI). Precision
is bit-identical to main 478c7fa when no band selects a model.

The independent review (Sean, in ChatGPT, on 8d3eab3; not a Codex CLI review) found defects that
are now corrected (EVIDENCE.md, "Review corrections"): Range lowered or reopened (Opto and FET),
the 8.3 dB step when switching from Precision with Direction Up, and a changed host parameter
order (the released order is restored, new parameters appended). The band attack test has a
replacement method that passes; the original test 6 result stays INVALID on record. CPU: Opto with
colour 50 % stays FAIL on record (medians just under 2x of Precision, single rounds over it, on a
noisy VM; a Mac Studio run can settle it).

UI: this branch has only the functional Model tab in the band inspector. The Soft Glass UI work is
PR 22 (`claude/happy-hamilton-sjg1nb`, a79e97d), separate and not combined with this branch; a
combined build is a later step that needs its own review.

Owner gates, all open: listening (PENDING), owner-run Codex review (PENDING), merge approval.
Nothing has been merged, released or installed on the owner's Mac. The next analog milestone has
not been started.

## Task ledger

Budget: no token allowance was set; usage is not visible to the session (unknown). Retry limit per
failing gate: three fix attempts, then diagnosis and a written decision. Attempts used are listed.

| Task | Owner | Depends on | Files | Status | Attempts | Evidence |
|---|---|---|---|---|---|---|
| A0 baseline: fingerprints, bench, protocol | Claude (Opus 5.5) | none | `tests/LegacyRenderTests.cpp` | done | 1 | `baseline/` |
| A1 SPEC and frozen method (same-family review folded in) | Claude | A0 | SPEC.md | done | 1 | SPEC.md |
| A2 FET core + band adapter | Claude | A1 | `source/dsp/AnalogModels.h`, `DynamicsCore.*`, `BandEngineBase.*` | done | test 6 attack: 1, then reclassified INVALID (method) | layer 1 and 2 logs |
| A3 Opto core with memory | Claude | A1 | `AnalogModels.h` | done | 1 | layer 1 log |
| A4 plugin, inspector Model tab, schema v3, state | Claude | A2, A3 | `source/ParameterSchema.*`, `source/ui/BandInspector.*`, `source/PluginProcessor.*` | done | 1 | layer 3 log |
| A4 CPU budget | Claude | A4 | `AnalogModels.h`, `bench/Benchmark.cpp` | Opto 50 % FAIL (marginal) | 1 rewrite (exp/log, caching) | `evidence/bench_*` |
| A5 same-family code review and fixes | reviewer sub-agent (Opus 5.5), fixes by Claude | A4 | `DynamicsCore.*`, `AnalogModels.h`, tests | done | 2 (first fix read overwritten state) | EVIDENCE.md, d21d875 |
| A5 Windows CI: two existing tests overflowed the 1 MB stack (engine object grew by 157 KB) | Claude | A5 | `source/dsp/BandEngineBase.*` | done (619daac) | 1 | CI run on PR 23 |
| A5 evidence, kit, review packet, draft PR | Claude | A4 | `docs/dsp/m3-analog/*`, `tests/M3aRenderKit.cpp` | done (CI per REVIEW.md) | 1 | this folder |
| Listening in Cubase | Sean | A5 | | PENDING | | checklist below |
| Codex review | Sean (runs Codex) | A5 | | PENDING | | REVIEW.md |
| Decide CPU budget and test 6 method | Sean | A5 | | superseded by the corrections round | | REVIEW.md questions |
| C0 corrections brief from the ChatGPT review (8 Dec) | Sean | 8d3eab3 | | received | | brief A–G |
| C1 Range ramp, Opto history (R1, R2) | Claude | C0 | `AnalogModels.h`, `tests/M3aCorrection*.cpp` | done (ad9cdc6) | 2 (band R1 control first started without the silence) | `evidence/corrections_*` |
| C2 Direction Up carry (D1) | Claude | C0 | `DynamicsCore.*`, tests | done (ad9cdc6) | 2 (first criteria mixed in the destination's own attack) | same |
| C3 released parameter order (C1) | Claude | C0 | `ParameterSchema.cpp`, goldens, tests | done (4b5c293) | 1 | same |
| C4 integrated attack method §9.4 | Claude | C0 | SPEC.md, test hooks, tests | done (63f9010, a0e5822): PASS | 1 | `evidence/attack_9_4.txt` |
| C5 CPU re-measure, equivalent-work attempts | Claude | C1–C4 | `bench/Benchmark.cpp` | done (574472d): FAIL kept | 2 tries, both reverted (no gain) | `evidence/bench_corrections.txt` |
| C6 install and rollback scripts | Claude | C0 | `docs/dsp/m3-analog/scripts/` | done (ac6e757), dry run on Linux with stub tools; not run on a Mac | 1 | `evidence/installer_dryrun.txt` |
| C7 macOS saved-state check (CI) | Claude | C3 | `tests/M3aCorrectionPluginTests.cpp`, SPEC §9.3 | done (a6f79be): pre-existing 1-ulp default threshold load on macOS, test amended with disclosure, product code unchanged | 2 (diagnose, amend) | EVIDENCE.md "Separate finding" |
| Codex review of the corrected candidate | Sean (runs Codex) | C1–C6 | | PENDING | | REVIEW.md |
| R2-C7 installer transactions (absolute paths, verified backup manifests v2, journal, interruption restore, guarded removal) | Claude | round 2 brief | `docs/dsp/m3-analog/scripts/` | done (5349908); Linux harness 23/23, not run on a Mac | 1 | `evidence/installer_c7_*` |
| R2-C8 Opto Range restore continuity | Claude | SPEC §10.1 | `AnalogModels.h`, `tests/M3aRound2Tests.cpp` | done (2c233c3) | 1 | `evidence/round2_*` |
| R2-C9 model switch and Range lifecycle | Claude | SPEC §10.2 | `AnalogModels.h`, `DynamicsCore.cpp`, `tests/M3aLifecyclePluginTests.cpp` | done (2c233c3); I3b replay added after the first run (§10.3) | 3 (replay sign for Up, same-block events, harness sort order) | same |
| R2-C10 validation | Claude | R2-C8, R2-C9 | | done on Linux; CI per REVIEW.md | 1 | EVIDENCE.md "Round 2" |

Corrections round: one Claude Opus 5.5 thread session, no sub-agents (DynamicsCore and
AnalogModels were edited by one session only), one build directory. Context use: unknown (not
visible to the session); one automatic compaction happened. Token counts and cost: unknown.

Resources used (first round): one Claude Opus 5.5 thread session with shell, build and test tools on a shared
4-vCPU Linux VM, and one Opus 5.5 reviewer sub-agent for the A5 code review (at most two active at
once). Sonnet and Haiku were not available in this session. No paid external services, no Gemini,
no TypeSafe.ai. Token counts and cost: unknown. Context: one automatic compaction happened during
A5; utilisation percentages were not visible, so checkpoints were taken at task boundaries in the
working notes.

## Artifacts

Outside Git, in the project folder `multi-comp/m3a/` (download from the channel's files):
`listening_kit/` (43 WAVs + `manifest.csv` + `SHA256SUMS`), `evidence/`, `baseline/`.

## Build and install the candidate on the Mac Studio

Replaces the earlier one-block install, which relied on bash word splitting and broke under zsh.
Two scripts, for review before use: `docs/dsp/m3-analog/scripts/install-m3a-candidate.sh` and
`rollback-m3a-candidate.sh` (also in the channel folder `multi-comp/m3a/scripts/`). They are bash
scripts run with `bash`, so the login shell does not matter. Claude has not run them on a Mac;
they were dry-run on Linux with stand-in tools (`evidence/installer_dryrun.txt`: success, rollback,
auval failure, signature failure, missing build output, wrong commit), which does not exercise the
real codesign, auval or macOS behaviour.

What the install does: checks the tools and that no DAW is running; builds AU, VST3 and CLAP from
the exact commit given (it stops if the branch is at another commit); validates each bundle in a
staging copy (Info.plist, arm64 executable, ad-hoc signature applied and verified); backs up the
installed bundles to `~/ToneLegion-plugin-backups/<time>/` and verifies the backup file by file;
swaps each bundle in and verifies it against the staged copy and its signature; runs auval and
requires exit code 0. Any failure after the swap starts restores the backup, verifies the restore,
and exits 1. SUCCESS is printed only when every step passed.

In Terminal, with Cubase closed (replace the commit with the head given in the PR):

```
cd ~/Developer/Multi_Band_Compressor && git fetch origin feature/m3a-analog-models && git checkout feature/m3a-analog-models && git merge --ff-only origin/feature/m3a-analog-models
bash docs/dsp/m3-analog/scripts/install-m3a-candidate.sh --commit <head commit from the PR>
```

To go back to what was installed before (restores and verifies, auval again if an AU was there):

```
bash ~/Developer/Multi_Band_Compressor/docs/dsp/m3-analog/scripts/rollback-m3a-candidate.sh
```

(With no argument it uses the newest backup; pass a backup folder to pick another.) Copies of the
plugin in `~/Library/Audio/Plug-Ins` are reported, not changed.

To reproduce the listening kit on the Mac instead of downloading it, configure with
`-DTL_BUILD_TESTS=ON`, build `tl_tests`, then run
`TL_RENDER_DIR=~/Desktop/m3a_kit build-mac/tests/tl_tests "[.m3a-render]"`. The kit rendered at
the corrected candidate is identical to the stored one.

## Cubase listening checklist

Setup
1. Project at 48 kHz. Import the kit files into one project, one track per file, all starting at
   bar 1 (they are aligned; no pre-roll). Leave every track fader at 0 dB and no other processing.
2. Compare within a source, matched files first (`__matched`), switching solo between bypass,
   Precision, FET and Opto. Then the `__uncomp` files for how much each model pushes level down.
3. Then live: on a track of your own music, insert Tone Legion Multiband, auto-gain off, three
   bands as in the kit (40–180, 180–2500, 2500–14000 Hz), and switch a band's Model on the
   inspector's Model tab while playing.

Listen for, per source
- Palm-muted chugs: does FET keep the pick attack while tightening the sustain; does Opto smear
  the chugs together?
- Double kick: does FET flatten the click or the body; any pumping or distortion on the 50 Hz
  tail with FET at 20 µs attack?
- Snare: ghost notes brought up (FET) vs the crack held back (Opto)?
- Bass: low-end steadiness; any grit from Model Colour you would not want at 50 %?
- Ambient: Opto's slow recovery after the swells: musical or a lag?
- Dense mix: which model you would reach for on a bus band, and why.

Live checks
- Switching Model while audio plays: any click, jump or dropout? Include a band on Precision with
  Direction Up (a boost) switched to FET and to Opto, and back (corrected: should glide over 20 ms).
- Range under heavy reduction: pull Range from 24 to 0 on a FET and an Opto band (should glide
  down over 20 ms, no thump); leave an Opto band at Range 0 through a long silence, then raise
  Range on new material (should start fresh, not clamp).
- Automation lanes recorded on an older build: still drive the same parameters?
- Model Colour 0 → 100 %: where does it stop being useful?
- FET Ratio 4:1 → 20:1 and attack 20 → 800 µs: audible differences as expected?
- Opto Compress vs Limit.
- Save the project, close, reopen: models and their settings restored? An older project
  (saved before this build): every band still Precision and sounding as before?
- CPU: Cubase's performance meter with 8 FET or Opto bands.

Export (optional)
- A short Cubase export (24-bit WAV, 48 kHz) of any moment that sounds wrong, with the plugin
  settings (screenshot of the inspector).

Feedback fields (one line each)
- Source / file:
- Model and settings:
- What you heard (good or bad):
- Severity (blocker, change before merge, later, fine):
- Preferred model for this source:
- Anything that clicked, jumped, dropped out or failed to reload:
- Overall: accept for merge, accept with changes (list), or not yet.

## The one request for missing inputs

The kit is synthetic. For a real comparison, please put these clips (yours, not to go in Git) in
the channel folder `multi-comp/m3a/inputs/`: six 48 kHz 24-bit WAVs of 10 to 20 s each, peaks
around −6 dBFS, no processing on them: palm-muted guitar (amped or DI), double kick (close mic),
snare (top mic), bass (DI), a sustained ambient part, and a dense mix bounce. The kit renderer
needs a small change to read files in place of its synthetic sources; that is the first step once
they are there.

## Resume brief (fresh session)

Repository Sean0Destroy/Multi_Band_Compressor, branch `feature/m3a-analog-models` off main
478c7fa. Read, in order: `docs/dsp/m3-analog/SPEC.md` (contract and frozen method),
`EVIDENCE.md` (results), `REVIEW.md` (diff, risks, open questions), this file. Models live in
`source/dsp/AnalogModels.h` (cores, colour curve), `source/dsp/DynamicsCore.cpp`
(`runModelChunk`, `runModelColour`), `source/dsp/BandEngineBase.cpp` (model colour, drive delay).
Notes for TLAI ingestion: `TLAI_NOTES.md`.
Tests: `tests/AnalogModelTests.cpp`, `tests/BandModelTests.cpp`, `tests/LegacyRenderTests.cpp`,
`tests/M3aRenderKit.cpp`, and for the review corrections `tests/M3aCorrectionTests.cpp`,
`tests/M3aCorrectionPluginTests.cpp` (SPEC.md §9). Working notes of the corrections round are in
the channel folder `.task-notes/`. PR 22 (UI) is separate; do not combine without review. Do not merge, release, or start the next analog milestone without
Sean's word. Leave PR 11 and PR 20 alone. Private audio stays out of Git.
