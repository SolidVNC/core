#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Test vncprobe against real VNC servers on this computer.
#
#   tests/interop/run.sh VNCPROBE [RECORDINGS]
#
#   VNCPROBE    the path of the vncprobe program
#   RECORDINGS  a directory for new recordings (optional)
#
# For each server and each encoding, the picture of the client must be the
# same as the picture of the X server. With RECORDINGS, the script does not
# compare. It makes small recordings and their list for test_recordings.cpp.
# Needs Xvnc (TigerVNC), x11vnc, Xvfb,
# xterm, xsetroot, hsetroot and ImageMagick.
set -euo pipefail
probe=$(realpath "${1:?usage: run.sh VNCPROBE [RECORDINGS]}")
recordings=${2:-}
size=640x480
if [ -n "$recordings" ]; then
  recordings=$(realpath "$recordings")
  size=200x150
  : >"$recordings/recordings.txt"
fi
work=$(mktemp -d)
pids=()
trap 'kill "${pids[@]}" 2>/dev/null || true; wait 2>/dev/null || true; rm -rf "$work"' EXIT
export VNC_PASSWORD=test1234
failed=0
row=0

# Wait until a display accepts connections.
#   $1  the display, for example ":71"
wait_display() {
  for _ in $(seq 100); do
    DISPLAY=$1 xsetroot -cursor_name left_ptr 2>/dev/null && return
    sleep 0.1
  done
  echo "error: display $1 did not start" >&2
  exit 1
}

# Wait until a TCP port accepts connections.
#   $1  the port
wait_port() {
  for _ in $(seq 100); do
    (exec 3<>"/dev/tcp/127.0.0.1/$1") 2>/dev/null && return
    sleep 0.1
  done
  echo "error: port $1 did not open" >&2
  exit 1
}

# Draw a picture with a photo area, one-color areas and text.
#   $1  the display
paint() {
  export DISPLAY=$1
  convert -size 640x480 plasma:navy-orange -seed 7 \
    -fill white -draw "rectangle 40,40 300,200" \
    -fill black -pointsize 18 -draw "text 60,90 'SolidVNC 0123456789'" \
    -fill red -draw "circle 480,340 480,420" -depth 8 "$work/root.png"
  hsetroot -center "$work/root.png" >/dev/null
  xterm -geometry 50x10+10+90 -bg black -fg white -e \
    "printf 'The quick brown fox\n%.0s' 1 2 3 4 5 6; printf '\e[?25l'; sleep 600" &
  pids+=($!)
  sleep 2
}

# Make a recording, and add its name, its number of updates, the FNV-1a value
# of its last picture and the encodings of the client to the list.
#   $1     the name of the recording
#   $2     the address of the VNC server
#   $3...  more options for vncprobe
record() {
  local name=$1.rec address=$2
  shift 2
  "$probe" -q 400 -o "$work/client.ppm" -r "$recordings/$name" "$@" "$address" >"$work/log"
  python3 - "$work/client.ppm" "$work/log" "$name" >>"$recordings/recordings.txt" <<'EOF'
import sys
value = 14695981039346656037
for byte in open(sys.argv[1], "rb").read().split(b"\n", 3)[3]:
    value = (value ^ byte) * 1099511628211 % 2**64
log = dict(line.rstrip("\n").split(": ", 1) for line in open(sys.argv[2]))
print(sys.argv[3], log["updates"], f"{value:016x}", log["encodings"])
EOF
}

# Compare the picture of the client with the picture of the X server.
#   $1     the name of the test
#   $2     the address of the VNC server
#   $3...  more options for vncprobe
check() {
  if [ -n "$recordings" ]; then
    record "$@"
    return
  fi
  local name=$1 address=$2
  shift 2
  # A TigerVNC server draws the pointer in the picture until the client moves
  # it to a new position.
  row=$((row + 1))
  if "$probe" -q 400 -m "300,$row" -o "$work/client.ppm" "$@" "$address" >"$work/log" 2>&1 &&
    import -window root "$work/server.ppm" &&
    [ "$(compare -metric AE "$work/client.ppm" "$work/server.ppm" null: 2>&1 | cut -d' ' -f1)" = 0 ]; then
    echo "ok      $name"
  else
    echo "FAILED  $name"
    cat "$work/log"
    failed=1
  fi
}

# TigerVNC, without a password.
Xvnc :71 -geometry $size -depth 24 -SecurityTypes None -rfbport 5971 \
  -AlwaysShared -localhost >"$work/xvnc.log" 2>&1 &
pids+=($!)
wait_display :71
paint :71
for encoding in raw rre hextile zrle tight; do
  check "tigervnc-$encoding" 127.0.0.1::5971 -e copyrect -e $encoding
done
check tigervnc-default 127.0.0.1::5971

# TigerVNC, with the old VNC password. The file has "test1234".
printf '%s\n' "$VNC_PASSWORD" | vncpasswd -f >"$work/passwd"
Xvnc :72 -geometry 200x150 -depth 24 -SecurityTypes VncAuth -rfbport 5972 \
  -PasswordFile "$work/passwd" -localhost >"$work/xvnc2.log" 2>&1 &
pids+=($!)
wait_display :72
DISPLAY=:72 xsetroot -solid '#3060c0'
DISPLAY=:72 check tigervnc-password 127.0.0.1::5972
if VNC_PASSWORD=wrong "$probe" 127.0.0.1::5972 >"$work/log" 2>&1; then
  echo "FAILED  tigervnc-wrong-password"
  failed=1
else
  echo "ok      tigervnc-wrong-password ($(tail -n 1 "$work/log"))"
fi
[ -n "$recordings" ] || DISPLAY=:72 check tigervnc-resize 127.0.0.1::5972 -s 400x300

# x11vnc uses LibVNCServer, which has its own encoders.
Xvfb :73 -screen 0 ${size}x24 >"$work/xvfb.log" 2>&1 &
pids+=($!)
wait_display :73
paint :73
x11vnc -display :73 -rfbport 5973 -localhost -forever -shared -nopw -noxdamage \
  -cursor none >"$work/x11vnc.log" 2>&1 &
pids+=($!)
wait_port 5973
for encoding in raw rre hextile zlib zrle tight; do
  check "x11vnc-$encoding" 127.0.0.1::5973 -e copyrect -e $encoding
done
exit $failed
