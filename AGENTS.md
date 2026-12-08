# Agent instructions for Multi_Band_Compressor

Engineering workflow for any coding agent: follow the central Tone Legion protocol; it is not copied here.

- Protocol: https://github.com/Sean0Destroy/tone-legion-audio-intelligence/blob/main/docs/orchestration/ENGINEERING_ORCHESTRATION_PROTOCOL.md
  (read at revision 5ef0d69013e4e69e11e2d5fc58aab70946f7ddff for M3-A).
- Bounded subtasks: Channel-Strip `docs/dsp/phase2/110_BD2_ARCHIVE_LISTENING_READINESS_CLEANUP.md`
  §1 at 7a74c773bf159610a81d33a40152244a8e66e371. Adopt the workflow only, not Channel-Strip's
  product restrictions or budgets.
- TLAI is a read-only knowledge base for work here; stage findings for it in this repo.

Current milestone: **M3-A**, FET Classic and Opto Leveler compressor models per band beside
Precision. Scope, method and results: `docs/dsp/m3-analog/` (SPEC, EVIDENCE, REVIEW). Handoff and
resume brief: `docs/dsp/m3-analog/HANDOFF.md`.

Standing rules for this repo:
- Precision (the existing compressor) must not change sound; parameter IDs, ranges, choice orders
  and versionHints are append-only (see `source/ParameterSchema.h`).
- Do not merge, release, or start the next analog milestone without the owner's word; owner
  listening and an owner-run Codex review are the gates.
- Private audio, keys and credentials never go in Git; large renders go outside the repo.
