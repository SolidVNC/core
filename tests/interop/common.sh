# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# The parts that the interop scripts share. Each script reads this file.
work=$(mktemp -d)
pids=()  # The programs to stop at the end.
trap 'kill "${pids[@]}" 2>/dev/null || true; wait 2>/dev/null || true; rm -rf "$work"' EXIT
failed=0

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

# Wait until a local TCP port accepts connections, with IPv4 or IPv6. If it does not, show the logs.
#   $1     the port
#   $2...  the logs of the program that opens the port
wait_port() {
  for _ in $(seq 100); do
    for address in 127.0.0.1 ::1; do
      (exec 3<>"/dev/tcp/$address/$1") 2>/dev/null && return
    done
    sleep 0.1
  done
  echo "error: port $1 did not open" >&2
  shift
  [ $# = 0 ] || cat "$@" >&2 || true
  exit 1
}
