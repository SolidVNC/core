#!/bin/bash
# SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#
# Test the direct connections with the routers of Linux and with coturn. Each
# computer is a network namespace, thus the system does not change.
#
#   client - router1 - internet (with coturn) - router2 - server
#
# Usage: p2p.sh P2PPROBE [GATEWAY]
#   GATEWAY  The program solidvnc-gateway. With it, the script also tests the
#            codes, and a TURN server with passwords from the gateway.
# It needs root and the packages coturn, iproute2 and iptables.
set -euo pipefail
probe=$(realpath "$1")
gateway=${2:+$(realpath "$2")}
source "$(dirname "$0")/common.sh"
spaces=(client router1 internet router2 server)

# Remove the namespaces, and the parts of common.sh.
clean() {
  kill "${pids[@]}" 2>/dev/null || true
  wait 2>/dev/null || true
  for space in "${spaces[@]}"; do ip netns del "p2p-$space" 2>/dev/null || true; done
  rm -rf "$work"
}
trap clean EXIT

# Run a command in a namespace.
#   $1     the name
#   $2...  the command
on() { local space=$1; shift; ip netns exec "p2p-$space" "$@"; }

# Connect two namespaces with a cable.
#   $1, $2  the first name and its address
#   $3, $4  the second name and its address
connect() {
  ip link add "to-$3" netns "p2p-$1" type veth peer name "to-$1" netns "p2p-$3"
  on "$1" ip address add "$2" dev "to-$3"
  on "$3" ip address add "$4" dev "to-$1"
  on "$1" ip link set "to-$3" up
  on "$3" ip link set "to-$1" up
}

for space in "${spaces[@]}"; do
  ip netns add "p2p-$space"
  on "$space" ip link set lo up
done
connect client 192.168.1.2/24 router1 192.168.1.1/24
connect server 192.168.2.2/24 router2 192.168.2.1/24
connect router1 203.0.113.2/30 internet 203.0.113.1/30
connect router2 203.0.113.6/30 internet 203.0.113.5/30
on internet ip address add 198.51.100.1/32 dev lo
on client ip route add default via 192.168.1.1
on server ip route add default via 192.168.2.1
on router1 ip route add default via 203.0.113.1
on router2 ip route add default via 203.0.113.5
for space in router1 internet router2; do on "$space" sysctl -qw net.ipv4.ip_forward=1; done

openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes -subj /CN=turn -days 2 \
  -keyout "$work/turn-key.pem" -out "$work/turn-cert.pem" 2>/dev/null
on internet turnserver -n -L 198.51.100.1 -E 198.51.100.1 -u user:secret -r test --lt-cred-mech --no-dtls \
  --cert "$work/turn-cert.pem" --pkey "$work/turn-key.pem" \
  --no-cli --pidfile "$work/pid" --db "$work/db" --log-file "$work/turn.log" --simple-log >/dev/null 2>&1 &
pids+=($!)
sleep 1

# Set the rules of a router.
#   $1  the number
#   $2  "same" for one public port, "changing" for a port for each destination,
#       "blocked" to permit only the TURN server, or "tcp" to permit only TCP
set_router() {
  local out=to-internet options=
  on "router$1" iptables -t nat -F
  on "router$1" iptables -F
  [ "$2" != changing ] || options=--random-fully
  on "router$1" iptables -t nat -A POSTROUTING -o $out -j MASQUERADE $options
  [ "$2" != blocked ] || on "router$1" iptables -A FORWARD -o $out ! -d 198.51.100.1 -j DROP
  [ "$2" != tcp ] || on "router$1" iptables -A FORWARD -o $out ! -p tcp -j DROP
  # Without the first rule, a packet that comes too early keeps its port busy. Home routers have this rule.
  on "router$1" iptables -A INPUT -i $out -j DROP
  on "router$1" iptables -A FORWARD -i $out -m conntrack ! --ctstate ESTABLISHED -j DROP
}

# Connect the two computers, and examine the path.
#   $1, $2  the kinds of the routers
#   $3      the correct path
#   $4...   more options
check() {
  local first=$1 second=$2 path=$3 result
  shift 3
  set_router 1 "$first"
  set_router 2 "$second"
  rm -f "$work"/{a,b}
  mkfifo "$work"/{a,b}
  # Each program writes its offer in the input of the other one.
  on server "$probe" server -s 198.51.100.1 -t user:secret@198.51.100.1 "$@" <"$work/a" >"$work/b" &
  result=$(on client "$probe" client -s 198.51.100.1 -t user:secret@198.51.100.1 "$@" <"$work/b" | tee >(head -n 1 >"$work/a") | tail -n 1) || true
  wait $! || true
  echo "$first and $second routers: $result"
  if [[ $result != "path $path,"* ]]; then
    echo "error: the path is not $path" >&2
    failed=1
  fi
}

# Connect the two computers with a code of the gateway, and examine the path.
#   $1, $2  the kinds of the routers
#   $3      the correct path
check_gateway() {
  local result code
  set_router 1 "$1"
  set_router 2 "$2"
  rm -f "$work/code"
  mkfifo "$work/code"
  on server "$probe" server -g 198.51.100.1 >"$work/code" 2>/dev/null &
  read -r -t 20 code <"$work/code"
  result=$(on client "$probe" client -g 198.51.100.1 -c "$code" 2>&1 | tail -n 1) || true
  wait $! || true
  echo "$1 and $2 routers, with a gateway: $result"
  if [[ $result != "path $3,"* ]]; then
    echo "error: the path is not $3" >&2
    failed=1
  fi
}

check same same public
check same changing relayed
check changing changing relayed
check same blocked relayed
check blocked blocked relayed
check same same relayed -r yes
check tcp same relayed -T user:secret@198.51.100.1
check tcp tcp relayed -L user:secret@198.51.100.1
if [ -n "$gateway" ]; then
  echo secret >"$work/secret"
  on internet turnserver -n -L 198.51.100.1 -p 3479 -E 198.51.100.1 -r test --use-auth-secret \
    --static-auth-secret secret --no-tls --no-dtls --no-cli --pidfile "$work/pid2" --db "$work/db2" \
    --log-file "$work/turn2.log" --simple-log >/dev/null 2>&1 &
  pids+=($!)
  on internet "$gateway" -listen 198.51.100.1:5990 -data "$work" -turn :3479 -turn-tcp :3479 -turn-secret-file "$work/secret" \
    >"$work/turn-gateway.log" 2>&1 &
  pids+=($!)
  sleep 1
  check_gateway same same public
  check_gateway same changing relayed
  check_gateway blocked blocked relayed
  check_gateway tcp tcp relayed
fi
[ $failed = 0 ] || tail -n 50 "$work"/turn*.log
exit $failed
