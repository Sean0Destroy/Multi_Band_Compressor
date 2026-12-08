# Agent instructions (Codex and other agents) — Tone Legion Multiband

- **Engineering workflow:** follow the Tone Legion Intelligent Engineering Orchestration Protocol.
  - Central copy: `Sean0Destroy/tone-legion-audio-intelligence`, file
    `docs/orchestration/ENGINEERING_ORCHESTRATION_PROTOCOL.md` on `main`
    (revision read for the UI milestone and for M3-A: `5ef0d69013e4e69e11e2d5fc58aab70946f7ddff`).
  - Do not copy the protocol into this repository. Load only the sections the task needs.
  - Substantial work is split into bounded subtasks (deliverable + stop condition each); the
    orchestrator reads each subtask's observable usage before authorising the next.
  - Bounded subtasks (M3-A): Channel-Strip `docs/dsp/phase2/110_BD2_ARCHIVE_LISTENING_READINESS_CLEANUP.md`
    §1 at `7a74c773bf159610a81d33a40152244a8e66e371`. Adopt the workflow only, not Channel-Strip's
    product restrictions or budgets.
  - TLAI is a read-only knowledge base for work here; stage findings for it in this repo.
- **The protocol authorizes nothing by itself.** The owner's milestone instructions and this
  repository's own rules come first; conflicts go to the owner.
- **Milestones and their records:**
  - **M3-A** (DSP): FET Classic and Opto Leveler compressor models per band beside Precision.
    Scope, method and results: `docs/dsp/m3-analog/` (SPEC, EVIDENCE, REVIEW). Handoff and resume
    brief: `docs/dsp/m3-analog/HANDOFF.md`.
  - **UI** (Soft Glass layout, PR 22): `docs/ui/MULTIBAND_UI_MILESTONE.md`.
  - **Integration** of M3-A with the Soft Glass UI (model selectors and model inspector):
    `docs/ui/INTEGRATION_M3A.md`.
- **Compatibility:** Precision (the existing compressor) must not change sound. Parameter IDs,
  enum meanings, ranges, choice orders, versionHints and saved state are append-only / stable after
  release (see `source/ParameterSchema.h`). New DSP, new parameters, state migration and linear
  phase are separate milestones.
- **Real-time safety:** no allocation, locks, file I/O or GUI calls on the audio thread.
- **Build / test:** `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release`, then
  `cmake --build build --target ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP tl_tests`,
  then `ctest --test-dir build --output-on-failure`. Component screenshots:
  `TL_SCREENSHOT_DIR=/abs/dir build/tests/tl_tests "[.screenshot]"` (not DAW evidence).
- **Review and gates:** only the owner runs Codex. Label same-family review as "same model family, no
  Codex review". Never merge to `main`, release, or start the next analog milestone without the
  owner's word; owner listening and an owner-run Codex review are the gates.
- **Never commit private audio, keys or credentials;** large renders go outside the repo.
- **Independent reviewer role:** an agent from another model family acting as reviewer reports
  findings, does not implement unrequested changes, and says whether a result was reproduced or
  only re-read.
