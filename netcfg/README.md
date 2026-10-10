# COL334 Assignment 3

## Team

| Name | Entry number |
|---|---|
| TODO | TODO |
| TODO | TODO |

## Language and toolchain

C++17, built with g++ (gcc 11) on Ubuntu 22.04 (x86-64). Standard library and POSIX headers only.

## Build

Run `make` in the top-level directory. It builds `build/http_client` and `build/http_server`.
`make test` runs the checksum and header tests. `make clean` removes `build/`.

## Run

Network configuration (once per boot, as root, interface names as arguments):

```
sudo bash netcfg/client.sh IF_A IF_D
sudo bash netcfg/r1.sh IF_A IF_B
sudo bash netcfg/r2.sh IF_B IF_C IF_D
sudo bash netcfg/server.sh IF_C
```

Client and server (as root, because they use raw sockets):

```
sudo ./client/run-client URL [-o OUTFILE] [--log LOGFILE]
sudo ./server/run-server [-p PORT] [-d DOCROOT] [--log LOGFILE]
```

The launchers add an iptables rule that drops the kernel's own RSTs from our
ports (the kernel does not know about our raw-socket connections), and turn off
GRO with ethtool if it is installed, then `exec` the binary.
