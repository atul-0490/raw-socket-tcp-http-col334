#!/bin/bash
# client.sh IF_A IF_D
# Run once, as root, on a fresh boot. Only ip and sysctl; only these interfaces.
#
# Host on LAN A (10.10.1.10/24) and Link D (10.10.4.2/30). Does not forward.
# Path to the server: LAN B and LAN C via r1 (10.10.1.1), so client -> r1 -> r2 -> server.

set -euo pipefail

if [[ $# -ne 2 ]]; then
    echo "usage: client.sh IF_A IF_D" >&2
    exit 1
fi

IF_A=$1
IF_D=$2

# A4. Global forwarding first: changing it resets every per-interface value.
sysctl -w net.ipv4.ip_forward=0
sysctl -w "net.ipv4.conf.${IF_A}.forwarding=0"
sysctl -w "net.ipv4.conf.${IF_D}.forwarding=0"

# A7. Effective rp_filter is max(all, interface). all=1 is the strict baseline.
# Loose on Link D: server and r2 replies arrive here, but the route back to
# those sources (LAN B, LAN C, r2) points out LAN A. Strict mode would drop them.
sysctl -w net.ipv4.conf.all.rp_filter=1
sysctl -w "net.ipv4.conf.${IF_A}.rp_filter=1"
sysctl -w "net.ipv4.conf.${IF_D}.rp_filter=2"

ip addr add 10.10.1.10/24 dev "$IF_A"
ip addr add 10.10.4.2/30 dev "$IF_D"
ip link set dev "$IF_A" up
ip link set dev "$IF_D" up

# A1, A2. LAN A and Link D are connected. Everything else on B and C goes to r1.
ip route add 10.10.2.0/24 via 10.10.1.1 dev "$IF_A"
ip route add 10.10.3.0/24 via 10.10.1.1 dev "$IF_A"
