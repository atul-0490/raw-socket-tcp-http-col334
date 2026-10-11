#!/bin/bash

set -euo pipefail

if [[ $# -ne 2 ]]; then
    echo "usage: r1.sh IF_A IF_B" >&2
    exit 1
fi

IF_A=$1
IF_B=$2

# router forwards between the lans
sysctl -w net.ipv4.ip_forward=1
sysctl -w "net.ipv4.conf.${IF_A}.forwarding=1"
sysctl -w "net.ipv4.conf.${IF_B}.forwarding=1"

# strict check is fine here
sysctl -w net.ipv4.conf.all.rp_filter=1
sysctl -w "net.ipv4.conf.${IF_A}.rp_filter=1"
sysctl -w "net.ipv4.conf.${IF_B}.rp_filter=1"

ip addr add 10.10.1.1/24 dev "$IF_A"
ip addr add 10.10.2.1/24 dev "$IF_B"
ip link set dev "$IF_A" up
ip link set dev "$IF_B" up

# one default via router two
ip route add default via 10.10.2.2 dev "$IF_B"
