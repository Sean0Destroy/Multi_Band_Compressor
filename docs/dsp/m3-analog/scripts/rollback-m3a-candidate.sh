#!/bin/bash
# Tone Legion Multiband: put back the plugins saved by install-m3a-candidate.sh, and verify.
#
#   bash rollback-m3a-candidate.sh [BACKUP-DIR]
#   bash rollback-m3a-candidate.sh --check BACKUP-DIR      (validate the backup only; changes nothing)
#
# BACKUP-DIR defaults to the newest backup folder in ~/ToneLegion-plugin-backups. Before anything
# is changed, the whole backup is validated and the rollback refuses to start if any of it is bad:
# backup.txt must be complete (format line first, completion marker last), name an absolute plug-in
# root, and hold exactly one well-formed record for each of the three formats (AU, VST3, CLAP);
# every saved bundle must match its SHA-256 manifest, and every manifest must match the hash and
# entry count in its record. Then, for every format:
#   - present before: the saved bundle is copied back beside the installed one, checked, swapped
#     in, and the installed copy is checked file by file (SHA-256) against the backup manifest; its
#     signature is checked too when the saved copy was signed;
#   - absent before: the candidate's bundle is removed and its absence checked.
# auval then runs if an Audio Unit was present before (exit code must be 0).
# Only the three Tone Legion Multiband bundles are touched. It prints SUCCESS only when every
# check passed, and exits non-zero otherwise with a STATE line saying what is installed. The backup
# is never modified, so the rollback can be run again.
#
# Internal options used by the install script's automatic restore:
#   --only EXT[,EXT]   restore only these formats (component, vst3, clap); all three are still validated
#   --from-install     final line says "Restore complete" instead of SUCCESS
set -Eeuo pipefail
umask 022

START_DIR="$(pwd -P)"
NAME="Tone Legion Multiband"
BACKUP_ROOT="${TL_BACKUP_ROOT:-$HOME/ToneLegion-plugin-backups}"
AU_TYPE="aufx"; AU_SUBTYPE="Tlmb"; AU_MANUFACTURER="Tlgn"
# Format table: artifact subfolder, bundle extension, install subfolder
FORMATS="AU:component:Components VST3:vst3:VST3 CLAP:clap:CLAP"

MODE=restore; FROM_INSTALL=no; ONLY=""; BACKUP=""; PLUGIN_ROOT=""
PHASE=validate           # validate -> restore -> done
STAMP=""; RWORK=""; RESTORED=""; CURRENT=""; HANDLING=no; FINISHED=no; VAL_ERR=""
R_AU_state=""; R_VST3_state=""; R_CLAP_state=""

say()  { printf '\n==> %s\n' "$*"; }

# >>> shared helpers (kept identical in both scripts; the test harness checks this)
fmt_fields() {   # "SUB:ext:Dir" -> F_SUB F_EXT F_DIR
  F_SUB="${1%%:*}"; F_DIR="${1#*:}"; F_EXT="${F_DIR%%:*}"; F_DIR="${F_DIR#*:}"
}
is_sha256() {
  case "$1" in *[!0-9a-f]*) return 1 ;; esac
  [ "${#1}" -eq 64 ]
}
abs_path() {     # make a path absolute against START_DIR (links are not resolved), strip trailing /
  local p="$1"
  case "$p" in /*) ;; *) p="$START_DIR/$p" ;; esac
  while [ "${#p}" -gt 1 ] && [ "${p%/}" != "$p" ]; do p="${p%/}"; done
  printf '%s' "$p"
}
# SHA-256 over every file and symbolic link of a bundle, by relative path: one line per entry,
# written to OUT. Fails (returns 1) on any error: missing or linked folder, a failed or malformed
# hash, a name with a line break, an empty bundle, or a line count that differs from the files found.
tree_manifest() {   # DIR OUT
  local dir="$1" out="$2" p h t n_list n_out nl_names
  if [ -z "$dir" ] || [ -z "$out" ] || [ ! -d "$dir" ] || [ -L "$dir" ]; then return 1; fi
  nl_names="$(cd "$dir" && find . -name '*
*' -print)" || return 1
  if [ -n "$nl_names" ]; then return 1; fi
  ( cd "$dir" && find . \( -type f -o -type l \) -print ) > "$out.unsorted" || return 1
  LC_ALL=C sort "$out.unsorted" > "$out.list" || return 1
  rm -f -- "$out.unsorted"
  : > "$out" || return 1
  while IFS= read -r p; do
    if [ -L "$dir/$p" ]; then
      t="$(readlink "$dir/$p")" || return 1
      printf 'L %s -> %s\n' "$p" "$t" >> "$out" || return 1
    else
      h="$(shasum -a 256 < "$dir/$p")" || return 1
      h="${h%% *}"
      is_sha256 "$h" || return 1
      printf 'F %s %s\n' "$p" "$h" >> "$out" || return 1
    fi
  done < "$out.list"
  n_list=$(( $(wc -l < "$out.list") )); n_out=$(( $(wc -l < "$out") ))
  rm -f -- "$out.list"
  if [ "$n_list" -le 0 ] || [ "$n_list" -ne "$n_out" ]; then return 1; fi
  return 0
}
same_manifest() {   # FILE FILE: both exist, are non-empty and identical
  if [ ! -s "$1" ] || [ ! -s "$2" ]; then return 1; fi
  cmp -s -- "$1" "$2"
}
file_sha256() {     # FILE -> prints the hash; fails unless a well-formed hash was produced
  local h
  h="$(shasum -a 256 < "$1")" || return 1
  h="${h%% *}"
  is_sha256 "$h" || return 1
  printf '%s' "$h"
}
# Removes one of the three Tone Legion Multiband bundles, or a staged copy of one beside it, and
# refuses anything else (empty variables, other plugins, other folders).
guarded_rm_plugin() {   # PATH
  local p="$1" base parent f ok=no F_SUB F_EXT F_DIR
  if [ -z "$p" ] || [ -z "$PLUGIN_ROOT" ] || [ "$PLUGIN_ROOT" = "/" ]; then
    printf '  refusing to remove "%s" (empty path or plug-in root)\n' "$p" >&2; return 1
  fi
  base="${p##*/}"; parent="${p%/*}"
  for f in $FORMATS; do
    fmt_fields "$f"
    if [ "$parent" = "$PLUGIN_ROOT/$F_DIR" ]; then
      case "$base" in
        "$NAME.$F_EXT"|".$NAME.$F_EXT.new-"[0-9]*|".$NAME.$F_EXT.restore-"[0-9]*) ok=yes ;;
      esac
    fi
  done
  if [ "$ok" != yes ]; then printf '  refusing to remove "%s" (not a Tone Legion Multiband bundle)\n' "$p" >&2; return 1; fi
  sudo rm -rf -- "$p" || return 1
  if [ -e "$p" ] || [ -L "$p" ]; then return 1; fi
  return 0
}
# <<< shared helpers

restore_tmp() { printf '%s' "$PLUGIN_ROOT/$1/.$NAME.$2.restore-$STAMP-$$"; }   # DIR EXT
in_scope() { [ -z "$ONLY" ] && return 0; case ",$ONLY," in *",$1,"*) return 0 ;; esac; return 1; }

cleanup_work() {
  if [ -n "$RWORK" ] && [ -d "$RWORK" ]; then
    case "$RWORK" in */tl-m3a-rollback.*) rm -rf -- "$RWORK" ;; esac
  fi
  return 0
}
remove_restore_copies() {
  local f tmp F_SUB F_EXT F_DIR
  if [ -z "$STAMP" ] || [ -z "$PLUGIN_ROOT" ]; then return 0; fi
  for f in $FORMATS; do
    fmt_fields "$f"
    tmp="$(restore_tmp "$F_DIR" "$F_EXT")"
    if [ -e "$tmp" ] || [ -L "$tmp" ]; then
      guarded_rm_plugin "$tmp" || echo "  could not remove the restore copy $tmp" >&2
    fi
  done
  return 0
}

rb_fail() {   # MESSAGE EXIT-CODE
  local msg="$1" code="${2:-1}" f pending="" F_SUB F_EXT F_DIR
  if [ "$HANDLING" = yes ]; then exit "$code"; fi
  HANDLING=yes
  trap '' INT TERM HUP
  trap - ERR
  set +e
  printf '\nROLLBACK FAILED: %s\n' "$msg" >&2
  if [ "$PHASE" = restore ]; then
    remove_restore_copies
    for f in $FORMATS; do
      fmt_fields "$f"
      if in_scope "$F_EXT"; then
        case ",$RESTORED," in *",$F_EXT,"*) ;; *) pending="${pending:+$pending,}$F_EXT" ;; esac
      fi
    done
    if [ "$CURRENT" = auval ]; then
      printf 'STATE: every bundle in scope (%s) is restored and verified file by file, but auval rejected the restored Audio Unit.\n' "${RESTORED:-none}" >&2
    else
      printf 'STATE: restored and verified: %s. Not restored: %s' "${RESTORED:-none}" "${pending:-none}" >&2
      if [ -n "$CURRENT" ]; then printf ' (it stopped while restoring %s, which may be missing or still the candidate)' "$CURRENT" >&2; fi
      printf '.\n' >&2
    fi
    printf 'The backup at %s is unchanged; fix the cause and run the rollback again.\n' "$BACKUP" >&2
  else
    printf 'STATE: nothing was changed.\n' >&2
  fi
  cleanup_work
  exit "$code"
}
die() { rb_fail "$*" 1; }
on_err() {
  local rc="$1" line="$2"
  if [ "${BASH_SUBSHELL:-0}" -ne 0 ]; then return 0; fi
  rb_fail "unexpected error (exit $rc) at line $line of rollback-m3a-candidate.sh" 1
}
on_exit() {
  local rc=$?
  if [ "$FINISHED" != yes ] && [ "$HANDLING" != yes ]; then rb_fail "stopped unexpectedly (exit $rc)" 1; fi
  cleanup_work
}
trap 'on_err $? $LINENO' ERR
trap 'rb_fail "interrupted (INT)" 130' INT
trap 'rb_fail "interrupted (TERM)" 143' TERM
trap 'rb_fail "interrupted (HUP)" 129' HUP
trap on_exit EXIT

# --- Backup validation (nothing is changed here) ----------------------------------------------
verr() { VAL_ERR="$*"; return 1; }
manifest_line_ok() {
  case "$1" in
    "F ./"?*" "*) is_sha256 "${1##* }" ;;
    "L ./"?*" -> "*) return 0 ;;
    *) return 1 ;;
  esac
}
validate_backup() {   # BACKUP-DIR; sets PLUGIN_ROOT and R_<SUB>_{state,sig,hash,count}
  local b="$1" m line n=0 complete=0 roots=0 kind sub ext dir state sig hash count extra v ok f
  local saved mf h lines bad F_SUB F_EXT F_DIR
  m="$b/backup.txt"
  [ -d "$b" ] || { verr "$b is not a folder"; return 1; }
  if [ ! -f "$m" ] || [ -L "$m" ]; then
    if [ -e "$b/backup.txt.partial" ]; then verr "incomplete backup: backup.txt was never finished (only backup.txt.partial)"
    else verr "no backup.txt: not a backup made by install-m3a-candidate.sh"; fi
    return 1
  fi
  [ -s "$m" ] || { verr "backup.txt is empty"; return 1; }
  [ "$(tail -c 1 "$m" | od -An -tx1 | tr -d ' \n')" = "0a" ] || { verr "backup.txt does not end with a complete line"; return 1; }
  R_AU_state=""; R_VST3_state=""; R_CLAP_state=""; PLUGIN_ROOT=""
  while IFS= read -r line; do
    n=$((n + 1))
    if [ "$complete" -eq 1 ]; then verr "backup.txt line $n: text after the completion marker"; return 1; fi
    if [ "$n" -eq 1 ]; then
      [ "$line" = "format tl-m3a-backup 2" ] || { verr "backup.txt line 1 is not 'format tl-m3a-backup 2' (made by an older install script, or damaged)"; return 1; }
      continue
    fi
    case "$line" in
      "created "*)
        printf '%s' "${line#created }" | grep -Eq '^[0-9]{8}-[0-9]{6}$' || { verr "backup.txt line $n: bad created time"; return 1; } ;;
      "installing "?*) ;;
      "plugin_root "*)
        roots=$((roots + 1))
        PLUGIN_ROOT="${line#plugin_root }"
        case "$PLUGIN_ROOT" in /?*) ;; *) verr "backup.txt line $n: plugin_root is not an absolute folder"; return 1 ;; esac ;;
      "record "*)
        kind=""; sub=""; ext=""; dir=""; state=""; sig=""; hash=""; count=""; extra=""
        read -r kind sub ext dir state sig hash count extra <<< "$line" || true
        [ -z "$extra" ] && [ -n "$count" ] || { verr "backup.txt line $n: record does not have 7 fields"; return 1; }
        ok=no
        for f in $FORMATS; do
          fmt_fields "$f"
          if [ "$sub" = "$F_SUB" ] && [ "$ext" = "$F_EXT" ] && [ "$dir" = "$F_DIR" ]; then ok=yes; fi
        done
        [ "$ok" = yes ] || { verr "backup.txt line $n: unknown format record '$sub $ext $dir'"; return 1; }
        v="R_${sub}_state"
        [ -z "${!v}" ] || { verr "backup.txt line $n: second record for $sub"; return 1; }
        case "$state" in
          present)
            case "$sig" in signed|unsigned) ;; *) verr "backup.txt line $n: signature state '$sig' is not signed or unsigned"; return 1 ;; esac
            is_sha256 "$hash" || { verr "backup.txt line $n: manifest hash is not a SHA-256"; return 1; }
            case "$count" in ''|0*|*[!0-9]*) verr "backup.txt line $n: entry count is not a positive number"; return 1 ;; esac ;;
          absent)
            [ "$sig" = "-" ] && [ "$hash" = "-" ] && [ "$count" = "0" ] || { verr "backup.txt line $n: malformed absent record"; return 1; } ;;
          *) verr "backup.txt line $n: state '$state' is not present or absent"; return 1 ;;
        esac
        printf -v "R_${sub}_state" '%s' "$state"
        printf -v "R_${sub}_sig" '%s' "$sig"
        printf -v "R_${sub}_hash" '%s' "$hash"
        printf -v "R_${sub}_count" '%s' "$count" ;;
      "complete 3") complete=1 ;;
      *) verr "backup.txt line $n: unexpected line"; return 1 ;;
    esac
  done < "$m"
  [ "$complete" -eq 1 ] || { verr "incomplete backup: backup.txt has no completion marker on its last line"; return 1; }
  [ "$roots" -eq 1 ] || { verr "backup.txt must have exactly one plugin_root line"; return 1; }
  [ "$PLUGIN_ROOT" != "/" ] || { verr "plugin_root must not be /"; return 1; }
  for f in $FORMATS; do
    fmt_fields "$f"
    v="R_${F_SUB}_state"; state="${!v}"
    [ -n "$state" ] || { verr "backup.txt has no record for $F_SUB"; return 1; }
    saved="$b/$NAME.$F_EXT"; mf="$saved.sha256"
    if [ "$state" = present ]; then
      v="R_${F_SUB}_hash"; hash="${!v}"; v="R_${F_SUB}_count"; count="${!v}"
      if [ ! -d "$saved" ] || [ -L "$saved" ]; then verr "the backup lacks $NAME.$F_EXT"; return 1; fi
      if [ ! -f "$mf" ] || [ -L "$mf" ]; then verr "the backup lacks the manifest $NAME.$F_EXT.sha256"; return 1; fi
      h="$(file_sha256 "$mf")" || { verr "could not hash $NAME.$F_EXT.sha256"; return 1; }
      [ "$h" = "$hash" ] || { verr "$NAME.$F_EXT.sha256 does not match the hash in its record"; return 1; }
      lines=$(( $(wc -l < "$mf") ))
      [ "$lines" -eq "$count" ] || { verr "$NAME.$F_EXT.sha256 has $lines entries, its record says $count"; return 1; }
      bad=0
      while IFS= read -r line; do
        manifest_line_ok "$line" || { bad=1; break; }
      done < "$mf"
      [ "$bad" -eq 0 ] || { verr "$NAME.$F_EXT.sha256 has a malformed line"; return 1; }
      tree_manifest "$saved" "$RWORK/check-$F_EXT" || { verr "could not compute the SHA-256 manifest of the saved $NAME.$F_EXT"; return 1; }
      same_manifest "$mf" "$RWORK/check-$F_EXT" || { verr "the saved $NAME.$F_EXT does not match its manifest (damaged backup)"; return 1; }
    else
      if [ -e "$saved" ] || [ -L "$saved" ]; then verr "the record says $NAME.$F_EXT was absent, but the backup holds one"; return 1; fi
    fi
  done
  return 0
}

# --- Arguments ---------------------------------------------------------------------------------
while [ $# -gt 0 ]; do
  case "$1" in
    --check)        MODE=check; shift ;;
    --from-install) FROM_INSTALL=yes; shift ;;
    --only)
      [ $# -ge 2 ] || die "--only needs a list (component,vst3,clap)"
      ONLY="$2"; shift 2
      [ -n "$ONLY" ] || die "--only needs a list (component,vst3,clap)"
      for e in $(printf '%s' "$ONLY" | tr ',' ' '); do
        case "$e" in component|vst3|clap) ;; *) die "--only: unknown format '$e'" ;; esac
      done ;;
    -h|--help) awk 'NR > 1 && /^#/ { print; next } NR > 1 { exit }' "$0"; FINISHED=yes; exit 0 ;;
    -*) die "unknown option: $1" ;;
    *)  [ -z "$BACKUP" ] || die "give only one backup folder"; BACKUP="$1"; shift ;;
  esac
done

if [ -z "$BACKUP" ]; then
  [ "$MODE" = restore ] || die "--check needs a backup folder"
  [ -n "$BACKUP_ROOT" ] || die "the backup root is empty"
  BACKUP_ROOT="$(abs_path "$BACKUP_ROOT")"
  [ -d "$BACKUP_ROOT" ] || die "no backups in $BACKUP_ROOT"
  newest="$(ls -1 "$BACKUP_ROOT" | grep -E '^[0-9]{8}-[0-9]{6}$' | LC_ALL=C sort | tail -n 1)" || newest=""
  [ -n "$newest" ] || die "no backups in $BACKUP_ROOT"
  BACKUP="$BACKUP_ROOT/$newest"
  AUTO_PICKED=yes
fi
BACKUP="$(abs_path "$BACKUP")"

RWORK="$(mktemp -d "${TMPDIR:-/tmp}/tl-m3a-rollback.XXXXXX")" || die "could not create a work folder"
if ! validate_backup "$BACKUP"; then
  if [ "${AUTO_PICKED:-no}" = yes ]; then
    die "the newest backup, $BACKUP, is not usable: $VAL_ERR. To use an older backup, pass its folder explicitly."
  fi
  die "the backup at $BACKUP is not usable: $VAL_ERR"
fi
if [ "$MODE" = check ]; then
  echo "  backup manifest complete and verified: $BACKUP (AU $R_AU_state, VST3 $R_VST3_state, CLAP $R_CLAP_state)"
  FINISHED=yes
  cleanup_work
  exit 0
fi

if pgrep -if 'cubase|nuendo|logic pro|ableton|reaper|studio one|bitwig' >/dev/null 2>&1; then
  die "a DAW is running; quit it first"
fi
STAMP="$(date +%Y%m%d-%H%M%S)"
for f in $FORMATS; do
  fmt_fields "$f"
  tmp="$(restore_tmp "$F_DIR" "$F_EXT")"
  if [ -e "$tmp" ] || [ -L "$tmp" ]; then die "$tmp already exists"; fi
done

say "Restoring from $BACKUP"
sudo -v || die "administrator password needed to write $PLUGIN_ROOT"
PHASE=restore
au_restored=no
for f in $FORMATS; do
  fmt_fields "$f"
  in_scope "$F_EXT" || continue
  CURRENT="$F_EXT"
  v="R_${F_SUB}_state"; state="${!v}"
  v="R_${F_SUB}_sig"; sig="${!v}"
  dest="$PLUGIN_ROOT/$F_DIR/$NAME.$F_EXT"
  if [ "$state" = present ]; then
    saved="$BACKUP/$NAME.$F_EXT"
    tmp="$(restore_tmp "$F_DIR" "$F_EXT")"
    sudo mkdir -p "$PLUGIN_ROOT/$F_DIR" || die "could not create $PLUGIN_ROOT/$F_DIR"
    sudo ditto "$saved" "$tmp" || die "could not copy $NAME.$F_EXT back"
    tree_manifest "$tmp" "$RWORK/tmp-$F_EXT" || die "could not compute the SHA-256 manifest of the copied $NAME.$F_EXT"
    same_manifest "$saved.sha256" "$RWORK/tmp-$F_EXT" || die "the restored copy of $NAME.$F_EXT does not match the backup"
    if [ -e "$dest" ] || [ -L "$dest" ]; then
      guarded_rm_plugin "$dest" || die "could not remove $dest"
    fi
    sudo mv -- "$tmp" "$dest" || die "could not move $NAME.$F_EXT into place"
    tree_manifest "$dest" "$RWORK/dest-$F_EXT" || die "could not compute the SHA-256 manifest of the restored $dest"
    same_manifest "$saved.sha256" "$RWORK/dest-$F_EXT" || die "restored $dest does not match the backup"
    if [ "$sig" = signed ]; then
      codesign --verify --deep --strict "$dest" || die "restored $dest: signature does not verify"
    fi
    if [ "$F_EXT" = component ]; then au_restored=yes; fi
    echo "  restored and verified: $dest ($sig)"
  else
    if [ -e "$dest" ] || [ -L "$dest" ]; then guarded_rm_plugin "$dest" || die "could not remove $dest"; fi
    if [ -e "$dest" ] || [ -L "$dest" ]; then die "$dest is still there"; fi
    echo "  removed (was not installed before): $dest"
  fi
  RESTORED="${RESTORED:+$RESTORED,}$F_EXT"
  CURRENT=""
done

if in_scope component; then
  killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true   # not running is fine
fi
if [ "$au_restored" = yes ]; then
  say "Running auval on the restored Audio Unit"
  CURRENT=auval
  auval -v "$AU_TYPE" "$AU_SUBTYPE" "$AU_MANUFACTURER" > "$RWORK/auval-rollback.log" 2>&1 \
    || { cat "$RWORK/auval-rollback.log" >&2 || true; die "auval returned an error on the restored Audio Unit (its output is above)"; }
  CURRENT=""
  echo "  auval exit 0"
fi

PHASE=done
FINISHED=yes
trap - ERR INT TERM HUP
cleanup_work
if [ "$FROM_INSTALL" = yes ]; then
  say "Restore complete: $RESTORED restored from $BACKUP and verified."
else
  say "SUCCESS: the plugins from $BACKUP are back in place and verified."
  echo "Quit and reopen Cubase."
fi
