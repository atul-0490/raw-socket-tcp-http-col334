#!/bin/bash
# server.sh IF_C
# Run once, as root, on a fresh boot. Only ip and sysctl; only this interface.
#
# Host on LAN C (10.10.3.10/24). Does not forward. Strict rp_filter.
# Default via r2: r2 sends the client over Link D and the rest of LAN A through r1.

set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "usage: server.sh IF_C" >&2
    exit 1
fi

IF_C=$1

# A4. Global forwarding first: changing it resets every per-interface value.
sysctl -w net.ipv4.ip_forward=0
sysctl -w "net.ipv4.conf.${IF_C}.forwarding=0"

# A7. Must stay strict. Every packet enters and leaves on LAN C.
sysctl -w net.ipv4.conf.all.rp_filter=1
sysctl -w "net.ipv4.conf.${IF_C}.rp_filter=1"

ip addr add 10.10.3.10/24 dev "$IF_C"
ip link set dev "$IF_C" up

# A1, A3. LAN C is connected. LAN A, LAN B and Link D are reached through r2.
ip route add default via 10.10.3.1 dev "$IF_C"
