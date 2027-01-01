#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Test the server side with the viewer of TigerVNC on this computer.
#
#   tests/interop/server.sh VNCDEMO [VNCPROBE]
#
#   VNCDEMO   the path of the vncdemo program
#   VNCPROBE  the path of the vncprobe program. It gets a video. This computer
#             must have H.264 functions (GStreamer with openh264).
#
# The picture of the viewer must be the same as the picture of the server.
# Needs xtigervncviewer, vncpasswd, Xvfb, xsetroot and ImageMagick.
set -euo pipefail
demo=$(realpath "${1:?usage: server.sh VNCDEMO}")
source "$(dirname "$0")/common.sh"
export VNC_USER=sam VNC_USERNAME=sam VNC_PASSWORD=test1234  # vncdemo and TigerVNC
export PROBE_USER=sam PROBE_PASSWORD=test1234                # vncprobe

convert -size 640x480 plasma:navy-orange -seed 7 \
  -fill white -draw "rectangle 40,40 300,200" -fill black -pointsize 18 \
  -draw "text 60,90 'SolidVNC 0123456789'" -depth 8 "$work/server.ppm"
"$demo" -p 5981 -c "$work/cert.pem" -b 0 -v -n -m 30 "$work/server.ppm" >>"$work/log" &
pids+=($!)
Xvfb :81 -screen 0 640x480x24 >"$work/xvfb.log" 2>&1 &
pids+=($!)
wait_display :81
wait_port 5981
export DISPLAY=:81

port=5981

# Start the viewer and compare the pictures.
#   $1     the name of the test
#   $2     the largest permitted difference, from 0 (the same) to 1
#   $3...  options for the viewer
check() {
  local name=$1 limit=$2 difference='' viewer
  shift 2
  : >"$work/log"
  xtigervncviewer -FullScreen -RemoteResize=0 -AlertOnFatalError=0 -ReconnectOnError=0 \
    -X509CA="$work/cert.pem" "$@" localhost::$port >"$work/viewer.log" 2>&1 &
  viewer=$!
  pids+=($viewer)
  for _ in $(seq 40); do
    sleep 0.25
    import -window root "$work/client.ppm"
    # The second number is the difference from 0 to 1.
    difference=$(compare -metric RMSE "$work/client.ppm" "$work/server.ppm" null: 2>&1 |
      sed 's/.*(\(.*\))/\1/' || true)
    if awk "BEGIN { exit !($difference <= $limit) }"; then
      echo "ok      $name ($(grep -m 1 security "$work/log"))"
      kill "$viewer"
      return
    fi
  done
  echo "FAILED  $name, difference: $difference"
  cat "$work/log" "$work/viewer.log"
  kill "$viewer" 2>/dev/null || true
  failed=1
}

for encoding in Raw Hextile ZRLE Tight; do
  check "viewer-$encoding" 0 -AutoSelect=0 -FullColor=1 -PreferredEncoding=$encoding
done
# 256 and 64 colors, thus the pictures are not the same.
check viewer-256-colors 0.1 -AutoSelect=0 -FullColor=0 -LowColorLevel=2 -PreferredEncoding=ZRLE
check viewer-64-colors 0.2 -AutoSelect=0 -FullColor=0 -LowColorLevel=1 -PreferredEncoding=Tight
for types in X509Plain X509Vnc X509None VncAuth None; do
  check "viewer-$types" 0 -SecurityTypes=$types
done

# TigerVNC also knows H.264, but it must not get it: version 1.13 writes out of
# its memory. After the video, the picture must be the same again.
"$demo" -p 5982 -c "$work/cert.pem" -b 0 -n -f 90 "$work/server.ppm" >"$work/video.log" &
pids+=($!)
wait_port 5982
port=5982
check viewer-video 0
if grep "^video" "$work/video.log"; then
  echo "FAILED  TigerVNC got H.264"
  failed=1
fi

# The client of this library gets the video.
if [ -n "${2:-}" ]; then
  "$2" -e h264 -o "$work/video.ppm" localhost::5982 >"$work/probe.log" || failed=1
  if cmp "$work/video.ppm" "$work/server.ppm" && grep -q "^video: 320x240$" "$work/video.log"; then
    echo "ok      vncprobe-video"
  else
    echo "FAILED  vncprobe-video"
    cat "$work/video.log" "$work/probe.log"
    failed=1
  fi
fi
exit $failed
