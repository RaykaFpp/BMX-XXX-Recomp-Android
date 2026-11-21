#!/usr/bin/env bash
# Apply the SDK changes this port needs to a fresh checkout of the sdk submodule.
#
# The Android port lives partly in the game repository (android/, src/common/input_touch.*)
# and partly in the SDK (SDL host, Vulkan surface lifecycle, portable CPU code). The SDK is
# a submodule; patches/0001-android-sdk.patch carries those changes so they can be reviewed
# and re-applied instead of living as an undocumented local edit.
#
#   ./android/apply-sdk-patches.sh          apply to sdk/
#   ./android/apply-sdk-patches.sh --check  only test whether they apply
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDK="$ROOT/sdk"
CHECK=0
[ "${1:-}" = "--check" ] && CHECK=1

if [ ! -d "$SDK/.git" ] && [ ! -f "$SDK/.git" ]; then
    echo "sdk/ is not initialised; run: git submodule update --init --recursive" >&2
    exit 1
fi
if [ -n "$(git -C "$SDK" status --porcelain)" ]; then
    echo "sdk/ already has local changes; refusing to stack patches on top." >&2
    echo "Reset it first (git -C sdk checkout -- .) or apply by hand." >&2
    exit 1
fi

shopt -s nullglob
patches=("$ROOT"/android/patches/*.patch)
if [ ${#patches[@]} -eq 0 ]; then
    echo "no patches in android/patches/" >&2
    exit 1
fi

for p in "${patches[@]}"; do
    echo "checking $(basename "$p")"
    git -C "$SDK" apply --check "$p"
    if [ "$CHECK" = 0 ]; then
        git -C "$SDK" apply "$p"
        echo "applied  $(basename "$p")"
    fi
done

echo "sdk/ is ready for the Android build."
