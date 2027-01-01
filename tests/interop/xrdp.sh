#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Test rdpprobe or nativeprobe against xrdp, with a full session of a user.
#
#   sudo tests/interop/xrdp.sh RDPPROBE
#   sudo tests/interop/xrdp.sh NATIVEPROBE native
#
# The script makes the user "solidvnc-test", and removes it at the end. Thus
# start it only on a computer for tests. The service xrdp-sesman must not
# operate, because xrdp always uses its port.
# Needs xrdp, Xvnc (TigerVNC), xterm, xsetroot, xclip, openssl and ImageMagick.
set -euo pipefail
probe=$(realpath "${1:?usage: xrdp.sh PROBE [native]}")
client=${2:-freerdp}
[ "$(id -u)" = 0 ] || { echo "error: start this script with sudo" >&2; exit 2; }
source "$(dirname "$0")/common.sh"
export PROBE_USER=solidvnc-test PROBE_PASSWORD=test1234
home=$work/home

# Stop the session and remove the user, then do the usual work at the end.
# A stopped session can leave its directory for drives, which is a mount.
clean() {
  for _ in $(seq 50); do
    pkill -KILL -u "$PROBE_USER" || true
    umount -l "$home/thinclient_drives" 2>/dev/null || true
    userdel "$PROBE_USER" 2>/dev/null && return
    sleep 0.1
  done
  echo "error: cannot remove the user $PROBE_USER" >&2
}
trap 'clean; kill "${pids[@]}" 2>/dev/null || true; rm -rf "$work"' EXIT

chmod 755 "$work"
useradd --create-home --home-dir "$home" --shell /bin/sh "$PROBE_USER"
echo "$PROBE_USER:$PROBE_PASSWORD" | chpasswd
openssl req -x509 -newkey rsa:2048 -nodes -days 30 -subj /CN=interop \
  -keyout "$work/key.pem" -out "$work/cert.pem" 2>/dev/null
cat >"$work/desktop.sh" <<'EOF'
#!/bin/sh
xsetroot -solid '#3060c0'
exec xterm -geometry 60x12+20+20
EOF
chmod 755 "$work/desktop.sh"
sed "s|^LogFile=.*|LogFile=$work/sesman.log|; s|^EnableSyslog=.*|EnableSyslog=false|
     s|^EnableUserWindowManager=.*|EnableUserWindowManager=false|
     s|^DefaultWindowManager=.*|DefaultWindowManager=$work/desktop.sh|" \
  /etc/xrdp/sesman.ini >"$work/sesman.ini"
cat >"$work/xrdp.ini" <<EOF
[Globals]
ini_version=1
port=tcp://127.0.0.1:5983
security_layer=tls
certificate=$work/cert.pem
key_file=$work/key.pem
ssl_protocols=TLSv1.2, TLSv1.3
autorun=Xvnc
allow_channels=true
max_bpp=32
use_fastpath=both
[Logging]
LogFile=$work/xrdp.log
LogLevel=INFO
EnableSyslog=false
[Channels]
drdynvc=true
cliprdr=true
rdpsnd=true
[Xvnc]
name=Xvnc
lib=libvnc.so
username=ask
password=ask
ip=127.0.0.1
port=-1
EOF
xrdp-sesman -n -c "$work/sesman.ini" >"$work/sesman.out" 2>&1 &
pids+=($!)
wait_port 3350 "$work"/sesman.{out,log}
xrdp -n -c "$work/xrdp.ini" >"$work/xrdp.out" 2>&1 &
pids+=($!)
wait_port 5983 "$work"/xrdp.{out,log}

# Examine one result.
#   $1     the name of the test
#   $2...  the command, which must be successful
expect() {
  local name=$1
  shift
  if "$@"; then
    echo "ok      $name"
  else
    echo "FAILED  $name"
    failed=1
  fi
}

# Connect to the session. All connections have the same session.
#   $1     the name of the log
#   $2...  the options of rdpprobe
connect() {
  local log=$work/$1.log
  shift
  "$probe" "$@" 127.0.0.1::5983 >"$log" 2>&1 || failed=1
  cat "$log" >>"$work/all.log"
}

# Show the logs if a test failed, and stop.
finish() {
  if [ $failed != 0 ]; then
    cat "$home/sound-error" 2>/dev/null || true
    cat "$work/all.log" "$work/xrdp.log" "$work/sesman.log"
  fi
  exit $failed
}

# Our own client does not have the clipboard, the sound or a new size yet. Each
# number of color bits has its own compression. Xvnc cannot use 8 or 15 bits.
if [ "$client" = native ]; then
  for bits in 16 24 32; do
    connect "bits$bits" -d "$bits" -g 900x700 -o "$work/$bits.ppm"
    color=$(convert "$work/$bits.ppm" -format '%[hex:p{800,600}]' info: || true)
    expected=3060C0
    [ "$bits" != 16 ] || expected=3161BD  # The nearest color that 16 bits have.
    echo "bits $bits: color $color" >>"$work/all.log"
    expect "picture-$bits" [ "$color" = "$expected" ]
  done
  connect keys -g 900x700 -q 2000 -m 100,100 -k 'echo "typed ~#{}" >typed
'
  expect keyboard grep -qxF 'typed ~#{}' "$home/typed"
  finish
fi

connect resize -s 900x700 -o "$work/client.ppm"
fingerprint=$(openssl x509 -in "$work/cert.pem" -noout -fingerprint -sha256 | cut -d= -f2)
expect certificate grep -qF "fingerprint: $fingerprint" "$work/resize.log"
expect new-size grep -qF 'size: 900x700' "$work/resize.log"
color=$(convert "$work/client.ppm" -format '%[hex:p{800,600}]' info: || true)
expect picture [ "$color" = 3060C0 ]

# The commands go to the terminal in the session. They copy the clipboard to
# a file, and then put a new text in it.
connect text -q 3000 -m 100,100 -c 'from the client' -k \
  'echo "typed ~#{}" >typed; sleep 1; xclip -o -selection clipboard >clip
printf "from the server" | xclip -selection clipboard
'
expect keyboard grep -qxF 'typed ~#{}' "$home/typed"
expect clipboard-to-server grep -qF 'from the client' "$home/clip"
expect clipboard-from-server grep -qF 'clipboard: from the server' "$work/text.log"

# A program in the session plays one second of sound. It writes to the socket of
# xrdp, as the sound module of xrdp for PulseAudio does.
cat >"$work/play.py" <<'EOF'
import os, socket, struct
server = socket.socket(socket.AF_UNIX)
path = os.environ["XRDP_PULSE_SINK_SOCKET"]
if "/" not in path:
    path = os.path.join(os.environ["XRDP_SOCKET_PATH"], path)
server.connect(path)
sound = struct.pack("<hh", 1000, -2000) * 44100
for start in range(0, len(sound), 8192):
    part = sound[start:start + 8192]
    server.sendall(struct.pack("<II", 0, len(part) + 8) + part)
EOF
connect sound -a "$work/sound.raw" -q 3000 -k "python3 $work/play.py 2>sound-error
"
expect sound-format grep -qF 'sound: 44100 Hz, 2 channels' "$work/sound.log"
expect sound-samples python3 - "$work/sound.raw" <<'EOF'
import sys
sound = open(sys.argv[1], "rb").read()
# FreeRDP can drop parts that come too early, because the test does not wait.
correct = sound.count(bytes([0xE8, 3, 0x30, 0xF8]))
sys.exit(0 if correct * 4 > max(len(sound) * 0.95, 8192) else f"{correct} of {len(sound) // 4}")
EOF
finish
