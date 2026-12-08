#!/bin/bash
# Logic test of the candidate install and rollback scripts on any Unix with bash (Linux CI, a Mac).
# The macOS tools they call (codesign, auval, ditto, plutil, lipo, shasum, sudo, pgrep, killall,
# uname) are replaced by small stand-ins on PATH, and the plugin and backup folders by temporary
# ones (TL_PLUGIN_ROOT, TL_BACKUP_ROOT). This exercises the scripts' own decisions: validate before
# touching anything, verified backup, swap, verification, automatic restore on failure, rollback.
# It is NOT evidence that the real macOS tools, signing or a DAW behave as expected.
#
#   bash docs/integration/scripts/test-install-rollback.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SCRIPTS="$(cd "$HERE/../../dsp/m3-analog/scripts" && pwd)"
NAME="Tone Legion Multiband"
T="$(mktemp -d "${TMPDIR:-/tmp}/tl-install-test.XXXXXX")"
trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok()   { echo "  PASS  $*"; pass=$((pass + 1)); }
bad()  { echo "  FAIL  $*"; fail=$((fail + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1"; fi; }

# --- stand-ins for the macOS tools ---------------------------------------------------------
BIN="$T/bin"; mkdir -p "$BIN"
mk() { printf '#!/bin/bash\n%s\n' "$2" > "$BIN/$1"; chmod +x "$BIN/$1"; }
mk uname    'if [ "${1:-}" = -m ]; then echo arm64; else /usr/bin/env -i /bin/uname "$@"; fi'
mk codesign 'for a in "$@"; do last="$a"; done; if [ -n "${TL_FAKE_BADSIG:-}" ] && [ -f "$last/BADSIG" ]; then exit 1; fi; exit 0'
# auval fails only for the build named in TL_FAKE_AUVAL_REJECT (read from the installed AU's binary)
mk auval    'f="$TL_PLUGIN_ROOT/Components/Tone Legion Multiband.component/Contents/MacOS/Tone Legion Multiband"; if [ -n "${TL_FAKE_AUVAL_REJECT:-}" ] && grep -q "$TL_FAKE_AUVAL_REJECT" "$f" 2>/dev/null; then exit 1; fi; exit 0'
mk ditto    'mkdir -p "$(dirname "$2")"; cp -a "$1" "$2"'
mk plutil   'case "$1" in -lint) [ -f "$2" ] ;; -extract) [ "$2" = CFBundleExecutable ] && cat "${@: -1}" | sed -n "s/^exe=//p" || echo 1.0 ;; esac'
mk lipo     'echo arm64'
mk file     'echo "Mach-O 64-bit bundle arm64"'
mk shasum   'shift 2; sha256sum "$@"'
mk sudo     'if [ "${1:-}" = -v ]; then exit 0; fi; exec "$@"'
mk pgrep    'exit 1'
mk killall  'exit 0'
mk git      'exit 0'
export PATH="$BIN:$PATH"

# A fake bundle: Info.plist (read by the plutil stand-in), the executable, a link, a payload.
bundle() {   # dir tag
  mkdir -p "$1/Contents/MacOS" "$1/Contents/Resources"
  printf 'exe=%s\n' "$NAME" > "$1/Contents/Info.plist"
  printf 'binary %s\n' "$2" > "$1/Contents/MacOS/$NAME"
  printf 'payload %s\n' "$2" > "$1/Contents/Resources/data"
  ln -s "MacOS/$NAME" "$1/Contents/current"
}
artifacts() {   # dir tag
  bundle "$1/AU/$NAME.component" "$2"; bundle "$1/VST3/$NAME.vst3" "$2"; bundle "$1/CLAP/$NAME.clap" "$2"
}
tree() { ( cd "$1" && find . \( -type f -o -type l \) | LC_ALL=C sort | while IFS= read -r p; do
           if [ -L "$p" ]; then echo "L $p $(readlink "$p")"; else echo "F $p $(sha256sum "$p" | cut -d' ' -f1)"; fi; done ); }
installed() {   # root -> one manifest of all three formats (or "absent")
  for d in Components/"$NAME".component VST3/"$NAME".vst3 CLAP/"$NAME".clap; do
    echo "== $d"; if [ -e "$1/$d" ]; then tree "$1/$d"; else echo absent; fi
  done
}
run_install() { HOME="$T/home" TL_PLUGIN_ROOT="$1" TL_BACKUP_ROOT="$2" bash "$SCRIPTS/install-m3a-candidate.sh" --artifacts "$3" > "$T/last.log" 2>&1; }
run_rollback() { HOME="$T/home" TL_BACKUP_ROOT="$2" bash "$SCRIPTS/rollback-m3a-candidate.sh" ${3:+"$3"} > "$T/last.log" 2>&1; }
newest() { ls -1 "$1" | LC_ALL=C sort | tail -n 1; }
mkdir -p "$T/home"

echo "1. Nothing installed before: install, then roll back to nothing"
R="$T/s1/plugins"; B="$T/s1/backups"; A="$T/s1/art"; mkdir -p "$R"; artifacts "$A" new
check "install exits 0" 'run_install "$R" "$B" "$A"'
check "installed bundles equal the artifacts" '[ "$(tree "$R/Components/$NAME.component")" = "$(tree "$A/AU/$NAME.component")" ] && [ "$(tree "$R/VST3/$NAME.vst3")" = "$(tree "$A/VST3/$NAME.vst3")" ] && [ "$(tree "$R/CLAP/$NAME.clap")" = "$(tree "$A/CLAP/$NAME.clap")" ]'
check "backup records three absent formats" '[ "$(grep -c "^absent " "$B/$(newest "$B")/backup.txt")" = 3 ]'
check "rollback exits 0" 'run_rollback "$R" "$B"'
check "rollback leaves nothing installed" '[ ! -e "$R/Components/$NAME.component" ] && [ ! -e "$R/VST3/$NAME.vst3" ] && [ ! -e "$R/CLAP/$NAME.clap" ]'

echo "2. An older build installed: install over it, then roll back"
R="$T/s2/plugins"; B="$T/s2/backups"; A="$T/s2/art"
artifacts "$T/s2/old" old
mkdir -p "$R/Components" "$R/VST3" "$R/CLAP"
cp -a "$T/s2/old/AU/$NAME.component" "$R/Components/"; cp -a "$T/s2/old/VST3/$NAME.vst3" "$R/VST3/"; cp -a "$T/s2/old/CLAP/$NAME.clap" "$R/CLAP/"
before="$(installed "$R")"; artifacts "$A" new
check "install exits 0" 'run_install "$R" "$B" "$A"'
check "the new build is installed" '[ "$(tree "$R/VST3/$NAME.vst3")" = "$(tree "$A/VST3/$NAME.vst3")" ]'
check "the backup equals the old install" '[ "$(tree "$B/$(newest "$B")/$NAME.vst3")" = "$(tree "$T/s2/old/VST3/$NAME.vst3")" ]'
check "rollback exits 0" 'run_rollback "$R" "$B"'
check "rollback restores the old install exactly" '[ "$(installed "$R")" = "$before" ]'
check "a second rollback is harmless" 'run_rollback "$R" "$B" && [ "$(installed "$R")" = "$before" ]'

echo "3. auval fails after the swap: the old install comes back on its own"
R="$T/s3/plugins"; B="$T/s3/backups"; A="$T/s3/art"
mkdir -p "$R/Components" "$R/VST3" "$R/CLAP"
cp -a "$T/s2/old/AU/$NAME.component" "$R/Components/"; cp -a "$T/s2/old/VST3/$NAME.vst3" "$R/VST3/"; cp -a "$T/s2/old/CLAP/$NAME.clap" "$R/CLAP/"
before="$(installed "$R")"; artifacts "$A" new
check "install exits 1" '! TL_FAKE_AUVAL_REJECT=new run_install "$R" "$B" "$A"'
check "it says it restored the backup" 'grep -q "previous plugins are restored and verified" "$T/last.log" || { grep -q "RESTORE ALSO FAILED" "$T/last.log" && false; }'
check "the old install is back exactly" '[ "$(installed "$R")" = "$before" ]'

echo "4. A build that fails validation: nothing installed is touched"
R="$T/s4/plugins"; B="$T/s4/backups"; A="$T/s4/art"
mkdir -p "$R/VST3"; cp -a "$T/s2/old/VST3/$NAME.vst3" "$R/VST3/"; before="$(installed "$R")"
artifacts "$A" new; touch "$A/CLAP/$NAME.clap/BADSIG"
check "install exits 1 on a bad signature" '! TL_FAKE_BADSIG=1 run_install "$R" "$B" "$A"'
check "the failure is in validation, before any backup" '[ ! -d "$B" ] || [ -z "$(ls -A "$B")" ]'
check "the install is untouched" '[ "$(installed "$R")" = "$before" ]'
rm -rf "$A"; artifacts "$A" new; rm -rf "$A/AU"
check "install exits 1 when a format is missing" '! run_install "$R" "$B" "$A"'
check "the install is still untouched" '[ "$(installed "$R")" = "$before" ]'

echo
echo "install/rollback logic test: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
