#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Run test programs for DOS in DOSBox-X, without a window.
#
# usage: [DATA=directory] tests/dos/run.sh program.exe...
#
#   DATA     The directory with the test data. DOS then also has long names.
#   TIMEOUT  The time limit of each program in seconds. The default is 300.
set -u

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Run one program and show its output.
#   $1  The program.
# The state is 0 if the program ends and tells that all is correct.
run_program() {
    local drive=$work/$(basename "$1" .exe)
    # DOS has no random numbers, thus supply them. Refer to docs/encryption.md.
    mkdir -p "$drive/SETTINGS"
    head -c 32 /dev/urandom >"$drive/SETTINGS/random.dat"
    cp "$1" "$drive/TEST.EXE"
    [ -z "${DATA:-}" ] || cp -r "$DATA" "$drive/data"
    cat >"$work/dosbox.conf" <<END
[sdl]
output=surface
[dosbox]
memsize=64
fastbioslogo=true
startbanner=false
[dos]
ver=7.1
lfn=$([ -n "${DATA:-}" ] && echo true || echo false)
[cpu]
cputype=pentium
core=dynamic
cycles=max
[mixer]
nosound=true
[autoexec]
mount c "$drive"
c:
set SOLIDVNC_TEST_DATA=C:/data
TEST.EXE > OUTPUT.TXT
if not errorlevel 1 echo good > GOOD.TXT
exit
END
    # The emulator ignores the first signal, because it asks before it stops a program.
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout -k 5 "${TIMEOUT:-300}" \
        dosbox-x -conf "$work/dosbox.conf" -nomenu -fastlaunch -exit >"$work/log.txt" 2>&1
    tr -d '\r' <"$drive/OUTPUT.TXT"
    [ -e "$drive/GOOD.TXT" ]
}

state=0
for program in "$@"; do
    echo "== $(basename "$program")"
    run_program "$program" || { echo "FAILED: $program"; tail -n 5 "$work/log.txt"; state=1; }
done
exit $state
