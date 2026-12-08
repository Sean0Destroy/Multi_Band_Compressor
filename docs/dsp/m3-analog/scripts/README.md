# M3-A install and rollback scripts

`install-m3a-candidate.sh` builds (or takes `--artifacts`), validates, backs up, installs and
verifies the three Tone Legion Multiband bundles in `/Library/Audio/Plug-Ins/{Components,VST3,CLAP}`.
`rollback-m3a-candidate.sh` puts a backup back. Usage is in the header of each script; the
handoff (`../HANDOFF.md`) has the commands for the Mac.

How they stay safe (C7):

- Paths (the scripts' own folder, the plug-in root, the backup root, `--repo`, `--artifacts`) are
  made absolute before anything changes directory.
- The backup is complete and verified before any installed bundle is touched: a SHA-256 manifest
  per saved bundle (`<bundle>.sha256`), and a `backup.txt` (`format tl-m3a-backup 2`, one `record`
  line per format with state, signature, manifest hash and entry count, `complete 3` written
  last). The install then runs `rollback --check` on it and stops if it does not pass.
- The rollback validates the whole backup (all three records, every manifest and saved bundle)
  before it changes anything, and refuses incomplete or damaged backups. Backups written by the
  earlier (pre-C7) install script have no format line and are refused.
- Every hash is checked (exit code and 64 hex digits); an empty or short manifest never verifies.
- The install keeps a journal (`install-journal.txt` in the backup) of each format it is about to
  swap. Any failure or interruption (INT, TERM, HUP, unexpected error) restores exactly those
  formats, removes the staged copies beside the bundles, prints a `STATE:` line and exits non-zero
  (1 failed, 2 restore also failed, 129/130/143 interrupted). SUCCESS is printed only at the end
  of a fully verified run.
- Removal goes through one guarded function that accepts only the three bundle paths (and their
  staged copies) under the plug-in root, and refuses empty variables and everything else.
- bash 3.2 compatible (macOS `/bin/bash`).

## Tests

```
bash docs/dsp/m3-analog/scripts/tests/run-tests.sh            # the scripts in this folder
bash docs/dsp/m3-analog/scripts/tests/run-tests.sh OTHER-DIR  # e.g. an older copy of the scripts
```

Runs on Linux (tested with GNU bash 5.2) without a Mac: every case uses temporary plug-in and
backup roots and stand-in macOS tools from `tests/stubs/` (codesign, plutil, lipo, ditto, auval,
sudo, uname, pgrep, killall, sysctl, cmake, plus `mv` and `shasum` wrappers). Stubs fail or send
a signal on request through `STUB_*` environment variables (see each stub). Cases: happy path
and rollback; INT/TERM/HUP at four points; failed backup copy; failed hashing while the backup is
written; failed copy, move, hash, signature check and auval during the install; rollback given
five kinds of damaged backup; fresh machine; build mode called by a relative path; the removal
guard. Each case checks the exit code, that no SUCCESS is printed after a failure, and the final
files (byte-identical bundles, unrelated plugins untouched, no staged copies or work folders left).

Not covered: real codesign, auval, ditto and sudo behaviour, and a run under bash 3.2 itself;
those need the Mac.
