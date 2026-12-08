# M3-A handoff

## Current state

FET Classic and Opto Leveler are selectable per band beside Precision (the existing compressor),
on branch `feature/m3a-analog-models` (draft PR; see REVIEW.md for base, head and CI). Precision is
bit-identical to main 478c7fa when no band selects a model. All automated acceptance tests of
SPEC.md §8 pass except two items recorded in EVIDENCE.md: the band-level attack part of test 6
(INVALID: a 1 kHz tone cannot resolve sub-millisecond attack) and the CPU budget for Opto with
colour (FAIL, marginal: over the fixed 2x limit in three of four runs on a noisy shared VM, 1.71x of
Precision in the same run on the latest two).

Owner gates, all open: listening (PENDING), independent Codex review (PENDING), merge approval.
Nothing has been merged or released. The next analog milestone has not been started.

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
| Decide CPU budget and test 6 method | Sean | A5 | | open | | REVIEW.md questions |

Resources used: one Claude Opus 5.5 thread session with shell, build and test tools on a shared
4-vCPU Linux VM, and one Opus 5.5 reviewer sub-agent for the A5 code review (at most two active at
once). Sonnet and Haiku were not available in this session. No paid external services, no Gemini,
no TypeSafe.ai. Token counts and cost: unknown. Context: one automatic compaction happened during
A5; utilisation percentages were not visible, so checkpoints were taken at task boundaries in the
working notes.

## Artifacts

Outside Git, in the project folder `multi-comp/m3a/` (download from the channel's files):
`listening_kit/` (43 WAVs + `manifest.csv` + `SHA256SUMS`), `evidence/`, `baseline/`.

## Build and install the branch on the Mac Studio

One block for Terminal. It switches the existing clone to the M3-A branch, builds AU, VST3 and
CLAP, and installs them to `/Library/Audio/Plug-Ins` (asks for your password once). It replaces the
currently installed Tone Legion Multiband; run `mac-build-install.sh` afterwards to go back to main.

```
set -e
[ -d ~/Developer/Multi_Band_Compressor ] || git clone https://github.com/Sean0Destroy/Multi_Band_Compressor.git ~/Developer/Multi_Band_Compressor
cd ~/Developer/Multi_Band_Compressor
for d in "$HOME"/Library/Python/*/bin /opt/homebrew/bin /usr/local/bin; do [ -d "$d" ] && PATH="$d:$PATH"; done; export PATH
git fetch origin
git checkout feature/m3a-analog-models
git pull --ff-only origin feature/m3a-analog-models
git submodule update --init --recursive
echo "Building $(git rev-parse --short HEAD)"
cmake -S . -B build-mac -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DTL_BUILD_CLAP=ON -DTL_BUILD_TESTS=OFF -DTL_BUILD_BENCH=OFF
cmake --build build-mac --config Release --parallel "$(sysctl -n hw.ncpu)" --target ToneLegionMultiband_AU ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP
ART="build-mac/ToneLegionMultiband_artefacts/Release"; NAME="Tone Legion Multiband"
for pair in "AU component Components" "VST3 vst3 VST3" "CLAP clap CLAP"; do set -- $pair
  sudo mkdir -p "/Library/Audio/Plug-Ins/$3"; sudo rm -rf "/Library/Audio/Plug-Ins/$3/$NAME.$2"
  sudo ditto "$ART/$1/$NAME.$2" "/Library/Audio/Plug-Ins/$3/$NAME.$2"
  sudo codesign --force --deep --sign - "/Library/Audio/Plug-Ins/$3/$NAME.$2" >/dev/null 2>&1 || true
done
killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true
auval -v aufx Tlmb Tlgn >/tmp/tl-auval.log 2>&1 && echo "auval PASSED" || echo "auval did not pass: see /tmp/tl-auval.log"
echo "Installed $(git rev-parse --short HEAD). Quit and reopen Cubase."
```

To reproduce the listening kit on the Mac instead of downloading it, configure with
`-DTL_BUILD_TESTS=ON`, build `tl_tests`, then run
`TL_RENDER_DIR=~/Desktop/m3a_kit build-mac/tests/tl_tests "[.m3a-render]"`.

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
- Switching Model while audio plays: any click, jump or dropout?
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
`tests/M3aRenderKit.cpp`. Do not merge, release, or start the next analog milestone without
Sean's word. Leave PR 11 and PR 20 alone. Private audio stays out of Git.
