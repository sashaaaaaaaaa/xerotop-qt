#!/usr/bin/env bash
set -euo pipefail

# Dev-only harness: screenshot real GKrellM under Xvfb for a theme, then import
# the same theme with xerotop-qt and render a reference image.
# Usage: tools/gkrellm-compare.sh /path/to/theme [out-dir]
# Requirements: gkrellm, xvfb-run (or Xvfb), xwd|import|xwdtopnm, convert|magick,
# xdotool. Missing tools produce a clear error; nothing is installed.

usage() {
  echo "usage: $0 /path/to/gkrellm-theme [out-dir]" >&2
  exit 2
}

need() {
  command -v "$1" >/dev/null 2>&1 || { echo "missing required command: $1" >&2; exit 1; }
}

[ $# -ge 1 ] || usage
THEME_SRC=$1
OUT=${2:-/tmp/opencode/gkrellm-compare}
mkdir -p "$OUT"

[ -d "$THEME_SRC" ] || { echo "not a directory: $THEME_SRC" >&2; exit 1; }
need gkrellm
need xvfb-run
need xdotool
need xwd
need convert

NAME=$(basename "$THEME_SRC")
WORK=$(mktemp -d "${TMPDIR:-/tmp}/gkrellm-compare.XXXXXX")
HOME_DIR="$WORK/home"
mkdir -p "$HOME_DIR/.gkrellm2/themes/$NAME"
cp -a "$THEME_SRC"/. "$HOME_DIR/.gkrellm2/themes/$NAME/"
cat > "$HOME_DIR/.gkrellm2/theme_config" <<CFG
$HOME_DIR/.gkrellm2/themes/$NAME
0
DejaVu Sans 9
DejaVu Sans 9
DejaVu Sans 8
DejaVu Sans 9
100
CFG

# Run GKrellM on a private Xvfb with a fresh HOME so the first-run dialog is
# deterministic. No WM means no focus; dismiss the first-run dialog by clicking
# its OK button positionally, not by keypress.
XVFB_W=220
XVFB_H=900
DISPLAY_NUM=99
XVFB_LOG="$OUT/$NAME-xvfb.log"
GK_LOG="$OUT/$NAME-gkrellm.log"

cleanup() {
  [ -n "${GK_PID:-}" ] && kill "$GK_PID" 2>/dev/null || true
  [ -n "${XVFB_PID:-}" ] && kill "$XVFB_PID" 2>/dev/null || true
}
trap cleanup EXIT

Xvfb ":$DISPLAY_NUM" -screen 0 ${XVFB_W}x${XVFB_H}x24 >"$XVFB_LOG" 2>&1 &
XVFB_PID=$!
export DISPLAY=":$DISPLAY_NUM"
export HOME="$HOME_DIR"
# Give Xvfb a moment.
for _ in 1 2 3 4 5; do xdpyinfo >/dev/null 2>&1 && break; sleep 0.2; done

gkrellm >"$GK_LOG" 2>&1 &
GK_PID=$!

# Dismiss the first-run configuration dialog if present (click OK), then wait
# for the main window to settle.
sleep 2
xdotool search --name 'GKrellM Configuration' >/dev/null 2>&1 && {
  xdotool search --name 'GKrellM Configuration' windowactivate --sync || true
  # OK is the default button; click near bottom-right of the dialog.
  WID=$(xdotool search --name 'GKrellM Configuration' | head -1)
  if [ -n "$WID" ]; then
    eval "$(xdotool getwindowgeometry --shell "$WID")"
    xdotool mousemove $((X + WIDTH - 60)) $((Y + HEIGHT - 25)) click 1 || true
  fi
  sleep 1
}
# If still showing config, try Enter as fallback (may not work without WM).
xdotool search --name 'GKrellM Configuration' >/dev/null 2>&1 && {
  xdotool key --clearmodifiers Return || true
  sleep 1
}

sleep 2
WIN=$(xdotool search --name 'GKrellM' | head -1 || true)
if [ -z "$WIN" ]; then
  echo "could not find GKrellM window; logs: $XVFB_LOG $GK_LOG" >&2
  exit 1
fi
xwd -id "$WIN" -silent -out "$OUT/$NAME-gkrellm.xwd"
convert "$OUT/$NAME-gkrellm.xwd" "$OUT/$NAME-gkrellm.png"
rm -f "$OUT/$NAME-gkrellm.xwd"

echo "gkrellm screenshot: $OUT/$NAME-gkrellm.png"
echo "theme source: $THEME_SRC"
echo "xerotop side: import '$THEME_SRC' in prefs (or use importGkrellmTheme) and compare against $OUT/$NAME-gkrellm.png"
