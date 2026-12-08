# Shared by the stub tools (sourced, not run). Never used by the scripts under test.
# STUB_STATE: per-case folder for call counters and the PID of the script under test.
stub_count() {   # NAME -> prints the new call count for NAME
  local f="$STUB_STATE/$1.count" n=0
  [ -f "$f" ] && n="$(cat "$f")"
  n=$((n + 1)); printf '%s' "$n" > "$f"; printf '%s' "$n"
}
stub_kill_target() {   # SIGNAL: signal the script under test (its PID is written by the harness)
  local i=0
  while [ ! -s "$STUB_STATE/target.pid" ] && [ "$i" -lt 200 ]; do sleep 0.05; i=$((i + 1)); done
  if [ -n "${STUB_KILL_GROUP:-}" ]; then   # like Ctrl-C in a terminal: the whole process group
    echo "[stub] sending SIG$1 to the process group of the script under test" >&2
    kill -s "$1" -- "-$(cat "$STUB_STATE/target.pid")"
  else
    echo "[stub] sending SIG$1 to the script under test" >&2
    kill -s "$1" "$(cat "$STUB_STATE/target.pid")"
  fi
}
stub_match() {   # VALUE GLOB
  [ -n "${2:-}" ] || return 1
  case "$1" in $2) return 0 ;; esac
  return 1
}
