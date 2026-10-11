#!/bin/bash

set -euo pipefail

if [[ $# -ne 3 ]]; then
    echo "usage: r2.sh IF_B IF_C IF_D" >&2
    exit 1
fi

IF_B=$1
IF_C=$2
IF_D=$3

# forward across all three links
sysctl -w net.ipv4.ip_forward=1
sysctl -w "net.ipv4.conf.${IF_B}.forwarding=1"
sysctl -w "net.ipv4.conf.${IF_C}.forwarding=1"
sysctl -w "net.ipv4.conf.${IF_D}.forwarding=1"

# loose check only on b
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

# longer route reaches the client
ip route add 10.10.1.0/24 via 10.10.2.1 dev "$IF_B"
ip route add 10.10.1.10/32 via 10.10.4.2 dev "$IF_D"
