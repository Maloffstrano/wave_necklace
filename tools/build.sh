#!/bin/bash
# Builds (and by default uploads) a sketch with its build date and git
# commit baked in, for the diagnostics screen.
#
#   tools/build.sh                      # ocean_wave, compile + upload (board/port from sketch.yaml)
#   tools/build.sh ocean_wave --fqbn ...   # extra arguments go to arduino-cli compile
#   NO_UPLOAD=1 tools/build.sh          # compile only
#
# Writes <sketch>/build_info.h (git-ignored) for this one build and removes it
# afterwards, so builds from the Arduino IDE show "IDE" rather than a stale
# commit. The commit gets a "+" when there are uncommitted changes.
set -euo pipefail
cd "$(dirname "$0")/.."

SKETCH="${1:-ocean_wave}"
shift || true
CLI="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"

SHA=$(git rev-parse --short=5 HEAD)
if ! git diff --quiet HEAD -- . ':!*/build_info.h'; then SHA="$SHA+"; fi
DATE=$(date +%Y-%m-%d)

INFO="$SKETCH/build_info.h"
trap 'rm -f "$INFO"; touch "$SKETCH/$SKETCH.ino"' EXIT
cat > "$INFO" <<H
// Written by tools/build.sh for one build; not in git.
#define BUILD_DATE "$DATE"
#define BUILD_SHA "$SHA"
H
touch "$SKETCH/$SKETCH.ino"  # make sure the sketch is recompiled with it

UPLOAD=(-u)
if [ -n "${NO_UPLOAD:-}" ]; then UPLOAD=(); fi
echo "Building $SKETCH: $DATE $SHA"
"$CLI" --config-file ~/.arduinoIDE/arduino-cli.yaml compile "${UPLOAD[@]}" "$SKETCH" "$@"
