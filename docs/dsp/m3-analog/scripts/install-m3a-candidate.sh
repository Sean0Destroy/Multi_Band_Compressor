#!/bin/bash
# Tone Legion Multiband M3-A candidate: build, validate, back up, install, verify (Apple Silicon Mac).
#
# Prepared for review (M3-A corrections, section E). Not run on the owner's Mac by Claude.
# Run it yourself, from Terminal, with bash:
#
#   bash install-m3a-candidate.sh --commit <sha> [--repo DIR] [--branch NAME] [--artifacts DIR]
#
#   --commit SHA     required unless --artifacts is given: the build must be exactly this commit
#   --repo DIR       clone to use (default ~/Developer/Multi_Band_Compressor; cloned if missing)
#   --branch NAME    default integration/m3a-soft-glass (the Soft Glass UI + M3-A candidate)
#   --artifacts DIR  skip the build and install these already built bundles
#                    (DIR/AU/*.component, DIR/VST3/*.vst3, DIR/CLAP/*.clap)
#
# What it does, in order. Nothing installed is touched before step 4.
#   1. Checks the tools and that no DAW is running.
#   2. Builds the three formats from the exact commit (or takes --artifacts).
#   3. Validates every built bundle in a staging copy: structure, Info.plist, arm64 binary, ad-hoc
#      signature applied and verified (codesign --verify --deep --strict).
#   4. Backs up the installed bundles to a timestamped folder and verifies the backup file by file
#      (SHA-256 of every file and link) against what is installed.
#   5. Replaces each bundle (copy beside it, then swap), verifies the installed copy against the
#      staged one and its signature.
#   6. Refreshes the Audio Unit cache and runs auval; its exit code must be 0.
# Any failure from step 5 on restores the backup automatically, verifies the restore, and exits 1.
# Success is printed only when every step passed. Undo later with rollback-m3a-candidate.sh.
set -euo pipefail
umask 022

NAME="Tone Legion Multiband"
REPO_URL="https://github.com/Sean0Destroy/Multi_Band_Compressor.git"
REPO_DIR="$HOME/Developer/Multi_Band_Compressor"
BRANCH="integration/m3a-soft-glass"
COMMIT=""
ARTIFACTS=""
PLUGIN_ROOT="${TL_PLUGIN_ROOT:-/Library/Audio/Plug-Ins}"     # override only for dry tests
BACKUP_ROOT="${TL_BACKUP_ROOT:-$HOME/ToneLegion-plugin-backups}"
AU_TYPE="aufx"; AU_SUBTYPE="Tlmb"; AU_MANUFACTURER="Tlgn"
# Format table: artifact subfolder, bundle extension, install subfolder
FORMATS="AU:component:Components VST3:vst3:VST3 CLAP:clap:CLAP"

say()  { printf '\n==> %s\n' "$*"; }
die()  { printf '\nFAILED: %s\n' "$*" >&2; exit 1; }

while [ $# -gt 0 ]; do
  case "$1" in
    --commit)    COMMIT="${2:-}"; shift 2 ;;
    --repo)      REPO_DIR="${2:-}"; shift 2 ;;
    --branch)    BRANCH="${2:-}"; shift 2 ;;
    --artifacts) ARTIFACTS="${2:-}"; shift 2 ;;
    *) die "unknown option: $1" ;;
  esac
done
[ -n "$COMMIT" ] || [ -n "$ARTIFACTS" ] || die "give --commit <sha> (the candidate commit from the handoff) or --artifacts DIR"
if [ -n "$COMMIT" ]; then
  printf '%s' "$COMMIT" | grep -Eq '^[0-9a-f]{7,40}$' || die "--commit must be 7 to 40 hex characters"
fi

# SHA-256 over every file and symbolic link of a bundle, by relative path: one line per entry.
tree_manifest() {   # dir
  ( cd "$1" && find . \( -type f -o -type l \) | LC_ALL=C sort | while IFS= read -r p; do
      if [ -L "$p" ]; then printf 'L %s -> %s\n' "$p" "$(readlink "$p")"
      else printf 'F %s %s\n' "$p" "$(shasum -a 256 "$p" | cut -d' ' -f1)"; fi
    done )
}
same_tree() { [ "$(tree_manifest "$1")" = "$(tree_manifest "$2")" ]; }

# --- 1. Tools and environment -------------------------------------------------------------
say "Checking tools"
[ "$(uname -m)" = "arm64" ] || die "this script is for Apple Silicon Macs"
for t in git codesign auval ditto plutil shasum file lipo; do
  command -v "$t" >/dev/null 2>&1 || die "$t not found (Xcode command line tools: xcode-select --install)"
done
for d in "$HOME"/Library/Python/*/bin /opt/homebrew/bin /usr/local/bin; do
  if [ -d "$d" ]; then PATH="$d:$PATH"; fi
done
export PATH
if [ -z "$ARTIFACTS" ]; then command -v cmake >/dev/null 2>&1 || die "cmake not found (pip3 install --user cmake, or brew install cmake)"; fi
if pgrep -if 'cubase|nuendo|logic pro|ableton|reaper|studio one|bitwig' >/dev/null 2>&1; then
  die "a DAW is running; quit it first so no plugin bundle is in use"
fi

STAMP="$(date +%Y%m%d-%H%M%S)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/tl-m3a-install.XXXXXX")"
STAGE="$WORK/stage"
mkdir -p "$STAGE"

# --- 2. Build -----------------------------------------------------------------------------
if [ -n "$ARTIFACTS" ]; then
  ART="$ARTIFACTS"
  BUILT="artifacts from $ARTIFACTS"
else
  if [ ! -d "$REPO_DIR/.git" ]; then
    say "Cloning into $REPO_DIR"
    mkdir -p "$(dirname "$REPO_DIR")"
    git clone "$REPO_URL" "$REPO_DIR" || die "git clone failed"
  fi
  cd "$REPO_DIR"
  [ -z "$(git status --porcelain)" ] || die "the clone at $REPO_DIR has local changes; commit or stash them first"
  say "Fetching $BRANCH"
  git fetch origin "$BRANCH" || die "git fetch failed"
  git checkout "$BRANCH" || die "git checkout $BRANCH failed"
  git merge --ff-only "origin/$BRANCH" || die "the local $BRANCH cannot fast-forward to origin; it has diverged"
  HEAD_SHA="$(git rev-parse HEAD)"
  case "$HEAD_SHA" in
    "$COMMIT"*) ;;
    *) die "origin/$BRANCH is at $HEAD_SHA, not the reviewed commit $COMMIT; ask for an updated handoff" ;;
  esac
  git submodule update --init --recursive || die "git submodule update failed"
  say "Building $HEAD_SHA (Release, arm64)"
  cmake -S . -B build-m3a -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DTL_BUILD_CLAP=ON -DTL_BUILD_TESTS=OFF -DTL_BUILD_BENCH=OFF || die "CMake configure failed"
  cmake --build build-m3a --config Release --parallel "$(sysctl -n hw.ncpu)" \
        --target ToneLegionMultiband_AU ToneLegionMultiband_VST3 ToneLegionMultiband_CLAP || die "build failed"
  ART="$REPO_DIR/build-m3a/ToneLegionMultiband_artefacts/Release"
  BUILT="commit $HEAD_SHA"
fi

# --- 3. Validate in staging ---------------------------------------------------------------
say "Validating the built bundles (nothing installed has been touched)"
for f in $FORMATS; do
  sub="${f%%:*}"; rest="${f#*:}"; ext="${rest%%:*}"
  src="$ART/$sub/$NAME.$ext"
  [ -d "$src" ] || die "build output missing: $src"
  ditto "$src" "$STAGE/$NAME.$ext"
  b="$STAGE/$NAME.$ext"
  plutil -lint "$b/Contents/Info.plist" >/dev/null || die "$NAME.$ext: Info.plist does not parse"
  exe="$(plutil -extract CFBundleExecutable raw -o - "$b/Contents/Info.plist")" || die "$NAME.$ext: no CFBundleExecutable"
  [ -f "$b/Contents/MacOS/$exe" ] || die "$NAME.$ext: executable Contents/MacOS/$exe missing"
  lipo -archs "$b/Contents/MacOS/$exe" | grep -qw arm64 || die "$NAME.$ext: executable has no arm64 slice"
  codesign --force --deep --sign - "$b" || die "$NAME.$ext: ad-hoc signing failed"
  codesign --verify --deep --strict "$b" || die "$NAME.$ext: signature does not verify"
  echo "  OK  $NAME.$ext ($(plutil -extract CFBundleShortVersionString raw -o - "$b/Contents/Info.plist" 2>/dev/null || echo 'no version'))"
done

# --- 4. Back up what is installed ---------------------------------------------------------
BACKUP="$BACKUP_ROOT/$STAMP"
say "Backing up the installed bundles to $BACKUP"
mkdir -p "$BACKUP_ROOT"
mkdir "$BACKUP" || die "backup folder $BACKUP already exists; run again in a second"
{
  echo "created $STAMP"
  echo "installing $BUILT"
  echo "plugin_root $PLUGIN_ROOT"
} > "$BACKUP/backup.txt"
for f in $FORMATS; do
  rest="${f#*:}"; ext="${rest%%:*}"; dir="${rest#*:}"
  dest="$PLUGIN_ROOT/$dir/$NAME.$ext"
  if [ -e "$dest" ]; then
    ditto "$dest" "$BACKUP/$NAME.$ext" || die "could not copy $dest to the backup"
    same_tree "$dest" "$BACKUP/$NAME.$ext" || die "backup of $NAME.$ext does not match the installed copy"
    if codesign --verify --deep --strict "$dest" >/dev/null 2>&1; then sig=signed; else sig=unsigned; fi
    echo "present $ext $dir $sig" >> "$BACKUP/backup.txt"
    echo "  backed up and verified: $dest ($sig)"
  else
    echo "absent $ext $dir" >> "$BACKUP/backup.txt"
    echo "  not installed before: $dest"
  fi
done

# --- 5./6. Replace, verify, validate; restore on any failure --------------------------------
restore_and_fail() {
  printf '\nFAILED: %s\nRestoring the backup...\n' "$1" >&2
  if bash "$(dirname "$0")/rollback-m3a-candidate.sh" "$BACKUP"; then
    printf 'The previous plugins are restored and verified. Nothing from this candidate remains installed.\n' >&2
  else
    printf 'RESTORE ALSO FAILED. The backup is intact at %s; see the rollback output above.\n' "$BACKUP" >&2
  fi
  exit 1
}
[ -f "$(dirname "$0")/rollback-m3a-candidate.sh" ] || die "rollback-m3a-candidate.sh must sit beside this script"

say "Installing to $PLUGIN_ROOT (asks for your password once)"
sudo -v || die "administrator password needed to write $PLUGIN_ROOT"
for f in $FORMATS; do
  rest="${f#*:}"; ext="${rest%%:*}"; dir="${rest#*:}"
  dest="$PLUGIN_ROOT/$dir/$NAME.$ext"
  tmp="$PLUGIN_ROOT/$dir/.$NAME.$ext.new-$STAMP"
  sudo mkdir -p "$PLUGIN_ROOT/$dir" || restore_and_fail "could not create $PLUGIN_ROOT/$dir"
  sudo ditto "$STAGE/$NAME.$ext" "$tmp" || restore_and_fail "could not copy $NAME.$ext into place"
  same_tree "$STAGE/$NAME.$ext" "$tmp" || restore_and_fail "the copied $NAME.$ext does not match the validated build"
  sudo rm -rf "$dest" || restore_and_fail "could not remove the old $dest"
  sudo mv "$tmp" "$dest" || restore_and_fail "could not move $NAME.$ext into place"
  same_tree "$STAGE/$NAME.$ext" "$dest" || restore_and_fail "installed $NAME.$ext does not match the validated build"
  codesign --verify --deep --strict "$dest" || restore_and_fail "installed $NAME.$ext: signature does not verify"
  echo "  installed and verified: $dest"
done

say "Refreshing the Audio Unit cache and running auval"
killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true   # not running is fine
if auval -v "$AU_TYPE" "$AU_SUBTYPE" "$AU_MANUFACTURER" > "$BACKUP/auval.log" 2>&1; then
  echo "  auval exit 0 (log: $BACKUP/auval.log)"
else
  restore_and_fail "auval returned an error (log: $BACKUP/auval.log)"
fi

for old in "$HOME/Library/Audio/Plug-Ins/Components/$NAME.component" \
           "$HOME/Library/Audio/Plug-Ins/VST3/$NAME.vst3" \
           "$HOME/Library/Audio/Plug-Ins/CLAP/$NAME.clap"; do
  if [ -e "$old" ]; then echo "  Note: another copy is at $old; a DAW may load it instead. Not changed."; fi
done
rm -rf "$WORK"

say "SUCCESS: installed $BUILT"
echo "Backup: $BACKUP"
echo "To go back:  bash \"$(dirname "$0")/rollback-m3a-candidate.sh\" \"$BACKUP\""
echo "Quit and reopen Cubase, then rescan plugins if it asks."
