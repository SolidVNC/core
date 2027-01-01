#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Run test programs in the Android emulator, without a window.
#
# usage: DATA=directory tests/android/run.sh program...
#
#   DATA          The directory with the test data.
#   ANDROID_HOME  The Android SDK. The script adds the emulator to it.
#
# The programs are for x86_64. The computer needs KVM.
set -euo pipefail

image="system-images;android-30;default;x86_64"
tools=$ANDROID_HOME/cmdline-tools/latest/bin
adb=$ANDROID_HOME/platform-tools/adb
work=$(mktemp -d)
emulator=
trap '[ -z "$emulator" ] || kill "$emulator" 2>/dev/null || true; rm -rf "$work"' EXIT

# The program asks for the licenses, thus give it many answers.
"$tools/sdkmanager" --install emulator platform-tools "$image" \
    < <(yes 2>/dev/null) >"$work/sdk.txt" || {
    cat "$work/sdk.txt"
    exit 1
}
export ANDROID_AVD_HOME=$work/avd
mkdir -p "$ANDROID_AVD_HOME"
echo no | "$tools/avdmanager" create avd --name test --package "$image" >/dev/null
"$ANDROID_HOME/emulator/emulator" -avd test -no-window -no-audio -no-boot-anim -no-snapshot \
    -gpu swiftshader_indirect >"$work/emulator.txt" 2>&1 &
emulator=$!

# Wait for the end of the start, with a limit of 5 minutes.
for _ in $(seq 150); do
    sleep 2
    [ "$("$adb" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" != 1 ] || break
done
[ "$("$adb" shell getprop sys.boot_completed | tr -d '\r')" = 1 ] || { tail -n 30 "$work/emulator.txt"; exit 1; }

target=/data/local/tmp/solidvnc
"$adb" shell mkdir -p "$target"
"$adb" push "$DATA" "$target/data" >/dev/null
state=0
for program in "$@"; do
    name=$(basename "$program")
    echo "== $name"
    "$adb" push "$program" "$target/$name" >/dev/null
    "$adb" shell "chmod 755 $target/$name && cd $target && SOLIDVNC_TEST_DATA=$target/data \
        SOLIDVNC_NEEDS_DECODER=1 ./$name" || {
        # Show what the system tells about the decoder.
        echo "FAILED: $name"
        "$adb" logcat -d | grep -iE "codec|c2|omx|linker|binder.*$name" | tail -n 80
        state=1
    }
done
exit $state
