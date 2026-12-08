# Integration candidate: Soft Glass UI + M3-A band models

Branch `integration/m3a-soft-glass`. A merge of the two verified inputs, plus the changes needed to
make them one product. Neither original PR is changed by this branch. Nothing here is merged
into `main`.

| Input | PR | Commit | Verified by |
|---|---|---|---|
| UI (Soft Glass layout, corrected analyzer, 1 s hover) | PR 22, `claude/happy-hamilton-sjg1nb` | `1e866452ab70a4f712fcf67b15b23e5e2e344530` | CI run 47984477397 on merge commit `8c52d97`: all four jobs green. The owner reports a focused ChatGPT source review with no new blocking finding. Frozen as the UI baseline. |
| DSP (M3-A: FET Classic, Opto Leveler, lifecycle and compatibility corrections, install/rollback scripts) | PR 23, `feature/m3a-analog-models` | `34c13974aa1dc35bd8318000ae2705c17e7ce185` | CI run 47981879516 on `34c1397`: all four jobs green. Code candidate `a6f79be`, CI run 47979379558; `34c1397` adds docs only. |

Both inputs branch from `main` at `478c7fa`.

The owner's instruction refers to an "M3-A Round 2 Corrections and UI Integration" prompt. That
text was not available to this session: it was not in the session, PR 23, its comments, the M3-A
branch, or any session the account lists. This integration follows the owner's 8 Dec message,
which lists the required contents. No DSP correction beyond those on PR 23 was made here.

## What the candidate contains

- The complete Soft Glass UI from PR 22 at `1e86645`, unchanged except where noted below.
- M3-A from PR 23 at `34c1397`, unchanged:
  - DSP;
  - schema v3 parameters, appended after the released list (IDs, indices, ranges and defaults of released parameters are unchanged);
  - lifecycle corrections (Range ramp, Direction Up carry) and parameter-order restoration;
  - tests, presets and docs.
- Integration changes (UI only, no DSP, no parameter change):
  - **One model choice, everywhere.**
    - The inspector's model switch (Precision / FET Classic / Opto Leveler) is now bound to the selected band's `model` parameter. It is a `ParamSegment`; each choice is one host gesture.
    - Each band card's model pill is now a drop-down bound to the same parameter.
    - Card, inspector, host automation and presets therefore always agree.
    - The card replaces PR 22's read-only "Precision" pill. The inspector switch replaces its "not built yet" cells.
  - **Model-specific inspector controls.** The Band tab's large-control row is the selected model's:

    | Model | Large controls | Beside them |
    |---|---|---|
    | Precision | Threshold, Ratio, Attack, Release | Knee, Makeup |
    | FET Classic | Threshold, FET Ratio, FET Attack, FET Release | Colour, Makeup |
    | Opto Leveler | Threshold, Opto Mode | Colour, Makeup |

    - Precision's own controls keep their values while hidden.
    - M3-A's greying rules are kept on the other rows and tabs (Direction, Detector, Source, RMS, Lookahead, Adaptive / Freq Release, Transient). The Detector and Timing tabs say why.
    - M3-A's separate Model tab and its duplicate model combo are not used: the switch on the Band tab is the one control.
  - **Supporting changes:**
    - `ParamSegment::clearParameter`;
    - a smaller face for small drop-downs (the card's model box);
    - `MusicFixture` moved to file scope in `tests/EditorTests.cpp`, a pure move.
  - **Agent instructions:** `AGENTS.md` and `CLAUDE.md` merged; the UI rules are kept and the M3-A rules added.
  - **Install script:** `install-m3a-candidate.sh` now defaults to this branch. A reproducible logic test of the install and rollback scripts was added (below).

## Validation

Local, Linux x64 (GCC Release, this container), integration tree:

| Gate | Result |
|---|---|
| `cmake --build build --target ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP tl_tests` (full build) | rc 0. One warning, `-Wfloat-equal` in `source/dsp/APrimeRegionEngine.cpp:127`: pre-existing on `main`, a file neither input changes. Earlier incremental UI builds did not recompile it. |
| `ctest --test-dir build --output-on-failure` | 314 / 314 pass |
| `tl_tests "[.screenshot]"` (editor screenshots and the three-model captures) | 211 assertions pass |
| `xvfb-run tl_tests "[.focus-screenshot]"` | pass |
| `bash docs/integration/scripts/test-install-rollback.sh` | 19 / 19 checks pass (macOS tools replaced by stand-ins; see below) |

New or changed tests:

- **"Editor: one model choice, the same on the card, the inspector switch and the parameter"**
  - The inspector switch, the band card and the parameter each drive the other two.
  - Other bands are untouched.
  - Selecting another band rebinds the switch; no selection unbinds it.
- **"Editor inspector: each model shows its own large controls; unused controls are greyed and kept"**
  - Visibility per model; values kept.
  - Greying of the detector.
  - Model controls stay inside the inspector at the default and the minimum window size.
- **Replaced:** PR 22's "model switch tells the truth" (which asserted that only Precision exists) and M3-A's "Model tab" test.
- **Layout test:** "eight bands fit" now checks each model control with its model selected, and measures bounds with `getLocalArea`. The old arithmetic was only right for grandchildren of the inspector.

CI for the candidate: dispatched on the branch (`workflow_dispatch`); the result is in the report and the PR 23 / PR 22 notes. Push CI does not run for this branch name.

Not run: Cubase or any DAW, macOS or Windows locally, listening. CPU on record from M3-A: Opto with colour 50 % is a FAIL against its target, an owner decision.

## Evidence (`docs/integration/evidence/`)

Compiled captures of the integrated editor:
- Three fresh instances, one per model of band 2 (LOW, 120–400 Hz).
- Four bands at −30 dB threshold.
- The same 1.28 s of the deterministic broadband/music fixture through the real processor at 48 kHz.
- Default window size, 2x.

Files:
- `model_precision_editor.png`, `model_fet_classic_editor.png`, `model_opto_leveler_editor.png`
- `model_*_inspector.png` and `model_inspectors_compare.png`
- `model_captures.txt`: what each card and switch showed.

These are Linux component snapshots, not DAW screenshots. The needle meters differ between models
because the models reduce differently on the same input. No listening claim is made.

## Install and rollback scripts

`docs/dsp/m3-analog/scripts/install-m3a-candidate.sh` and `rollback-m3a-candidate.sh`, from M3-A.

`docs/integration/scripts/test-install-rollback.sh` runs both scripts against temporary plugin and
backup folders, with stand-ins for the macOS tools (`codesign`, `auval`, `ditto`, `plutil`,
`lipo`, `shasum`, `sudo`, `pgrep`, `killall`, `uname`). It covers:

1. A fresh install, then rollback to nothing.
2. An install over an older build, an exact rollback, and a repeated rollback.
3. An `auval` failure after the swap: the old install is restored automatically and exactly.
4. A bad signature or a missing format: install stops before any backup or change.

This checks the scripts' own logic only. It is not evidence about real signing, `auval`, Gatekeeper
or Cubase on macOS.

## Mac Studio: one safe procedure

Do this with Cubase closed. Use the exact commit given in the report, the head of
`integration/m3a-soft-glass`.

1. Open Terminal, then fetch the two scripts at that exact commit (replace `<SHA>`):

   ```bash
   mkdir -p ~/ToneLegion-install
   ```

   ```bash
   cd ~/ToneLegion-install
   ```

   ```bash
   curl -fsSLO "https://raw.githubusercontent.com/Sean0Destroy/Multi_Band_Compressor/<SHA>/docs/dsp/m3-analog/scripts/install-m3a-candidate.sh"
   ```

   ```bash
   curl -fsSLO "https://raw.githubusercontent.com/Sean0Destroy/Multi_Band_Compressor/<SHA>/docs/dsp/m3-analog/scripts/rollback-m3a-candidate.sh"
   ```

2. Read them if you wish, then install:

   ```bash
   bash install-m3a-candidate.sh --branch integration/m3a-soft-glass --commit <SHA>
   ```

   The script works as follows:
   - **Build:** it uses `~/Developer/Multi_Band_Compressor` (cloned if missing; it stops if that clone has local changes) and stops unless the branch head is exactly `<SHA>`. It then builds AU, VST3 and CLAP for arm64.
   - **Validate:** it checks each bundle in a staging copy.
   - **Back up:** it backs up the installed Tone Legion Multiband bundles to `~/ToneLegion-plugin-backups/<time>/` and verifies the copies.
   - **Install:** it swaps in the new bundles, verifies them and runs `auval`.
   - **On failure:** any failure after the swap restores the backup by itself.
   - It prints SUCCESS only when every step passed. It asks for your password once.
3. Open Cubase and rescan if asked. Use the VST3 "Tone Legion Multiband" for the acceptance test.
   - Sessions saved with earlier builds load with every band on Precision.
   - Confirm that the plugin's model choices show FET Classic and Opto Leveler. That is the integrated build.
4. To go back to exactly what was installed before:

   ```bash
   bash ~/ToneLegion-install/rollback-m3a-candidate.sh
   ```

   This restores the newest backup. Give a backup folder as an argument to restore an older one.

## Owner-run Codex review packet

- **Branch:** `integration/m3a-soft-glass`. Merge commit parents: `1e86645` (UI) and `34c1397` (M3-A). Review status: same model family only, no Codex review.
- **Integration changes only:**
  - `git diff 34c1397 HEAD -- source/ui tests/EditorTests.cpp` shows the UI as it meets M3-A.
  - Files to read:
    - `source/ui/BandInspector.{h,cpp}`
    - `source/ui/BandColumn.{h,cpp}`
    - `source/ui/Controls.{h,cpp}` (`ParamSegment::clearParameter`, `getComboBoxFont`)
    - `tests/EditorTests.cpp`
    - `docs/dsp/m3-analog/scripts/install-m3a-candidate.sh` (default branch)
    - `docs/integration/scripts/test-install-rollback.sh`
- **M3-A content as merged:** `git diff 1e86645 HEAD -- source/dsp source/ParameterSchema.* source/PluginProcessor.* tests` should equal PR 23's own diff for those paths. Check that the merge changed no DSP line.
- **Check:**
  1. The model switch and the card drop-down never disagree with the parameter. This covers band reselection, preset load and automation; the attachments are the only writers.
  2. `ParamSegment::clearParameter` leaves no stale `onChange` writing to a previous band.
  3. The inspector relayout on a model change (`refresh` → `updateVisibility` + `resized`) runs only on a change, not every frame.
  4. No Precision-only control stays enabled under FET Classic or Opto Leveler, compared with M3-A's own list.
  5. A hidden Precision control keeps its value and its attachment.
  6. The minimum window size with each model.
  7. The install script's default branch, and the logic test's coverage.
- **Reproduce:** run these one after another.

  ```bash
  cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
  ```

  ```bash
  cmake --build build --target ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP tl_tests
  ```

  ```bash
  ctest --test-dir build --output-on-failure
  ```

  ```bash
  TL_SCREENSHOT_DIR=/abs/dir build/tests/tl_tests "[.screenshot]"
  ```

  ```bash
  bash docs/integration/scripts/test-install-rollback.sh
  ```

## Open owner gates

- Cubase acceptance of this integrated build (listening checklist: `docs/dsp/m3-analog/HANDOFF.md`).
- Visual acceptance.
- Owner-run Codex review.
- The M3-A CPU decision.
- Any merge decision.
