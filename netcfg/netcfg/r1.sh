#!/bin/bash
# r1.sh IF_A IF_B
# Run once, as root, on a fresh boot. Only ip and sysctl; only these interfaces.
#
# Router between LAN A (10.10.1.1/24) and LAN B (10.10.2.1/24).
# One default via r2 covers every network r1 is not attached to.

set -euo pipefail

if [[ $# -ne 2 ]]; then
    echo "usage: r1.sh IF_A IF_B" >&2
    exit 1
fi

IF_A=$1
IF_B=$2

# A4. Global forwarding first: changing it resets every per-interface value.
sysctl -w net.ipv4.ip_forward=1
sysctl -w "net.ipv4.conf.${IF_A}.forwarding=1"
sysctl -w "net.ipv4.conf.${IF_B}.forwarding=1"

# A7. Forward and return traffic through r1 use the same interface, so strict stays.
sysctl -w net.ipv4.conf.all.rp_filter=1
sysctl -w "net.ipv4.conf.${IF_A}.rp_filter=1"
sysctl -w "net.ipv4.conf.${IF_B}.rp_filter=1"

ip addr add 10.10.1.1/24 dev "$IF_A"
ip addr add 10.10.2.1/24 dev "$IF_B"
ip link set dev "$IF_A" up
ip link set dev "$IF_B" up

# A5. Exactly one non-connected route. LAN C and Link D are both reached through r2.
ip route add default via 10.10.2.2 dev "$IF_B"
