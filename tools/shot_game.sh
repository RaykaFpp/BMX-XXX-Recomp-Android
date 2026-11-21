#!/usr/bin/env bash
# Launch the port on the live Wayland session, screenshot what it shows, and shut it down.
#
#   tools/shot_game.sh <tag> [build dir]
#
# Screens land in out/shots/<tag>_<seconds>s.png, the game's stdout in out/shots/<tag>.log.
#
# This is the capture half of a driven walk. BMX XXX's screens have not been classified yet
# (tools/classify_screen.py has no probes for this title), so this script does not walk them:
# it shoots on a timer and, when DRIVE is set, sends BMX_STEP pad tokens between shots. Write
# the per-screen drive once a labelled walk exists - tools/shot_game.sh's sibling ports are
# the shape to follow, and nothing in them transfers: their screen names, key order and
# timings are their own title's.
#
#   DRIVE="START,A,A" tools/shot_game.sh boot     # one token every SHOT_INTERVAL seconds
#   KEEP=1 tools/shot_game.sh boot                # leave the game up when the shots are done
#
# The pad tokens are the ones src/common/game_info.cpp implements: START A B X Y BACK UP DOWN
# LEFT RIGHT LSUP LSDOWN LSLEFT LSRIGHT BLACK WHITE LT RT LTHUMB RTHUMB, NONE to release, and
# NAMExN for N pulses.
set -uo pipefail
cd "$(dirname "$0")/.."

TAG="${1:?usage: shot_game.sh <tag> [build-dir]}"
BUILD="${2:-out/build/linux-release}"
INTERVAL="${SHOT_INTERVAL:-8}"
SHOTS="${SHOTS:-8}"

export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
export WAYLAND_DISPLAY="${WAYLAND_DISPLAY:-wayland-1}"
export DISPLAY="${DISPLAY:-:0}"
if [ -z "${XAUTHORITY:-}" ]; then
    for x in /run/user/$(id -u)/xauth_*; do [ -e "$x" ] && export XAUTHORITY="$x" && break; done
fi
export XBE_PERF=1 XBE_MUTE=1

mkdir -p out/shots
# A packaged tree (release.sh) is given by absolute path and already carries its own assets;
# only a relative in-tree build dir gets the symlink back to assets/.
case "$BUILD" in
    /*) ;;
    *) [ -e "$BUILD/assets" ] || ln -sfn ../../../assets "$BUILD/assets" ;;
esac

STEP=""
if [ -n "${DRIVE:-}" ]; then
    STEP="$(mktemp /tmp/bmx-step.XXXXXX)"
    printf 'NONE' > "$STEP"
    export BMX_STEP="$STEP"
fi

LOG="out/shots/${TAG}.log"
: > "$LOG"
# "./$BUILD/..." breaks the moment $BUILD is absolute: it becomes ".//tmp/...".
"$(cd "$BUILD" && pwd)/BMX" >> "$LOG" 2>&1 &
PID=$!
cleanup() { kill -KILL "$PID" 2>/dev/null; [ -n "$STEP" ] && rm -f "$STEP"; }
trap cleanup EXIT
echo "launched pid $PID${STEP:+ (step file $STEP)}"

shot() { spectacle -b -n -a -o "out/shots/${TAG}_$1.png" >/dev/null 2>&1; }
alive() { kill -0 "$PID" 2>/dev/null; }

IFS=',' read -r -a TOKENS <<< "${DRIVE:-}"
n=0
for ((i = 1; i <= SHOTS; i++)); do
    sleep "$INTERVAL"
    if ! alive; then echo "exited before $((i * INTERVAL))s"; break; fi
    shot "$((i * INTERVAL))s"
    echo "shot at $((i * INTERVAL))s -> out/shots/${TAG}_$((i * INTERVAL))s.png"
    if [ "${#TOKENS[@]}" -gt 0 ] && [ "$n" -lt "${#TOKENS[@]}" ]; then
        printf '%s' "${TOKENS[$n]}" > "$STEP"
        echo "pad: ${TOKENS[$n]}"
        n=$((n + 1))
    fi
done

# KEEP=1 leaves the game up, so the owner can take it over from wherever the run reached.
if [ -n "${KEEP:-}" ]; then
    trap - EXIT
    echo "left running as pid $PID (KEEP=1)"
else
    kill -TERM "$PID" 2>/dev/null; sleep 2
    trap - EXIT; cleanup
fi
echo "--- log tail ---"
grep -vE '\[esp\+' "$LOG" | tail -12
echo "--- draws/frame seen ---"
grep -o 'per frame [0-9]* draws' "$LOG" | sort -k3 -n | tail -1
echo "--- present geometry ---"
grep -o 'vulkan: present .*' "$LOG" | tail -1
