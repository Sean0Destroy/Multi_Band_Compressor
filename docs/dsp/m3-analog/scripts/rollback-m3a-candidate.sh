#!/bin/bash
# Tone Legion Multiband: put back the plugins saved by install-m3a-candidate.sh, and verify.
#
#   bash rollback-m3a-candidate.sh [BACKUP-DIR]
#
# BACKUP-DIR defaults to the newest folder in ~/ToneLegion-plugin-backups. For every format the
# backup recorded:
#   - present before: the saved bundle is copied back beside the installed one, swapped in, and
#     the installed copy is checked file by file (SHA-256) against the backup; its signature is
#     checked too when the saved copy was signed;
#   - absent before: the candidate's bundle is removed and its absence checked.
# auval then runs if an Audio Unit was present before (exit code must be 0).
# It prints SUCCESS only when every check passed, and exits 1 otherwise. The backup is never
# modified, so the rollback can be run again.
set -euo pipefail
umask 022

NAME="Tone Legion Multiband"
BACKUP_ROOT="${TL_BACKUP_ROOT:-$HOME/ToneLegion-plugin-backups}"
AU_TYPE="aufx"; AU_SUBTYPE="Tlmb"; AU_MANUFACTURER="Tlgn"

say()  { printf '\n==> %s\n' "$*"; }
die()  { printf '\nROLLBACK FAILED: %s\n' "$*" >&2; exit 1; }

tree_manifest() {
  ( cd "$1" && find . \( -type f -o -type l \) | LC_ALL=C sort | while IFS= read -r p; do
      if [ -L "$p" ]; then printf 'L %s -> %s\n' "$p" "$(readlink "$p")"
      else printf 'F %s %s\n' "$p" "$(shasum -a 256 "$p" | cut -d' ' -f1)"; fi
    done )
}
same_tree() { [ "$(tree_manifest "$1")" = "$(tree_manifest "$2")" ]; }

if [ $# -ge 1 ]; then BACKUP="$1"
else
  [ -d "$BACKUP_ROOT" ] || die "no backups in $BACKUP_ROOT"
  BACKUP="$BACKUP_ROOT/$(ls -1 "$BACKUP_ROOT" | LC_ALL=C sort | tail -n 1)"
fi
[ -f "$BACKUP/backup.txt" ] || die "$BACKUP is not a backup made by install-m3a-candidate.sh"
PLUGIN_ROOT="$(sed -n 's/^plugin_root //p' "$BACKUP/backup.txt")"
[ -n "$PLUGIN_ROOT" ] || die "backup.txt has no plugin_root line"
if pgrep -if 'cubase|nuendo|logic pro|ableton|reaper|studio one|bitwig' >/dev/null 2>&1; then
  die "a DAW is running; quit it first"
fi

say "Restoring from $BACKUP"
sudo -v || die "administrator password needed to write $PLUGIN_ROOT"
STAMP="$(date +%Y%m%d-%H%M%S)"
au_before=no
while read -r state ext dir sig; do
  case "$state" in present|absent) ;; *) continue ;; esac
  dest="$PLUGIN_ROOT/$dir/$NAME.$ext"
  if [ "$state" = present ]; then
    saved="$BACKUP/$NAME.$ext"
    [ -d "$saved" ] || die "the backup lacks $NAME.$ext"
    tmp="$PLUGIN_ROOT/$dir/.$NAME.$ext.restore-$STAMP"
    sudo mkdir -p "$PLUGIN_ROOT/$dir" || die "could not create $PLUGIN_ROOT/$dir"
    sudo ditto "$saved" "$tmp" || die "could not copy $NAME.$ext back"
    same_tree "$saved" "$tmp" || die "the restored copy of $NAME.$ext does not match the backup"
    sudo rm -rf "$dest" || die "could not remove $dest"
    sudo mv "$tmp" "$dest" || die "could not move $NAME.$ext into place"
    same_tree "$saved" "$dest" || die "restored $dest does not match the backup"
    if [ "$sig" = signed ]; then
      codesign --verify --deep --strict "$dest" || die "restored $dest: signature does not verify"
    fi
    if [ "$ext" = component ]; then au_before=yes; fi
    echo "  restored and verified: $dest ($sig)"
  else
    if [ -e "$dest" ]; then sudo rm -rf "$dest" || die "could not remove $dest"; fi
    [ ! -e "$dest" ] || die "$dest is still there"
    echo "  removed (was not installed before): $dest"
  fi
done < "$BACKUP/backup.txt"

killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true   # not running is fine
if [ "$au_before" = yes ]; then
  say "Running auval on the restored Audio Unit"
  auval -v "$AU_TYPE" "$AU_SUBTYPE" "$AU_MANUFACTURER" > "$BACKUP/auval-rollback.log" 2>&1 \
    || die "auval returned an error on the restored Audio Unit (log: $BACKUP/auval-rollback.log)"
  echo "  auval exit 0"
fi

say "SUCCESS: the plugins from $BACKUP are back in place and verified."
echo "Quit and reopen Cubase."
