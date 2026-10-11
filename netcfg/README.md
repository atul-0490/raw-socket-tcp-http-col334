# COL334 Assignment 3

TCP/IPv4 over raw sockets, with an HTTP/1.1 client and server built on top of it.

## Team

| Name | Entry number |
|---|---|
| Aarohi Yadav |
| Atul Kumar |

## Language and toolchain

C++17, compiled with g++ (gcc 11) on Ubuntu 22.04 (x86-64). Only the C++ standard
library and POSIX/Linux system headers are used; no external libraries.

## Build

Run `make` in the top-level directory (no Internet access needed):

```
make            # builds build/http_client and build/http_server
make test       # builds and runs the checksum and header tests in tests/
make clean      # removes build/
```

The launchers and network scripts must be executable. If the execute bit was lost
while copying the files, restore it with:

```
chmod +x client/run-client server/run-server netcfg/*.sh
```

## Layout

```
netcfg/     client.sh, r1.sh, r2.sh, server.sh   network configuration (Part A)
client/     run-client                           launcher for the HTTP client
server/     run-server                           launcher for the HTTP server
src/        checksum, ip, tcp_segment            Internet checksum, IPv4 and TCP headers
            rawsock                              raw IPv4 socket with IP_HDRINCL
            tcp_conn                             TCP connection: handshake, reliable
                                                 transfer, Reno congestion control, teardown
            pktlog                               --log packet log
            http_client.cpp, http_server.cpp     HTTP client (Part C) and server (Part D)
tests/      test_checksum.cpp                    unit tests for checksums and headers
```

## Network configuration

Each script runs once per boot, as root, on a machine whose interfaces are down and
unconfigured. Interface names are passed as arguments:

```
sudo bash netcfg/client.sh IF_A IF_D
sudo bash netcfg/r1.sh     IF_A IF_B
sudo bash netcfg/r2.sh     IF_B IF_C IF_D
sudo bash netcfg/server.sh IF_C
```

Client-to-server traffic goes client -> r1 -> r2 -> server; server-to-client traffic
goes server -> r2 -> client over Link D. Because these paths are asymmetric,
reverse-path filtering is loose on the client's Link D interface and on r2's LAN B
interface, and strict everywhere else (including all of r1 and the server).

## Running

Both programs need root because they use raw sockets:

```
sudo ./client/run-client URL [-o OUTFILE] [--log LOGFILE]
sudo ./server/run-server [-p PORT] [-d DOCROOT] [--log LOGFILE]
```

- The client writes the response body to `OUTFILE` (or stdout) and prints the status
  line to stderr. Exit code: 0 for a complete 2xx response, 1 for a complete response
  with any other status, 2 for anything else.
- The server defaults to `-p 8080` and `-d ./www` (relative to the current directory),
  serves one connection at a time, and runs until killed.

Before starting the binary, each launcher:

1. Adds an iptables rule that drops the kernel's own RSTs from our ports (client source
   ports 61000-65535, or the server's listening port). The kernel has no socket for our
   raw-socket connections and would otherwise reset them.
2. Turns off GRO/LRO with ethtool, so received segments reach the raw socket unmerged
   and pass the TCP checksum check.

Both launchers then `exec` the binary in `build/`. They require `iptables` and
`ethtool`, which are installed by default on Ubuntu 22.04.
