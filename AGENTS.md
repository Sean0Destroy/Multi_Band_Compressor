# Agent instructions (Codex and other agents) — Tone Legion Multiband

- **Engineering workflow:** follow the Tone Legion Intelligent Engineering Orchestration Protocol.
  - Central copy: `Sean0Destroy/tone-legion-audio-intelligence`, file
    `docs/orchestration/ENGINEERING_ORCHESTRATION_PROTOCOL.md` on `main`
    (revision read for the UI milestone: `5ef0d69013e4e69e11e2d5fc58aab70946f7ddff`).
  - Do not copy the protocol into this repository. Load only the sections the task needs.
  - Substantial work is split into bounded subtasks (deliverable + stop condition each); the
    orchestrator reads each subtask's observable usage before authorising the next.
- **The protocol authorizes nothing by itself.** The owner's milestone instructions and this
  repository's own rules come first; conflicts go to the owner.
- **Compatibility:** parameter IDs, enum meanings, ranges and saved state are stable after release.
  New DSP, new parameters, state migration and linear phase are separate milestones.
- **Real-time safety:** no allocation, locks, file I/O or GUI calls on the audio thread.
- **Build / test:** `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release`, then
  `cmake --build build --target ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP tl_tests`,
  then `ctest --test-dir build --output-on-failure`. Component screenshots:
  `TL_SCREENSHOT_DIR=/abs/dir build/tests/tl_tests "[.screenshot]"` (not DAW evidence).
- **Current UI milestone record:** `docs/ui/MULTIBAND_UI_MILESTONE.md`.
- **Review:** only the owner runs Codex. Label same-family review as "same model family, no
  Codex review". Never merge to `main` or release without owner authorization.
- **Never commit private audio, keys or credentials.**
- **Independent reviewer role:** an agent from another model family acting as reviewer reports
  findings, does not implement unrequested changes, and says whether a result was reproduced or
  only re-read.
- **M3-A band models** (FET Classic, Opto Leveler beside Precision): scope, method and results in
  `docs/dsp/m3-analog/` (SPEC, EVIDENCE, REVIEW, HANDOFF). Precision must not change sound;
  parameter IDs, ranges, choice orders and versionHints are append-only (`source/ParameterSchema.h`).
  Bounded-subtask reference: Channel-Strip `docs/dsp/phase2/110_BD2_ARCHIVE_LISTENING_READINESS_CLEANUP.md`
  §1 at `7a74c773bf159610a81d33a40152244a8e66e371` (workflow only, not its product restrictions or budgets).
  TLAI is a read-only knowledge base; stage findings for it in this repo.
- **Integration candidate** (Soft Glass UI + M3-A): `docs/integration/M3A_SOFT_GLASS_INTEGRATION.md`.
  Owner listening in Cubase and an owner-run Codex review are the gates; do not merge, release, or
  start the next analog milestone without the owner's word. Large renders stay outside the repo.
