#!/bin/bash
# Builds the Android APK, one app for the four games, that recompiles the
# player's own disc on the phone (the app tells which game a disc is): the
# games' runtime and the recompilers (qilin, qilin-disc, qilin-dsp)
# cross-built for Android (ARM64), zig's compiler for ARM64 Linux to compile
# the generated code there, and the app (tools/player-kit/android, as
# package-android.py stages it with its device builder) that runs them
# (DeviceBuild.java).
#
#   build-android-apk.sh <version> <output folder>
#
# Writes <PACKAGE>-<version>-android.apk (ARM64, release, signed:
# QILIN_KEYSTORE below) and <PACKAGE>-<version>-android-selftest.apk (x86_64,
# debug: CI's emulator check, LauncherActivity's qilin.selftest extra, which
# runs without ARM translation; under it zig's static compiler doesn't start)
# to the output folder.
#
# Environment:
#   ANDROID_HOME   the Android SDK, with build-tools 35.0.0 and platform 35
#   ANDROID_NDK    NDK r29 (29.0.14206865), the one the runtime is built with
#   DEVICE_ZIG     zig 0.17.1's executable for aarch64 Linux (checked by package-android.py)
#   DEVICE_ZIG_X86_64  the same for x86_64 Linux, for the self-test APK (needs a Linux PC). Unset, only the
#                  phone's APK is built
#   QILIN_KEYSTORE, QILIN_KEYSTORE_PASSWORD, QILIN_KEY_ALIAS, QILIN_KEY_PASSWORD
#                  the release key (app/build.gradle). Unset, the APK is a test build signed with
#                  this computer's debug key: it installs, but no other computer's build (or a
#                  release) installs over it. A release's version (X.Y.Z) needs the key.
set -euo pipefail
[ $# = 2 ] || { echo "usage: $0 <version> <output folder>" >&2; exit 2; }
version=$1; out=$(mkdir -p "$2" && cd "$2" && pwd)
root=$(cd "$(dirname "$0")/../.." && pwd)
here=$root/tools/player-kit
builds=${QILIN_ANDROID_BUILD:-$root/build-android}

# This project's part: the archives of the runtime, linked whole for each game as a
# check, and the programs the APK carries.
. "$here/games.sh"
kit_targets="qilin qilin-dsp qilin_disc_tool avf_android_kit"
for g in $GAMES; do kit_targets="$kit_targets ${g}_android_link_check"; done
case $version in
    *[!0-9.]*|"") code=1 ;;  # a development build
    *.*.*) [ -n "${QILIN_KEYSTORE:-}" ] || { echo "$version is a release's version: it needs the release key (QILIN_KEYSTORE), or later releases can't update the app" >&2; exit 1; }
       IFS=. read -r major minor patch <<< "$version"
       code=$(( major * 1000000 + minor * 1000 + ${patch:-0} )) ;;
    *) code=1 ;;  # a commit whose name happens to be all digits
esac

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT

# Gradle, once more (twice at most, a minute apart) where a server refused or didn't answer it: Maven
# Central's 429 ended a release's APK. Any other failure is the build's own, and ends it at once.
run_gradle() {
    local try log=$stage/gradle-output.txt
    for try in 1 2 3; do
        if ./gradlew "$@" 2>&1 | tee "$log"; then return 0; fi
        [ "$try" -lt 3 ] || return 1
        grep -Eiq 'status code (429|5[0-9][0-9])|Too Many Requests|timed out|Connection (reset|refused)|Could not (GET|HEAD)|HTTP response code: 5' "$log" || return 1
        echo "A download failed: trying Gradle again in 60 s" >&2
        sleep 60
    done
}

# The Android project for one ABI, built with gradle's tasks: build_apk <abi> <zig> <tasks...>
build_apk() {
    abi=$1; zig=$2; shift 2
    build=$builds/$abi
    "$here/try-again.sh" cmake -S "$root" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-33 -DANDROID_STL=c++_static \
        -DQILIN_PLAYER_KIT=ON -DQILIN_WERROR=ON
    # shellcheck disable=SC2086
    cmake --build "$build" --target $kit_targets --parallel "$(nproc)"
    checked=()
    for g in $GAMES; do checked+=("$build/lib${g}_android_link_check.so"); done
    python3 "$here/check-android-libs.py" --ndk "$ANDROID_NDK" --abi "$abi" "${checked[@]}"
    rm -rf "$stage/licences-$abi"
    sh "$here/licences.sh" "$root" "$build" "$stage/licences-$abi"
    rm -rf "$stage/games-$abi"
    write_game_txt "$stage/games-$abi" "" android-ndk  # the games' descriptions the app reads
    python3 "$here/package-android.py" "$build" --games "$stage/games-$abi" --sdl "$build/_deps/sdl3-src" --licenses "$stage/licences-$abi" \
        --ndk "$ANDROID_NDK" --device-zig "$zig" --abi "$abi" --output "$stage/kit-$abi.zip"
    rm -rf "$stage/project-$abi"
    mkdir "$stage/project-$abi"
    (cd "$stage/project-$abi" && python3 -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall()' "$stage/kit-$abi.zip")
    project=$(find "$stage/project-$abi" -mindepth 1 -maxdepth 1 -type d)
    if [ "$abi" = x86_64 ]; then  # the self-test APK: its tracer, for a program the system call filter stops
        "$ANDROID_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/x86_64-linux-android33-clang" -O2 -Wall -Werror \
            "$here/android/selftest-trace.c" -o "$project/device-builder/jniLibs/x86_64/libqilin_trace.so"
    fi
    chmod +x "$project/gradlew"
    (cd "$project" && run_gradle --no-daemon --max-workers 2 -PqilinDeviceBuilder=device-builder "-PqilinTitle=$DISPLAY_TITLE" \
        -PqilinVersion="$version" -PqilinVersionCode="$code" -PqilinNdk="$ANDROID_NDK" -PqilinAbi="$abi" "$@")
    apks=$project/app/build/outputs/apk
}

build_apk arm64-v8a "$DEVICE_ZIG" assembleRelease
cp "$apks/release/app-release.apk" "$out/$PACKAGE-$version-android.apk"
if [ -n "${DEVICE_ZIG_X86_64:-}" ]; then
    build_apk x86_64 "$DEVICE_ZIG_X86_64" assembleDebug
    cp "$apks/debug/app-debug.apk" "$out/$PACKAGE-$version-android-selftest.apk"
fi
# (As merged: a library's own manifest can bring permissions along.)
asked=$("$ANDROID_HOME/build-tools/35.0.0/aapt2" dump permissions "$out/$PACKAGE-$version-android.apk" | tr -d '\r' | sed '/^package: /d')
asked=$(printf '%s\n' "$asked" | sed "s/^uses-permission: name='android\.permission\.\(.*\)'\$/\1/" | LC_ALL=C sort | tr '\n' ' ')
[ "$asked" = "FOREGROUND_SERVICE FOREGROUND_SERVICE_DATA_SYNC POST_NOTIFICATIONS VIBRATE WAKE_LOCK " ] || { echo "the APK asks for other permissions than its manifest's: $asked" >&2; exit 1; }
"$ANDROID_HOME/build-tools/35.0.0/zipalign" -c -P 16 4 "$out/$PACKAGE-$version-android.apk"
java -jar "$ANDROID_HOME/build-tools/35.0.0/lib/apksigner.jar" verify --print-certs "$out/$PACKAGE-$version-android.apk"
ls -l "$out"
