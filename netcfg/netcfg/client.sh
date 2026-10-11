#!/bin/bash

set -euo pipefail

if [[ $# -ne 2 ]]; then
    echo "usage: client.sh IF_A IF_D" >&2
    exit 1
fi

IF_A=$1
IF_D=$2

# this host does not forward
sysctl -w net.ipv4.ip_forward=0
sysctl -w "net.ipv4.conf.${IF_A}.forwarding=0"
sysctl -w "net.ipv4.conf.${IF_D}.forwarding=0"

# loose check only on d
sysctl -w net.ipv4.conf.all.rp_filter=1
sysctl -w "net.ipv4.conf.${IF_A}.rp_filter=1"
sysctl -w "net.ipv4.conf.${IF_D}.rp_filter=2"

ip addr add 10.10.1.10/24 dev "$IF_A"
ip addr add 10.10.4.2/30 dev "$IF_D"
ip link set dev "$IF_A" up
ip link set dev "$IF_D" up

# other networks leave through r1
ip route add 10.10.2.0/24 via 10.10.1.1 dev "$IF_A"
ip route add 10.10.3.0/24 via 10.10.1.1 dev "$IF_A"
