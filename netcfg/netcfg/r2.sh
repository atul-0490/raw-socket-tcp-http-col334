#!/bin/bash
# r2.sh IF_B IF_C IF_D
# Run once, as root, on a fresh boot. Only ip and sysctl; only these interfaces.
#
# Router on LAN B (10.10.2.2/24), LAN C (10.10.3.1/24) and Link D (10.10.4.1/30).
# No default route. The client is reached over Link D; the rest of LAN A via r1.

set -euo pipefail

if [[ $# -ne 3 ]]; then
    echo "usage: r2.sh IF_B IF_C IF_D" >&2
    exit 1
fi

IF_B=$1
IF_C=$2
IF_D=$3

# A4. Global forwarding first: changing it resets every per-interface value.
sysctl -w net.ipv4.ip_forward=1
sysctl -w "net.ipv4.conf.${IF_B}.forwarding=1"
sysctl -w "net.ipv4.conf.${IF_C}.forwarding=1"
sysctl -w "net.ipv4.conf.${IF_D}.forwarding=1"

# A7. Effective rp_filter is max(all, interface).
# Loose on LAN B: client -> server packets (source 10.10.1.10) arrive here, but
# the route back to 10.10.1.10 leaves on Link D. Strict mode would drop them.
# LAN C and Link D are symmetric, so they stay strict.
sysctl -w net.ipv4.conf.all.rp_filter=1
sysctl -w "net.ipv4.conf.${IF_B}.rp_filter=2"
sysctl -w "net.ipv4.conf.${IF_C}.rp_filter=1"
sysctl -w "net.ipv4.conf.${IF_D}.rp_filter=1"

ip addr add 10.10.2.2/24 dev "$IF_B"
ip addr add 10.10.3.1/24 dev "$IF_C"
ip addr add 10.10.4.1/30 dev "$IF_D"
ip link set dev "$IF_B" up
ip link set dev "$IF_C" up
ip link set dev "$IF_D" up

# A1, A3, A6. No default route.
# /24 via r1 keeps 10.10.1.1 reachable. Pointing the whole /24 at Link D would
# send 10.10.1.1 to the client, which does not forward, so r1 would be unreachable.
# /32 is longer, so packets for the client itself go out Link D (server -> r2 -> client).
ip route add 10.10.1.0/24 via 10.10.2.1 dev "$IF_B"
ip route add 10.10.1.10/32 via 10.10.4.2 dev "$IF_D"
