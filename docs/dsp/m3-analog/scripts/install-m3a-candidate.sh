#!/bin/bash
# Tone Legion Multiband M3-A candidate: build, validate, back up, install, verify (Apple Silicon Mac).
#
# Prepared for review (M3-A corrections, section E; made transaction-safe in C7). Not run on the
# owner's Mac by Claude. Run it yourself, from Terminal, with bash:
#
#   bash install-m3a-candidate.sh --commit <sha> [--repo DIR] [--branch NAME] [--artifacts DIR]
#
#   --commit SHA     required unless --artifacts is given: the build must be exactly this commit
#   --repo DIR       clone to use (default ~/Developer/Multi_Band_Compressor; cloned if missing)
#   --branch NAME    default feature/m3a-analog-models
#   --artifacts DIR  skip the build and install these already built bundles
#                    (DIR/AU/*.component, DIR/VST3/*.vst3, DIR/CLAP/*.clap)
#
# Only these three bundles are ever changed; nothing else in the plug-in folders is touched:
#   /Library/Audio/Plug-Ins/Components/Tone Legion Multiband.component
#   /Library/Audio/Plug-Ins/VST3/Tone Legion Multiband.vst3
#   /Library/Audio/Plug-Ins/CLAP/Tone Legion Multiband.clap
#
# What it does, in order. Nothing installed is touched before step 5.
#   1. Checks the tools and that no DAW is running.
#   2. Builds the three formats from the exact commit (or takes --artifacts).
#   3. Validates every built bundle in a staging copy: structure, Info.plist, arm64 binary, ad-hoc
#      signature applied and verified (codesign --verify --deep --strict), SHA-256 tree manifest.
#   4. Backs up the installed bundles to a timestamped folder with a SHA-256 manifest of every file
#      and link, and a backup.txt whose last line is a completion marker. The backup is then checked
#      by the rollback script's own validator (rollback --check); installing starts only if it passes.
#   5. For each bundle: copies it beside the installed one, verifies the copy, records the format in
#      a journal, swaps it in, and verifies the installed copy and its signature.
#   6. Refreshes the Audio Unit cache and runs auval; its exit code must be 0.
# Any failure or interruption (Ctrl-C, TERM, HUP) during step 5 or 6 restores exactly the formats
# in the journal from the backup, verifies the restore, removes staged copies, and exits non-zero.
# SUCCESS is printed only when every step passed. Undo later with rollback-m3a-candidate.sh.
#
# Exit codes: 0 success; 1 failed (the STATE line says what is installed); 2 failed and the
# automatic restore also failed (run the rollback); 129/130/143 interrupted by HUP/INT/TERM (the
# STATE line says what is installed).
set -Eeuo pipefail
umask 022

# --- Paths that must be resolved before anything changes directory --------------------------
START_DIR="$(pwd -P)"
case "${BASH_SOURCE[0]}" in */*) _script_dir="${BASH_SOURCE[0]%/*}" ;; *) _script_dir="." ;; esac
SCRIPT_DIR="$(cd "$_script_dir" && pwd -P)" || { printf '\nFAILED: cannot resolve the folder of this script\n' >&2; exit 1; }
ROLLBACK="$SCRIPT_DIR/rollback-m3a-candidate.sh"

NAME="Tone Legion Multiband"
REPO_URL="https://github.com/Sean0Destroy/Multi_Band_Compressor.git"
REPO_DIR="$HOME/Developer/Multi_Band_Compressor"
BRANCH="feature/m3a-analog-models"
COMMIT=""
ARTIFACTS=""
PLUGIN_ROOT="${TL_PLUGIN_ROOT:-/Library/Audio/Plug-Ins}"     # override only for dry tests
BACKUP_ROOT="${TL_BACKUP_ROOT:-$HOME/ToneLegion-plugin-backups}"
AU_TYPE="aufx"; AU_SUBTYPE="Tlmb"; AU_MANUFACTURER="Tlgn"
# Format table: artifact subfolder, bundle extension, install subfolder
FORMATS="AU:component:Components VST3:vst3:VST3 CLAP:clap:CLAP"

# Transaction state
PHASE=preflight          # preflight -> backup -> install -> done
STAMP=""; WORK=""; BACKUP=""; BACKUP_CREATED=no; JOURNAL=""; BUILT=""
FINISHED=no; HANDLING=no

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

staged_tmp() { printf '%s' "$PLUGIN_ROOT/$1/.$NAME.$2.new-$STAMP-$$"; }   # DIR EXT

cleanup_work() {
  if [ -n "$WORK" ] && [ -d "$WORK" ]; then
    case "$WORK" in */tl-m3a-install.*) rm -rf -- "$WORK" ;; esac
  fi
  return 0
}

remove_staged_copies() {   # staged copies beside the installed bundles, from this run only
  local f tmp rc=0 F_SUB F_EXT F_DIR
  if [ -z "$STAMP" ]; then return 0; fi
  for f in $FORMATS; do
    fmt_fields "$f"
    tmp="$(staged_tmp "$F_DIR" "$F_EXT")"
    if [ -e "$tmp" ] || [ -L "$tmp" ]; then
      if guarded_rm_plugin "$tmp"; then echo "  removed staged copy: $tmp" >&2
      else echo "  could not remove staged copy: $tmp" >&2; rc=1; fi
    fi
  done
  return "$rc"
}

journal_formats() {   # comma list of the extensions the journal says were touched
  local line list="" e
  if [ -z "$JOURNAL" ] || [ ! -f "$JOURNAL" ]; then return 0; fi
  while IFS= read -r line; do
    case "$line" in "touch "*) ;; *) continue ;; esac
    e="${line#touch }"
    case "$e" in component|vst3|clap) ;; *) continue ;; esac
    case ",$list," in *",$e,"*) ;; *) list="${list:+$list,}$e" ;; esac
  done < "$JOURNAL"
  printf '%s' "$list"
}

# Central failure path. Prints what failed and what state the machine is in, restores what the
# journal says was touched, and exits non-zero. Never prints SUCCESS.
fail_and_recover() {   # MESSAGE EXIT-CODE
  local msg="$1" code="${2:-1}" only rc
  if [ "$HANDLING" = yes ]; then exit "$code"; fi
  HANDLING=yes
  trap '' INT TERM HUP      # a second Ctrl-C must not cut the restore short
  trap - ERR
  set +e
  printf '\nFAILED: %s\n' "$msg" >&2
  case "$PHASE" in
    preflight)
      printf 'STATE: nothing installed was changed and no backup was made.\n' >&2 ;;
    backup)
      if [ "$BACKUP_CREATED" = yes ] && [ -d "$BACKUP" ] && [ ! -e "$BACKUP.incomplete" ]; then
        mv -- "$BACKUP" "$BACKUP.incomplete" && BACKUP="$BACKUP.incomplete"
      fi
      printf 'STATE: nothing installed was changed. The unfinished backup is at %s and cannot be used for a rollback.\n' "$BACKUP" >&2 ;;
    install)
      remove_staged_copies
      only="$(journal_formats)"
      if [ -z "$only" ]; then
        printf 'STATE: nothing installed was changed (no bundle was swapped). Backup: %s\n' "$BACKUP" >&2
      else
        printf 'Restoring from the backup the formats that were touched (%s)...\n' "$only" >&2
        bash "$ROLLBACK" --from-install --only "$only" "$BACKUP"
        rc=$?
        remove_staged_copies
        if [ "$rc" -eq 0 ]; then
          printf 'STATE: the previous plugins (%s) are restored and verified. Nothing from this candidate remains installed.\n' "$only" >&2
        else
          printf 'STATE: RESTORE ALSO FAILED (formats touched: %s). The rollback STATE line above says which of them are restored; any other may be the candidate, the previous version, or missing.\n' "$only" >&2
          printf 'The backup is intact at %s. Run:  bash "%s" "%s"\n' "$BACKUP" "$ROLLBACK" "$BACKUP" >&2
          code=2
        fi
      fi ;;
    *)
      printf 'STATE: unknown (phase %s). Check %s and the backup at %s.\n' "$PHASE" "$PLUGIN_ROOT" "$BACKUP" >&2 ;;
  esac
  cleanup_work
  exit "$code"
}
die() { fail_and_recover "$*" 1; }
on_err() {
  local rc="$1" line="$2"
  if [ "${BASH_SUBSHELL:-0}" -ne 0 ]; then return 0; fi
  fail_and_recover "unexpected error (exit $rc) at line $line of install-m3a-candidate.sh" 1
}
on_exit() {
  local rc=$?
  if [ "$FINISHED" != yes ] && [ "$HANDLING" != yes ]; then
    fail_and_recover "stopped unexpectedly (exit $rc)" 1
  fi
  cleanup_work
}
trap 'on_err $? $LINENO' ERR
trap 'fail_and_recover "interrupted (INT)" 130' INT
trap 'fail_and_recover "interrupted (TERM)" 143' TERM
trap 'fail_and_recover "interrupted (HUP)" 129' HUP
trap on_exit EXIT

while [ $# -gt 0 ]; do
  case "$1" in
    --commit)    [ $# -ge 2 ] || die "--commit needs a value";    COMMIT="$2"; shift 2 ;;
    --repo)      [ $# -ge 2 ] || die "--repo needs a value";      REPO_DIR="$2"; shift 2 ;;
    --branch)    [ $# -ge 2 ] || die "--branch needs a value";    BRANCH="$2"; shift 2 ;;
    --artifacts) [ $# -ge 2 ] || die "--artifacts needs a value"; ARTIFACTS="$2"; shift 2 ;;
    *) die "unknown option: $1" ;;
  esac
done
[ -n "$COMMIT" ] || [ -n "$ARTIFACTS" ] || die "give --commit <sha> (the candidate commit from the handoff) or --artifacts DIR"
if [ -n "$COMMIT" ]; then
  printf '%s' "$COMMIT" | grep -Eq '^[0-9a-f]{7,40}$' || die "--commit must be 7 to 40 hex characters"
fi
[ -f "$ROLLBACK" ] || die "rollback-m3a-candidate.sh must sit beside this script (looked for $ROLLBACK)"
[ -n "$PLUGIN_ROOT" ] || die "the plug-in root is empty"
[ -n "$BACKUP_ROOT" ] || die "the backup root is empty"
[ -n "$REPO_DIR" ] || die "the repository folder is empty"
PLUGIN_ROOT="$(abs_path "$PLUGIN_ROOT")"
BACKUP_ROOT="$(abs_path "$BACKUP_ROOT")"
REPO_DIR="$(abs_path "$REPO_DIR")"
if [ -n "$ARTIFACTS" ]; then ARTIFACTS="$(abs_path "$ARTIFACTS")"; fi
[ "$PLUGIN_ROOT" != "/" ] || die "the plug-in root must not be /"
case "$BACKUP_ROOT/" in "$PLUGIN_ROOT"/*) die "the backup folder must not be inside the plug-in folder" ;; esac

# --- 1. Tools and environment -------------------------------------------------------------
say "Checking tools"
[ "$(uname -m)" = "arm64" ] || die "this script is for Apple Silicon Macs"
for t in git codesign auval ditto plutil shasum file lipo; do
  command -v "$t" >/dev/null 2>&1 || die "$t not found (Xcode command line tools: xcode-select --install)"
done
if [ -z "$ARTIFACTS" ]; then
  # cmake may live in a user or Homebrew folder; append, so the system tools keep precedence.
  for d in "$HOME"/Library/Python/*/bin /opt/homebrew/bin /usr/local/bin; do
    if [ -d "$d" ]; then PATH="$PATH:$d"; fi
  done
  export PATH
  command -v cmake >/dev/null 2>&1 || die "cmake not found (pip3 install --user cmake, or brew install cmake)"
fi
if pgrep -if 'cubase|nuendo|logic pro|ableton|reaper|studio one|bitwig' >/dev/null 2>&1; then
  die "a DAW is running; quit it first so no plugin bundle is in use"
fi
for f in $FORMATS; do
  fmt_fields "$f"
  dest="$PLUGIN_ROOT/$F_DIR/$NAME.$F_EXT"
  if [ -L "$dest" ] || { [ -e "$dest" ] && [ ! -d "$dest" ]; }; then
    die "$dest is not a plain bundle folder (a link or a file); not touching it"
  fi
done

STAMP="$(date +%Y%m%d-%H%M%S)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/tl-m3a-install.XXXXXX")" || die "could not create a work folder"
STAGE="$WORK/stage"
mkdir -p "$STAGE" || die "could not create $STAGE"

# --- 2. Build -----------------------------------------------------------------------------
if [ -n "$ARTIFACTS" ]; then
  ART="$ARTIFACTS"
  BUILT="artifacts from $ARTIFACTS"
else
  if [ ! -d "$REPO_DIR/.git" ]; then
    say "Cloning into $REPO_DIR"
    mkdir -p "$(dirname "$REPO_DIR")" || die "could not create the parent of $REPO_DIR"
    git clone "$REPO_URL" "$REPO_DIR" || die "git clone failed"
  fi
  cd "$REPO_DIR" || die "cannot enter $REPO_DIR"
  porcelain="$(git status --porcelain)" || die "git status failed in $REPO_DIR"
  [ -z "$porcelain" ] || die "the clone at $REPO_DIR has local changes; commit or stash them first"
  say "Fetching $BRANCH"
  git fetch origin "$BRANCH" || die "git fetch failed"
  git checkout "$BRANCH" || die "git checkout $BRANCH failed"
  git merge --ff-only "origin/$BRANCH" || die "the local $BRANCH cannot fast-forward to origin; it has diverged"
  HEAD_SHA="$(git rev-parse HEAD)" || die "git rev-parse failed"
  case "$HEAD_SHA" in
    "$COMMIT"*) ;;
    *) die "origin/$BRANCH is at $HEAD_SHA, not the reviewed commit $COMMIT; ask for an updated handoff" ;;
  esac
  git submodule update --init --recursive || die "git submodule update failed"
  say "Building $HEAD_SHA (Release, arm64)"
  NCPU="$(sysctl -n hw.ncpu 2>/dev/null)" || NCPU=4
  cmake -S . -B build-m3a -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DTL_BUILD_CLAP=ON -DTL_BUILD_TESTS=OFF -DTL_BUILD_BENCH=OFF || die "CMake configure failed"
  cmake --build build-m3a --config Release --parallel "$NCPU" \
        --target ToneLegionMultiband_AU ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP || die "build failed"
  ART="$REPO_DIR/build-m3a/ToneLegionMultiband_artefacts/Release"
  BUILT="commit $HEAD_SHA"
fi

# --- 3. Validate in staging ---------------------------------------------------------------
say "Validating the built bundles (nothing installed has been touched)"
for f in $FORMATS; do
  fmt_fields "$f"
  src="$ART/$F_SUB/$NAME.$F_EXT"
  b="$STAGE/$NAME.$F_EXT"
  [ -d "$src" ] || die "build output missing: $src"
  ditto "$src" "$b" || die "could not copy $src to staging"
  plutil -lint "$b/Contents/Info.plist" >/dev/null || die "$NAME.$F_EXT: Info.plist does not parse"
  exe="$(plutil -extract CFBundleExecutable raw -o - "$b/Contents/Info.plist")" || die "$NAME.$F_EXT: no CFBundleExecutable"
  if [ -z "$exe" ] || [ ! -f "$b/Contents/MacOS/$exe" ]; then die "$NAME.$F_EXT: executable Contents/MacOS/$exe missing"; fi
  archs="$(lipo -archs "$b/Contents/MacOS/$exe")" || die "$NAME.$F_EXT: lipo could not read the executable"
  case " $archs " in *" arm64 "*) ;; *) die "$NAME.$F_EXT: executable has no arm64 slice" ;; esac
  codesign --force --deep --sign - "$b" || die "$NAME.$F_EXT: ad-hoc signing failed"
  codesign --verify --deep --strict "$b" || die "$NAME.$F_EXT: signature does not verify"
  tree_manifest "$b" "$WORK/$F_EXT.manifest" || die "$NAME.$F_EXT: could not compute the SHA-256 manifest of the staged bundle"
  ver="$(plutil -extract CFBundleShortVersionString raw -o - "$b/Contents/Info.plist" 2>/dev/null)" || ver="no version"
  echo "  OK  $NAME.$F_EXT ($ver)"
done

# --- 4. Back up what is installed ---------------------------------------------------------
PHASE=backup
BACKUP="$BACKUP_ROOT/$STAMP"
say "Backing up the installed bundles to $BACKUP"
mkdir -p "$BACKUP_ROOT" || die "could not create $BACKUP_ROOT"
mkdir "$BACKUP" || die "backup folder $BACKUP already exists; run again in a second"
BACKUP_CREATED=yes
MANIFEST="$BACKUP/backup.txt.partial"
{
  echo "format tl-m3a-backup 2"
  echo "created $STAMP"
  echo "installing $BUILT"
  echo "plugin_root $PLUGIN_ROOT"
} > "$MANIFEST" || die "could not write $MANIFEST"
for f in $FORMATS; do
  fmt_fields "$f"
  dest="$PLUGIN_ROOT/$F_DIR/$NAME.$F_EXT"
  saved="$BACKUP/$NAME.$F_EXT"
  if [ -e "$dest" ]; then
    ditto "$dest" "$saved" || die "could not copy $dest to the backup"
    tree_manifest "$dest" "$WORK/installed-$F_EXT.manifest" || die "could not compute the SHA-256 manifest of $dest"
    tree_manifest "$saved" "$saved.sha256" || die "could not compute the SHA-256 manifest of the backup of $NAME.$F_EXT"
    same_manifest "$WORK/installed-$F_EXT.manifest" "$saved.sha256" || die "backup of $NAME.$F_EXT does not match the installed copy"
    mhash="$(file_sha256 "$saved.sha256")" || die "could not hash the manifest of $NAME.$F_EXT"
    count=$(( $(wc -l < "$saved.sha256") ))
    if codesign --verify --deep --strict "$dest" >/dev/null 2>&1; then sig=signed; else sig=unsigned; fi
    echo "record $F_SUB $F_EXT $F_DIR present $sig $mhash $count" >> "$MANIFEST" || die "could not write $MANIFEST"
    echo "  backed up and verified: $dest ($sig, $count entries)"
  else
    echo "record $F_SUB $F_EXT $F_DIR absent - - 0" >> "$MANIFEST" || die "could not write $MANIFEST"
    echo "  not installed before: $dest"
  fi
done
echo "complete 3" >> "$MANIFEST" || die "could not write the completion marker"
mv -- "$MANIFEST" "$BACKUP/backup.txt" || die "could not finalise backup.txt"
bash "$ROLLBACK" --check "$BACKUP" || die "the backup did not pass the rollback's manifest check"

# --- 5./6. Replace, verify, validate; restore on any failure --------------------------------
PHASE=install
JOURNAL="$BACKUP/install-journal.txt"
: > "$JOURNAL" || die "could not create the journal $JOURNAL"
say "Installing to $PLUGIN_ROOT (asks for your password once)"
sudo -v || die "administrator password needed to write $PLUGIN_ROOT"
for f in $FORMATS; do
  fmt_fields "$f"
  dest="$PLUGIN_ROOT/$F_DIR/$NAME.$F_EXT"
  tmp="$(staged_tmp "$F_DIR" "$F_EXT")"
  sudo mkdir -p "$PLUGIN_ROOT/$F_DIR" || die "could not create $PLUGIN_ROOT/$F_DIR"
  if [ -e "$tmp" ] || [ -L "$tmp" ]; then die "$tmp already exists"; fi
  sudo ditto "$STAGE/$NAME.$F_EXT" "$tmp" || die "could not copy $NAME.$F_EXT into place"
  tree_manifest "$tmp" "$WORK/tmp-$F_EXT.manifest" || die "could not compute the SHA-256 manifest of the copied $NAME.$F_EXT"
  same_manifest "$WORK/$F_EXT.manifest" "$WORK/tmp-$F_EXT.manifest" || die "the copied $NAME.$F_EXT does not match the validated build"
  echo "touch $F_EXT" >> "$JOURNAL" || die "could not write the journal"
  if [ -e "$dest" ] || [ -L "$dest" ]; then
    guarded_rm_plugin "$dest" || die "could not remove the old $dest"
  fi
  sudo mv -- "$tmp" "$dest" || die "could not move $NAME.$F_EXT into place"
  tree_manifest "$dest" "$WORK/dest-$F_EXT.manifest" || die "could not compute the SHA-256 manifest of the installed $NAME.$F_EXT"
  same_manifest "$WORK/$F_EXT.manifest" "$WORK/dest-$F_EXT.manifest" || die "installed $NAME.$F_EXT does not match the validated build"
  codesign --verify --deep --strict "$dest" || die "installed $NAME.$F_EXT: signature does not verify"
  echo "  installed and verified: $dest"
done

say "Refreshing the Audio Unit cache and running auval"
killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true   # not running is fine
if auval -v "$AU_TYPE" "$AU_SUBTYPE" "$AU_MANUFACTURER" > "$BACKUP/auval.log" 2>&1; then
  echo "  auval exit 0 (log: $BACKUP/auval.log)"
else
  die "auval returned an error (log: $BACKUP/auval.log)"
fi

for old in "$HOME/Library/Audio/Plug-Ins/Components/$NAME.component" \
           "$HOME/Library/Audio/Plug-Ins/VST3/$NAME.vst3" \
           "$HOME/Library/Audio/Plug-Ins/CLAP/$NAME.clap"; do
  if [ -e "$old" ]; then echo "  Note: another copy is at $old; a DAW may load it instead. Not changed."; fi
done
echo "installed" >> "$JOURNAL" || die "could not write the journal"
PHASE=done
FINISHED=yes
trap - ERR INT TERM HUP
cleanup_work

say "SUCCESS: installed $BUILT"
echo "Backup: $BACKUP"
echo "To go back:  bash \"$ROLLBACK\" \"$BACKUP\""
echo "Quit and reopen Cubase, then rescan plugins if it asks."
