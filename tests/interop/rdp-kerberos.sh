#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Test the sign-in of an RDP probe with Kerberos. The server is the shadow
# server of FreeRDP. It has no password, thus only a ticket is correct.
#
#   SERVICE=TERMSRV tests/interop/kerberos.sh tests/interop/rdp-kerberos.sh PROBE
#
# Needs freerdp-shadow-cli3, Xvfb and xsetroot.
set -euo pipefail
probe=$(realpath "${1:?usage: rdp-kerberos.sh PROBE}")
source "$(dirname "$0")/common.sh"

# Connect to the server.
#   $1  the user name
#   $2  the password
connect() {
  PROBE_USER=$1 PROBE_PASSWORD=$2 "$probe" -t 15 -q 700 -o "$work/client.ppm" localhost::5986 \
    >"$work/log" 2>&1
}

# Write the result of a test.
#   $1  the name of the test
#   $2  the status: 0 is correct
report() {
  if [ "$2" = 0 ]; then
    echo "ok      $1"
  else
    echo "FAILED  $1"
    cat "$work/log"
    tail -n 30 "$work/server.log"
    failed=1
  fi
}

Xvfb :81 -screen 0 640x480x24 >"$work/xvfb.log" 2>&1 &
pids+=($!)
wait_display :81
DISPLAY=:81 xsetroot -solid '#3060c0'
: >"$work/empty"
HOME=$work DISPLAY=:81 freerdp-shadow-cli3 /port:5986 /bind-address:127.0.0.1 /sec:nla \
  "/sam-file:$work/empty" "/keytab:${KRB5_KTNAME#FILE:}" >"$work/server.log" 2>&1 &
pids+=($!)
wait_port 5986

for user in 'solidvnc.test\sam' sam@SOLIDVNC.TEST; do
  status=0
  connect "$user" secret || status=$?
  report "kerberos $user" $status
done
status=1
if ! connect 'solidvnc.test\sam' wrong && grep -qF "did not accept the user name" "$work/log"; then status=0; fi
report "kerberos wrong password" $status
exit $failed
