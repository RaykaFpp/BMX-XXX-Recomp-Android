#!/usr/bin/env bash
# BMX XXX - Android build (arm64-v8a by default).
#
#   ./android/build.sh                 # native library + debug APK
#   ./android/build.sh --release       # native library + signed release APK
#   ./android/build.sh --abi x86_64    # emulator
#   ./android/build.sh --no-gradle     # native library only
#   ./android/build.sh --install       # adb install -r after building
#
# Needs: the Android NDK (r27+), CMake 3.25+, Ninja, a JDK 17 for Gradle, Python 3
# (SPIRV-Tools generates its tables at build time), and the user's own legally
# acquired assets/default.xbe (plus DATA/ and movies/ beside it).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ABI="arm64-v8a"
RUN_GRADLE=1
INSTALL=0
RELEASE=0
NDK_ARG="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"

usage() {
    sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'
    exit "${1:-0}"
}

while [ $# -gt 0 ]; do
    case "$1" in
        --abi) ABI="${2:?--abi needs a value}"; shift 2 ;;
        --abi=*) ABI="${1#*=}"; shift ;;
        --ndk) NDK_ARG="${2:?--ndk needs a path}"; shift 2 ;;
        --ndk=*) NDK_ARG="${1#*=}"; shift ;;
        --no-gradle) RUN_GRADLE=0; shift ;;
        --release) RELEASE=1; shift ;;
        --install) INSTALL=1; shift ;;
        -h|--help) usage 0 ;;
        *) echo "unknown argument: $1" >&2; usage 1 ;;
    esac
done

case "$ABI" in
    arm64-v8a|x86_64) ;;
    *) echo "unsupported ABI: $ABI (this port builds arm64-v8a and x86_64)" >&2; exit 1 ;;
esac

find_ndk() {
    local c s
    for c in "$NDK_ARG" "${ANDROID_NDK_HOME:-}" "${ANDROID_NDK_ROOT:-}" "${NDK_HOME:-}"; do
        if [ -n "$c" ] && [ -f "$c/build/cmake/android.toolchain.cmake" ]; then
            echo "$c"
            return 0
        fi
    done
    for s in "${ANDROID_SDK_ROOT:-}" "${ANDROID_HOME:-}" "$HOME/Android/Sdk" "$HOME/Library/Android/sdk"; do
        [ -d "$s/ndk" ] || continue
        c="$(find "$s/ndk" -mindepth 1 -maxdepth 1 -type d | sort -V | tail -n 1)"
        if [ -n "$c" ] && [ -f "$c/build/cmake/android.toolchain.cmake" ]; then
            echo "$c"
            return 0
        fi
    done
    return 1
}

NDK="$(find_ndk || true)"
if [ -z "$NDK" ]; then
    cat >&2 <<'EOF'
No Android NDK found.

Set ANDROID_NDK_HOME (or pass --ndk) to an NDK r27 or newer, for example:
  export ANDROID_NDK_HOME=$HOME/Android/Sdk/ndk/27.2.12479018
  ./android/build.sh
EOF
    exit 1
fi

for tool in cmake ninja git; do
    command -v "$tool" >/dev/null 2>&1 || { echo "missing build tool: $tool" >&2; exit 1; }
done

if [ ! -f "$ROOT/assets/default.xbe" ]; then
    cat >&2 <<EOF
Put the game files in $ROOT/assets first.

The Android build recompiles the executable and embeds its SHA-1, so it needs
default.xbe (and, to run, DATA/ and movies/ beside it) from your own legally
acquired USA Xbox disc. Nothing from assets/ is committed or packaged in the APK;
the APK expects the game at run time in its app-specific storage (see
docs/android.md).
EOF
    exit 1
fi

echo
echo "  BMX XXX - Android build ($ABI)"
echo "  ================================================"
echo "  NDK: $NDK"
echo

# ---- 1. host tools ---------------------------------------------------------
# xbe_recomp runs during the Android build, so it must exist for this machine.
# The CMake presets assume an x86-64 host; configure directly instead so an
# aarch64 build machine works too.
HOST_BUILD="${XBE_HOST_TOOLS_DIR:-$ROOT/out/build/host-tools}"
if [ ! -x "$HOST_BUILD/xbe_recomp" ]; then
    echo "[1/3] Host tools"
    cmake -S "$ROOT" -B "$HOST_BUILD" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release -DXBE_HOST_TOOLS_ONLY=ON
    cmake --build "$HOST_BUILD" --target xbe_recomp xbe_symbols
else
    echo "[1/3] Host tools: $HOST_BUILD"
fi

# ---- 2. libmain.so ---------------------------------------------------------
BUILD="$ROOT/out/android/$ABI"
echo "[2/3] libmain.so ($ABI)"
cmake -S "$ROOT" -B "$BUILD" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$ABI" \
    -DANDROID_PLATFORM=android-28 \
    -DANDROID_STL=c++_static \
    -DCMAKE_BUILD_TYPE=Release \
    -DXBE_HOST_TOOLS_DIR="$HOST_BUILD"
cmake --build "$BUILD" --target BMX3X

JNI_DIR="$ROOT/android/bmx3x/src/main/jniLibs/$ABI"
mkdir -p "$JNI_DIR"
cp "$BUILD/libmain.so" "$JNI_DIR/libmain.so"
# The build carries -g for native backtraces; the packaged library does not need it,
# and without an explicit strip the debug APK can grow by well over a hundred MB.
# The unstripped copy stays in $BUILD for symbolizing a crash.
# The NDK's toolchain binaries are x86-64 and cannot run on an aarch64 build host,
# and its llvm-strip is a symlink that `-type f` would skip anyway. Prefer a host
# executable that can actually run here; the unstripped $BUILD/libmain.so stays for
# symbolizing crashes.
STRIP=""
for c in /usr/lib/llvm-18/bin/llvm-strip /usr/bin/llvm-strip /usr/local/bin/llvm-strip; do
    if [ -x "$c" ] && "$c" --version >/dev/null 2>&1; then STRIP="$c"; break; fi
done
if [ -z "$STRIP" ]; then
    # last resort: an NDK llvm-strip that is executable on this machine
    for c in $(find "$NDK/toolchains/llvm/prebuilt" -maxdepth 4 -name llvm-strip 2>/dev/null); do
        if [ -x "$c" ] && "$c" --version >/dev/null 2>&1; then STRIP="$c"; break; fi
    done
fi
if [ -z "$STRIP" ]; then
    echo "  error: no runnable llvm-strip; refusing to package an unstripped library" >&2
    exit 1
fi
BEFORE="$(stat -c %s "$JNI_DIR/libmain.so" 2>/dev/null || echo 0)"
"$STRIP" --strip-unneeded "$JNI_DIR/libmain.so"
AFTER="$(stat -c %s "$JNI_DIR/libmain.so" 2>/dev/null || echo 0)"
echo "  stripped libmain.so with $STRIP: $BEFORE -> $AFTER bytes"
if [ "$AFTER" -ge "$BEFORE" ] || [ "$AFTER" -gt 40000000 ]; then
    echo "  error: packaged library was not stripped (still $AFTER bytes)" >&2
    exit 1
fi
echo "      $JNI_DIR/libmain.so"

# ---- 3. APK ----------------------------------------------------------------
APK=""
if [ "$RUN_GRADLE" = 1 ]; then
    echo "[3/3] APK"
    if ! command -v java >/dev/null 2>&1; then
        echo "  java not found; set JAVA_HOME to a JDK 17 and run ./gradlew manually," >&2
        echo "  or re-run with --no-gradle to stop after libmain.so." >&2
        exit 1
    fi
    if [ "$RELEASE" = 1 ]; then
        TYPE=release
        TASK=assembleRelease
    else
        TYPE=debug
        TASK=assembleDebug
    fi
    ( cd "$ROOT/android" && ./gradlew --no-daemon "$TASK" )
    APK="$ROOT/android/bmx3x/build/outputs/apk/$TYPE/bmx3x-$TYPE.apk"
    echo "      $APK"
else
    echo "[3/3] APK: skipped (--no-gradle)"
fi

if [ "$INSTALL" = 1 ]; then
    if [ -z "$APK" ]; then
        echo "--install needs the APK; drop --no-gradle" >&2
        exit 1
    fi
    command -v adb >/dev/null 2>&1 || { echo "adb not found" >&2; exit 1; }
    adb install -r "$APK"
    echo "Installed. Push the game files once (see docs/android.md):"
    echo "  adb shell mkdir -p /sdcard/BMX3X"
    echo "  adb push assets/default.xbe /sdcard/BMX3X/"
fi

# Export the release build into the phone's linked folder, the hand-off the user
# installs from. Debug builds stay in the Gradle output tree.
if [ "$RELEASE" = 1 ] && [ -n "$APK" ] && [ -f "$APK" ]; then
    EXPORT_DIR="$ROOT/BMX3X Recomp"
    if [ -d "$EXPORT_DIR" ]; then
        VER="$(grep -m1 "versionName" "$ROOT/android/bmx3x/build.gradle" | sed -E "s/.*'([^']+)'.*/\1/")"
        EXPORT="$EXPORT_DIR/BMX3X-v${VER}-arm64-release.apk"
        cp "$APK" "$EXPORT"
        echo "  exported: $EXPORT"
    fi
fi

echo
echo "  Done."
echo
