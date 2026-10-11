#!/bin/bash

set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "usage: server.sh IF_C" >&2
    exit 1
fi

IF_C=$1

# this host does not forward
sysctl -w net.ipv4.ip_forward=0
sysctl -w "net.ipv4.conf.${IF_C}.forwarding=0"

# strict check stays enabled
sysctl -w net.ipv4.conf.all.rp_filter=1
sysctl -w "net.ipv4.conf.${IF_C}.rp_filter=1"

ip addr add 10.10.3.10/24 dev "$IF_C"
ip link set dev "$IF_C" up

# default route points at r2
ip route add default via 10.10.3.1 dev "$IF_C"
