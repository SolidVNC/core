#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Test rdpprobe against the shadow server of FreeRDP on this computer.
#
#   tests/interop/rdp.sh RDPPROBE
#
# The picture of the client must be almost the same as the picture of the X
# server, because RDP has no exact encoding for all pictures.
# Needs freerdp-shadow-cli3, Xvfb, xterm, xsetroot and ImageMagick.
set -euo pipefail
probe=$(realpath "${1:?usage: rdp.sh RDPPROBE}")
source "$(dirname "$0")/common.sh"
export PROBE_USER=sam PROBE_PASSWORD=test1234 HOME=$work

# Start a shadow server on display :81.
#   $1     the port
#   $2...  the options for its security
serve() {
  local port=$1
  shift
  DISPLAY=:81 freerdp-shadow-cli3 "/port:$port" /bind-address:127.0.0.1 "$@" \
    >"$work/shadow$port.log" 2>&1 &
  pids+=($!)
  wait_port "$port"
}

# Connect, and compare the picture of the client with that of the X server.
#   $1     the name of the test
#   $2     the port
#   $3...  more options for rdpprobe
check() {
  local name=$1 port=$2 difference=
  shift 2
  if "$probe" -q 700 -o "$work/client.ppm" "$@" "127.0.0.1::$port" >"$work/log" 2>&1 &&
    DISPLAY=:81 import -window root "$work/server.ppm"; then
    difference=$(compare -fuzz 25% -metric AE "$work/client.ppm" "$work/server.ppm" null: 2>&1 || true)
  fi
  if [ "${difference%% *}" = 0 ]; then
    echo "ok      $name"
  else
    echo "FAILED  $name, different pixels: ${difference:-the program failed}"
    cat "$work/log"
    failed=1
  fi
}

# Connect to a server that must refuse, and look for the message.
#   $1  the name of the test
#   $2  the port
#   $3  the message
refuse() {
  if "$probe" -t 10 "127.0.0.1::$2" >"$work/log" 2>&1 || ! grep -qF "$3" "$work/log"; then
    echo "FAILED  $1"
    cat "$work/log"
    failed=1
  else
    echo "ok      $1 ($(tail -n 1 "$work/log"))"
  fi
}

Xvfb :81 -screen 0 640x480x24 >"$work/xvfb.log" 2>&1 &
pids+=($!)
wait_display :81
DISPLAY=:81 xsetroot -solid '#3060c0'
DISPLAY=:81 xterm -geometry 50x10+20+20 -bg black -fg white -e \
  "printf 'The quick brown fox\n%.0s' 1 2 3 4 5 6; printf '\e[?25l'; sleep 600" &
pids+=($!)
sleep 2

# The server compares the password with this NT hash of "test1234".
echo "sam:::3b1b47e42e0463276e3ded6cef349f93:::" >"$work/sam"
serve 5981 /sec:nla "/sam-file:$work/sam"
serve 5982 /sec:tls -auth

# These servers have a smaller number of encodings in the graphics pipeline.
serve 5983 /sec:tls -auth -gfx-avc420 -gfx-avc444 -gfx-rfx -gfx-planar
serve 5984 /sec:tls -auth -gfx-avc420 -gfx-avc444 -gfx-rfx -gfx-progressive
serve 5985 /sec:tls -auth -gfx-avc420 -gfx-avc444 -gfx-rfx -gfx-progressive -gfx-planar

check nla 5981
check nla-256-bit 5981 -b 256
check tls 5982
check graphics-progressive 5983
check graphics-planar 5984
check graphics-plain 5985
PROBE_PASSWORD=wrong refuse nla-wrong-password 5981 "did not accept the user name"
exit $failed
