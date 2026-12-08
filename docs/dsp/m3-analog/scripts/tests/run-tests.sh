#!/bin/bash
# Failure-injection tests for install-m3a-candidate.sh and rollback-m3a-candidate.sh.
#
#   bash run-tests.sh [SCRIPTS-DIR]
#
# SCRIPTS-DIR defaults to the folder above this one. Every case runs the scripts against a fresh
# temporary plug-in root and backup root, with stand-in macOS tools from stubs/ first on PATH
# (sudo, uname, pgrep, killall, sysctl, codesign, plutil, lipo, ditto, auval, mv, shasum, cmake).
# The build is skipped with --artifacts (fake bundles), except in case 11, which uses a local git
# origin and a cmake stub. Nothing outside the temporary folders is read or written by the scripts.
# Each case checks the exit code, the printed outcome (no SUCCESS after a failure) and the final
# files: Tone Legion bundles byte-identical to the expected state, unrelated plugins untouched, no
# staged copies left beside the bundles, no work folders left in TMPDIR.
# Exit code: 0 if every case passed, 1 otherwise.
set -uo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
SD="$(cd "${1:-$HERE/..}" && pwd -P)"
STUBS="$HERE/stubs"
INSTALL="$SD/install-m3a-candidate.sh"
ROLLBACK="$SD/rollback-m3a-candidate.sh"
NAME="Tone Legion Multiband"
ORIG_PATH="$PATH"
REAL_MV="$(command -v mv)"; REAL_UNAME="$(command -v uname)"
export REAL_MV REAL_UNAME
TROOT="$(mktemp -d "${TMPDIR:-/tmp}/tl-m3a-tests.XXXXXX")"
set -m   # job control: the script under test runs as its own job, so SIGINT can reach it

sha256_of() { if command -v sha256sum >/dev/null 2>&1; then sha256sum | cut -c1-64; else shasum -a 256 | cut -c1-64; fi; }
perm_of()   { stat -c %a "$1" 2>/dev/null || stat -f %Lp "$1"; }
edit_file() {   # FILE SED-SCRIPT: portable in-place edit
  sed "$2" "$1" > "$1.edit" && "$REAL_MV" -f "$1.edit" "$1"
}

PASSED=0; FAILED=0; SKIPPED=0; FAILED_NAMES=""

# --- fixtures ------------------------------------------------------------------------------
make_bundle() {   # DIR TAG(OLD|NEW) EXT SIGNED(yes|no)
  local d="$1" tag="$2" ext="$3" fill=o
  [ "$tag" = NEW ] && fill=n
  mkdir -p "$d/Contents/MacOS" "$d/Contents/Resources/sub dir"
  cat > "$d/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
  <key>CFBundleExecutable</key>
  <string>$NAME</string>
  <key>CFBundleShortVersionString</key>
  <string>$tag-1.0</string>
</dict>
</plist>
PLIST
  printf 'BINARY %s-%s\n' "$tag" "$ext" > "$d/Contents/MacOS/$NAME"
  printf 'resource %s %s\n' "$tag" "$ext" > "$d/Contents/Resources/file with space.txt"
  head -c 3000 /dev/zero | tr '\0' "$fill" > "$d/Contents/Resources/sub dir/data.bin"
  ln -s "file with space.txt" "$d/Contents/Resources/link"
  if [ "$tag" = NEW ]; then echo candidate > "$d/Contents/Resources/candidate.txt"; fi
  if [ "$4" = yes ]; then mkdir -p "$d/Contents/_CodeSignature"; echo "old-signature" > "$d/Contents/_CodeSignature/CodeResources"; fi
}
make_unrelated() {   # DIR
  mkdir -p "$1/Contents/MacOS"; echo "other vendor" > "$1/Contents/MacOS/bin"
}

snap() {   # DIR: every entry with type, mode and content hash
  ( cd "$1" && find . -mindepth 1 | LC_ALL=C sort | while IFS= read -r p; do
      if [ -L "$p" ]; then echo "L $p -> $(readlink "$p")"
      elif [ -d "$p" ]; then echo "D $p $(perm_of "$p")"
      else echo "F $p $(perm_of "$p") $(sha256_of < "$p")"; fi
    done )
}

new_case() {   # ID TITLE [fresh]
  CASE_ID="$1"; CASE_TITLE="$2"; CASE_ERRS=""; RUN_N=0; LAST_WHICH=""
  CASE="$(mktemp -d "$TROOT/case-$1.XXXX")"
  ROOT="$CASE/root"; BK="$CASE/backups"; ART="$CASE/art"; HOMED="$CASE/home"; TMPD="$CASE/tmp"; STATE="$CASE/state"
  mkdir -p "$ROOT/Components" "$ROOT/VST3" "$ROOT/CLAP" "$ART/AU" "$ART/VST3" "$ART/CLAP" "$HOMED" "$TMPD" "$STATE"
  make_unrelated "$ROOT/Components/Other Vendor.component"
  make_unrelated "$ROOT/VST3/Other Vendor.vst3"
  make_unrelated "$ROOT/VST3/$NAME Legacy.vst3"          # similar name, must never be touched
  make_unrelated "$ROOT/CLAP/Other Vendor.clap"
  echo "keep me" > "$ROOT/Components/readme.txt"
  if [ "${3:-}" != fresh ]; then
    make_bundle "$ROOT/Components/$NAME.component" OLD component yes
    make_bundle "$ROOT/VST3/$NAME.vst3" OLD vst3 no
    # CLAP not installed before
  fi
  make_bundle "$ART/AU/$NAME.component" NEW component no
  make_bundle "$ART/VST3/$NAME.vst3" NEW vst3 no
  make_bundle "$ART/CLAP/$NAME.clap" NEW clap no
  snap "$ROOT" > "$CASE/root.before"
  printf '\n######## Case %s: %s\n' "$CASE_ID" "$CASE_TITLE"
}

# run_script install|rollback ARGS... ; extra environment for the stubs comes from the array STUB_ENV
STUB_ENV=()
RUN_CWD=""; SCRIPT_OVERRIDE_INSTALL=""; SCRIPT_OVERRIDE_ROLLBACK=""
run_script() {
  local which="$1" script pid; shift
  if [ "$which" = install ]; then script="${SCRIPT_OVERRIDE_INSTALL:-$INSTALL}"; else script="${SCRIPT_OVERRIDE_ROLLBACK:-$ROLLBACK}"; fi
  RUN_N=$((RUN_N + 1)); LAST_WHICH="$which"
  OUT="$CASE/out-$RUN_N-$which.txt"
  : > "$STATE/target.pid"
  ( cd "${RUN_CWD:-$CASE}" && exec env PATH="$STUBS:$ORIG_PATH" HOME="$HOMED" TMPDIR="$TMPD" \
      TL_PLUGIN_ROOT="$ROOT" TL_BACKUP_ROOT="$BK" STUB_STATE="$STATE" ${STUB_ENV[@]+"${STUB_ENV[@]}"} \
      bash "$script" "$@" ) > "$OUT" 2>&1 < /dev/null &
  pid=$!
  echo "$pid" > "$STATE/target.pid"
  wait "$pid"; RC=$?
  printf -- '--- %s %s (exit %s)\n' "$which" "$*" "$RC"
  sed 's/^/    | /' "$OUT"
}

err()   { CASE_ERRS="$CASE_ERRS
    - [run ${RUN_N:-0} ${LAST_WHICH:-setup}] $*"; }
expect_rc()         { [ "$RC" -eq "$1" ] || err "expected exit $1, got $RC"; }
expect_rc_nonzero() { [ "$RC" -ne 0 ] || err "expected a non-zero exit, got 0"; }
expect_success()    { grep -q '^==> SUCCESS' "$OUT" || err "SUCCESS line missing"; }
expect_no_success() { if grep -q 'SUCCESS' "$OUT"; then err "printed SUCCESS although the run failed"; fi; }
expect_root_is()  {   # SNAPSHOT-FILE LABEL
  snap "$ROOT" > "$CASE/root.now"
  if ! cmp -s "$1" "$CASE/root.now"; then
    err "plug-in folders differ from $2:"
    CASE_ERRS="$CASE_ERRS
$(diff "$1" "$CASE/root.now" | sed 's/^/        /' | head -20)"
  fi
}
expect_no_leftovers() {
  local left
  left="$(find "$ROOT" -name ".$NAME*" 2>/dev/null)"
  [ -z "$left" ] || err "staged copies left beside the bundles: $left"
  left="$(find "$TMPD" -maxdepth 1 -name 'tl-m3a-*' 2>/dev/null)"
  [ -z "$left" ] || err "work folders left in TMPDIR: $left"
}
expect_candidate_installed() {
  local e d
  for e in component:Components vst3:VST3 clap:CLAP; do
    d="$ROOT/${e#*:}/$NAME.${e%%:*}"
    grep -q "NEW-${e%%:*}" "$d/Contents/MacOS/$NAME" 2>/dev/null || err "candidate not installed at $d"
  done
}
expect_unrelated_present() {
  local u
  for u in "Components/Other Vendor.component" "VST3/Other Vendor.vst3" "VST3/$NAME Legacy.vst3" "CLAP/Other Vendor.clap" "Components/readme.txt"; do
    [ -e "$ROOT/$u" ] || err "unrelated item missing: $u"
  done
}
expect_no_tl_bundles() {
  local e
  for e in "Components/$NAME.component" "VST3/$NAME.vst3" "CLAP/$NAME.clap"; do
    if [ -e "$ROOT/$e" ]; then err "$e still installed"; fi
  done
}
newest_backup() { ls -1 "$BK" 2>/dev/null | grep -E '^[0-9]{8}-[0-9]{6}$' | LC_ALL=C sort | tail -n 1; }
end_case() {
  if [ -z "$CASE_ERRS" ]; then PASSED=$((PASSED + 1)); printf '>>> PASS %s: %s\n' "$CASE_ID" "$CASE_TITLE"
  else FAILED=$((FAILED + 1)); FAILED_NAMES="$FAILED_NAMES $CASE_ID"; printf '>>> FAIL %s: %s%s\n' "$CASE_ID" "$CASE_TITLE" "$CASE_ERRS"; fi
  STUB_ENV=(); RUN_CWD=""; SCRIPT_OVERRIDE_INSTALL=""; SCRIPT_OVERRIDE_ROLLBACK=""
}
install_ok() {   # install with no failure injected; records the post-install snapshot
  local saved=(${STUB_ENV[@]+"${STUB_ENV[@]}"})
  STUB_ENV=()
  run_script install --artifacts "$ART"
  STUB_ENV=(${saved[@]+"${saved[@]}"})
  if [ "$RC" -ne 0 ]; then err "setup install failed (exit $RC)"; fi
  snap "$ROOT" > "$CASE/root.installed"
}

printf 'Scripts under test: %s\n' "$SD"
printf 'Harness: %s (bash %s, %s)\n' "$HERE" "$BASH_VERSION" "$(uname -s)"

# --- static checks --------------------------------------------------------------------------
printf '\n######## Static checks\n'
for s in "$INSTALL" "$ROLLBACK"; do
  if bash -n "$s"; then echo "  bash -n OK: ${s##*/}"
  else echo "  bash -n FAILED: ${s##*/}"; FAILED=$((FAILED + 1)); FAILED_NAMES="$FAILED_NAMES static-syntax"; fi
done
if grep -q '^# >>> shared helpers' "$INSTALL" && grep -q '^# >>> shared helpers' "$ROLLBACK"; then
  if cmp -s <(sed -n '/^# >>> shared helpers/,/^# <<< shared helpers/p' "$INSTALL") \
            <(sed -n '/^# >>> shared helpers/,/^# <<< shared helpers/p' "$ROLLBACK"); then
    echo "  shared helper block identical in both scripts"
  else echo "  shared helper block DIFFERS between the scripts"; FAILED=$((FAILED + 1)); FAILED_NAMES="$FAILED_NAMES static-shared"; fi
else
  echo "  (no shared helper block in these scripts; check skipped)"
fi
# bash 3.2 (macOS /bin/bash): no associative arrays, mapfile/readarray, case-changing expansions,
# |&, &>>, ;;& fall-through, coproc, ${var@Q}, BASHPID, inherit_errexit
B4='declare -A|local -A|mapfile|readarray|\$\{[A-Za-z_][A-Za-z_0-9]*(\^\^|,,|\^|,)\}|\|&|&>>|;;&|coproc|@Q\}|BASHPID|inherit_errexit'
if grep -nE "$B4" "$INSTALL" "$ROLLBACK"; then
  echo "  bash 4+ constructs found (above)"; FAILED=$((FAILED + 1)); FAILED_NAMES="$FAILED_NAMES static-bash32"
else echo "  no bash 4+ constructs found (pattern check; not a run under bash 3.2)"; fi
if command -v shellcheck >/dev/null 2>&1; then
  if shellcheck -s bash "$INSTALL" "$ROLLBACK"; then echo "  shellcheck OK"; else echo "  shellcheck reported findings (above; informational)"; fi
else echo "  shellcheck not on PATH; skipped"; fi

# --- cases -----------------------------------------------------------------------------------
new_case 1 "happy path install, then rollback restores the originals exactly"
run_script install --artifacts "$ART"
expect_rc 0; expect_success; expect_candidate_installed; expect_unrelated_present; expect_no_leftovers
run_script rollback
expect_rc 0; expect_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 2a "SIGTERM after the VST3 copy beside the target (AU already swapped) -> restored"
STUB_ENV=(STUB_DITTO_KILL_MATCH="$ROOT/VST3/.$NAME.vst3.new-*" STUB_DITTO_KILL_SIG=TERM)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 2b "Ctrl-C (SIGINT to the whole process group) mid-swap (VST3 moved in, not yet verified) -> restored"
STUB_ENV=(STUB_MV_KILL_MATCH="$ROOT/VST3/$NAME.vst3" STUB_MV_KILL_SIG=INT STUB_KILL_GROUP=1)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 2c "SIGTERM during auval (all three swapped) -> restored"
STUB_ENV=(STUB_AUVAL_KILL=TERM)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 2d "SIGHUP while the backup is being written -> nothing installed touched, backup unusable"
STUB_ENV=(STUB_DITTO_KILL_MATCH="$BK/*/$NAME.component" STUB_DITTO_KILL_SIG=HUP)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
STUB_ENV=()
run_script rollback
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"
end_case

new_case 3a "backup copy of one bundle fails -> install aborts before touching installed bundles"
STUB_ENV=(STUB_DITTO_FAIL_MATCH="$BK/*/$NAME.vst3")
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
STUB_ENV=()
run_script rollback
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"
end_case

new_case 3b "hashing fails while the backup manifest is written (no completion marker) -> install aborts"
STUB_ENV=(STUB_SHASUM_FAIL_CONTENT="OLD-vst3")
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
STUB_ENV=()
run_script rollback
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"
end_case

new_case 4 "copy of the VST3 beside the target fails (partial copy) -> restored"
STUB_ENV=(STUB_DITTO_FAIL_MATCH="$ROOT/VST3/.$NAME.vst3.new-*")
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 5a "every hash fails -> no verification passes, nothing installed"
STUB_ENV=(STUB_SHASUM_FAIL=all)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 5b "hash of the installed VST3 is garbage after the swap -> restored"
STUB_ENV=(STUB_SHASUM_FAIL_CONTENT="NEW-vst3" STUB_SHASUM_SKIP=2 STUB_SHASUM_MODE=garbage)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 5c "rollback when hashing fails -> refuses before changing anything"
install_ok
STUB_ENV=(STUB_SHASUM_FAIL=all)
run_script rollback
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.installed" "the installed candidate (unchanged)"; expect_no_leftovers
end_case

new_case 6 "moving the VST3 into place fails -> restored"
STUB_ENV=(STUB_MV_FAIL_MATCH="$ROOT/VST3/$NAME.vst3" STUB_MV_FAIL_TIMES=1)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 7 "signature check of the installed VST3 fails -> restored"
STUB_ENV=(STUB_CODESIGN_VERIFY_FAIL_MATCH="$ROOT/VST3/*" STUB_CODESIGN_VERIFY_FAIL_IF_FILE="Contents/Resources/candidate.txt")
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 8a "auval fails on the candidate -> restored (auval passes on the restored AU)"
STUB_ENV=(STUB_AUVAL_FAIL=first)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 8b "auval fails on the candidate and on the restored AU -> files restored, failure reported"
STUB_ENV=(STUB_AUVAL_FAIL=all)
run_script install --artifacts "$ART"
expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

corrupt_and_rollback() {   # ID TITLE CORRUPTION
  local B old_h new_h
  new_case "$1" "$2"
  install_ok
  B="$(newest_backup)"
  if [ -z "$B" ]; then err "no backup folder found"; end_case; return; fi
  B="$BK/$B"
  echo "--- damaging the backup at $B: $3"
  case "$3" in
    drop-vst3-record) edit_file "$B/backup.txt" '/ vst3 VST3 /d' ;;
    drop-last-line)   edit_file "$B/backup.txt" '$d' ;;
    bad-hash-line)
      if [ -f "$B/$NAME.vst3.sha256" ]; then
        old_h="$(sha256_of < "$B/$NAME.vst3.sha256")"
        edit_file "$B/$NAME.vst3.sha256" '1,/^F /s/ [0-9a-f]\{64\}$/ not-a-hash/'
        new_h="$(sha256_of < "$B/$NAME.vst3.sha256")"
        edit_file "$B/backup.txt" "s/$old_h/$new_h/"     # the record now matches the damaged file
      else echo "    (this backup format has no hash lines to damage)"; fi ;;
    tamper-saved-bundle) printf 'X' >> "$B/$NAME.vst3/Contents/Resources/file with space.txt" ;;
    bad-sig-field)    edit_file "$B/backup.txt" '/ vst3 VST3 /s/unsigned/maybe/' ;;
  esac
  run_script rollback "$B"
  expect_rc_nonzero; expect_no_success; expect_root_is "$CASE/root.installed" "the installed candidate (unchanged)"; expect_no_leftovers
  end_case
}
corrupt_and_rollback 9a "rollback given a manifest missing the VST3 record -> refuses, nothing changed" drop-vst3-record
corrupt_and_rollback 9b "rollback given a manifest without its last line (completion marker) -> refuses" drop-last-line
corrupt_and_rollback 9c "rollback given a bad hash line in a bundle manifest -> refuses" bad-hash-line
corrupt_and_rollback 9d "rollback given a backup whose saved VST3 was altered -> refuses" tamper-saved-bundle
corrupt_and_rollback 9e "rollback given a malformed VST3 record (bad signature field) -> refuses" bad-sig-field

new_case 10 "fresh machine: install, then rollback removes exactly the three bundles" fresh
run_script install --artifacts "$ART"
expect_rc 0; expect_success; expect_candidate_installed; expect_unrelated_present; expect_no_leftovers
run_script rollback
expect_rc 0; expect_success; expect_no_tl_bundles; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 11 "build mode, script called by a relative path from another folder, then rollback"
ORIGIN="$CASE/origin.git"; REPO="$CASE/repo"; mkdir -p "$CASE/scripts" "$CASE/elsewhere/deeper"
cp "$INSTALL" "$ROLLBACK" "$CASE/scripts/"
git init -q --bare "$ORIGIN"
git init -q "$CASE/seed" && (
  cd "$CASE/seed" && git checkout -q -b feature/m3a-analog-models && echo "/build-m3a/" > .gitignore && echo src > README &&
  git add . && git -c user.name=t -c user.email=t@t commit -q -m seed && git remote add origin "$ORIGIN" &&
  git push -q origin feature/m3a-analog-models )
git clone -q -b feature/m3a-analog-models "$ORIGIN" "$REPO"
SHA="$(git -C "$REPO" rev-parse HEAD)"
STUB_ENV=(STUB_CMAKE_ART="$ART")
RUN_CWD="$CASE/elsewhere/deeper"
SCRIPT_OVERRIDE_INSTALL="../../scripts/install-m3a-candidate.sh"
run_script install --commit "$SHA" --repo "$REPO"
expect_rc 0; expect_success; expect_candidate_installed; expect_no_leftovers
SCRIPT_OVERRIDE_ROLLBACK="../../scripts/rollback-m3a-candidate.sh"
run_script rollback
expect_rc 0; expect_success; expect_root_is "$CASE/root.before" "the original"; expect_no_leftovers
end_case

new_case 12 "guarded removal refuses everything but the three Tone Legion Multiband bundles"
if grep -q '^guarded_rm_plugin()' "$ROLLBACK"; then
  GUARD_LIB="$CASE/guard-lib.sh"
  sed -n '/^# >>> shared helpers/,/^# <<< shared helpers/p' "$ROLLBACK" > "$GUARD_LIB"
  GUARD_OUT="$(PATH="$STUBS:$ORIG_PATH" bash -c '
    . "$1"; ROOT="$2"; NAME="Tone Legion Multiband"; FORMATS="AU:component:Components VST3:vst3:VST3 CLAP:clap:CLAP"
    try() { if guarded_rm_plugin "$1" 2>/dev/null; then echo "REMOVED: $1"; else echo "refused: $1"; fi; }
    PLUGIN_ROOT="";  try "$ROOT/VST3/$NAME.vst3"; try ""
    PLUGIN_ROOT="/"; try "/VST3/$NAME.vst3"
    PLUGIN_ROOT="$ROOT"
    try ""; try "$ROOT"; try "$ROOT/VST3"; try "$ROOT/VST3/Other Vendor.vst3"; try "$ROOT/VST3/$NAME Legacy.vst3"
    try "$ROOT/VST3/$NAME.vst3/../Other Vendor.vst3"; try "$ROOT/VST3/.$NAME.vst3.new-x"; try "$ROOT/Components/readme.txt"
    try "$ROOT/CLAP/$NAME.vst3"; try "$ROOT/VST3/$NAME.vst3"
  ' guard "$GUARD_LIB" "$ROOT")"
  printf '%s\n' "$GUARD_OUT" | sed 's/^/    | /'
  [ "$(printf '%s\n' "$GUARD_OUT" | grep -c '^REMOVED')" -eq 1 ] || err "expected exactly one removal"
  printf '%s\n' "$GUARD_OUT" | grep -q "^REMOVED: $ROOT/VST3/$NAME.vst3\$" || err "the VST3 bundle itself was not removed"
  grep -v "/$NAME.vst3" "$CASE/root.before" > "$CASE/root.expected"
  expect_root_is "$CASE/root.expected" "the original minus the Tone Legion VST3"
  end_case
else
  echo "    (these scripts have no guarded removal function)"
  SKIPPED=$((SKIPPED + 1)); printf '>>> SKIP %s: %s\n' "$CASE_ID" "$CASE_TITLE"
  STUB_ENV=()
fi

printf '\n######## Summary: %s passed, %s failed, %s skipped%s\n' "$PASSED" "$FAILED" "$SKIPPED" "${FAILED_NAMES:+ (failed:$FAILED_NAMES)}"
case "$TROOT" in */tl-m3a-tests.*) rm -rf -- "${TROOT:?}" ;; esac
[ "$FAILED" -eq 0 ]
