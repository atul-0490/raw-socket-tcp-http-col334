# TCP/IP from Scratch over Raw Sockets, with HTTP/1.1 on Top

A user-space TCP/IPv4 stack in C++17, built directly on raw sockets (`IP_HDRINCL`). It has a full connection state machine, reliable delivery, Reno congestion control and an HTTP/1.1 client and server, running across a four-machine Linux network with asymmetric routes.

![C++](https://img.shields.io/badge/C%2B%2B-17-00599C) ![Linux](https://img.shields.io/badge/Linux-raw%20sockets-FCC624) ![Course](https://img.shields.io/badge/IIT%20Delhi-COL334-8A2BE2)

## Overview

The kernel's TCP is bypassed entirely. Every IPv4 header, TCP header, checksum, handshake, ACK and retransmission is built and parsed in user space and sent through a raw socket. On top of this stack sit an HTTP/1.1 client (a `curl`-like downloader) and a static-file HTTP/1.1 server. Both interoperate with standard tools: our client downloads from `python3 -m http.server`, and `curl` and `wget` download from our server, with byte-identical results.

Everything runs on a four-VM topology (client, r1, r2, server) configured only with `ip` and `sysctl`. Client-to-server traffic and server-to-client traffic take different paths, so reverse-path filtering has to be tuned per interface.

## Highlights

- **TCP state machine.** Active and passive open, plus SYN/SYN-ACK retransmission (every 1 s, giving up after 8 s). The states are `SYN_SENT`, `SYN_RECEIVED`, `ESTABLISHED`, `FIN_WAIT_1/2`, `CLOSE_WAIT`, `LAST_ACK` and `CLOSING`. Simultaneous-close handling is in [`tcp_conn.cpp`](netcfg/src/tcp_conn.cpp).
- **Reliable delivery.** Cumulative ACKs and wrap-safe 32-bit sequence arithmetic. Out-of-order segments are buffered and handed to the application in order once the gap is filled. The receiver trims data to its advertised window, and MSS is negotiated (1460, or 536 if the peer sends no MSS option).
- **RTO estimation (RFC 6298 style).** SRTT and RTTVAR are updated with gains of 1/8 and 1/4, and the RTO is clamped to 200 ms–1 s. On timeout the RTO doubles (exponential backoff). Karn's algorithm skips RTT samples from retransmitted segments.
- **TCP Reno congestion control.** The initial window is 10 segments. In slow start, cwnd grows by up to one MSS per ACK. In congestion avoidance it grows by about one MSS per RTT. Three duplicate ACKs trigger **fast retransmit and fast recovery** (`ssthresh = max(flight/2, 2·MSS)`, `cwnd = ssthresh + 3·MSS`, window inflated on further dup ACKs). A partial ACK during recovery retransmits the next hole (NewReno-style). A timeout resets cwnd to one MSS.
- **Sender details.** The effective window is `min(cwnd, peer rwnd)`. Small segments are held back while data is in flight (Nagle-like). The window is updated only from fresh segments, using the RFC 793 SND.WL1/WL2 rule.
- **HTTP/1.1 client and server.** The client resolves names with `getaddrinfo` and reads bodies by `Content-Length`, `Transfer-Encoding: chunked` or connection close. Its exit codes are 0 for 2xx, 1 for any other complete response and 2 on error. The server handles `GET` and `HEAD`, returns 400, 404 and 501, and rejects `..` path traversal.
- **Living alongside the kernel.** The launcher scripts install an `iptables` rule that drops the kernel's own RSTs for our ports. They also turn off GRO/LRO so that segments reach the raw socket unmerged, which keeps the TCP checksums valid.

## How it works

```
 HTTP client (http_client.cpp)        HTTP server (http_server.cpp)
            \                                /
             TcpConnection  (tcp_conn.cpp)  -- state machine, RTO, Reno, reassembly
                         |
             TCP segment build/parse (tcp_segment.cpp) + checksum (checksum.cpp)
                         |
             IPv4 header build/parse (ip.cpp)
                         |
             RawSocket: SOCK_RAW + IP_HDRINCL (rawsock.cpp)    pktlog.cpp: --log trace
```

`TcpConnection` is single-threaded and event-driven. `step()` waits on the raw socket until the next packet arrives or the retransmission deadline passes. It then handles a burst of up to 512 queued segments, fires `onTimeout()` if the deadline has passed, and calls `output()` to send whatever the congestion and receive windows allow.

**Network (Part A).** The scripts in [`netcfg/netcfg/`](netcfg/netcfg/) configure each VM from a blank state:

```
client 10.10.1.10 --LAN A--> r1 --LAN B--> r2 --LAN C--> server 10.10.3.10
   ^                                        |
   +---------------- Link D (10.10.4.0/30) -+     (return path: server -> r2 -> client)
```

r2 has a `/32` host route that sends traffic for the client across Link D. Strict reverse-path filtering (`rp_filter=1`) is kept everywhere except the client's Link D interface and r2's LAN B interface. Those two are set to loose mode (`rp_filter=2`), because strict mode would drop packets on the asymmetric paths.

## Results

Results were verified on four Ubuntu VMs in VirtualBox (from [`netcfg/report.pdf`](netcfg/report.pdf)):

| Test | Outcome |
|---|---|
| Our client vs. `python3 -m http.server` (`index.html`, `blob.bin`) | `HTTP/1.0 200 OK`, exit 0, MD5 identical to `curl` |
| `curl`, `wget` and our client vs. **our** server (`blob.bin`) | All three copies match the original's MD5 |
| Traceroute, client to server | 3 hops: r1 → r2 (via its Link D address) → server |
| Traceroute, server to client | 2 hops: r2 → client (r1 is not on the return path) |
| Packet capture of one download | Handshake with MSS 1460, slow-start burst, one lost segment recovered by fast retransmit, clean FIN/ACK teardown |

The packet capture below shows the three-way handshake (MSS 1460 on SYN and SYN-ACK), then the GET and a back-to-back slow-start burst of 1460-byte segments:

![Handshake and slow start](netcfg/Screenshots/handshake%20and%20congestion%20control.jpeg)

Segment `11681:13141` is lost. The client keeps repeating ACK 11681. After the third duplicate the server retransmits it without waiting for the timer. The next ACK jumps to 20102, which shows that the receiver had buffered the out-of-order bytes. Both FINs are then exchanged and acknowledged:

![Fast retransmit and teardown](netcfg/Screenshots/retransmission%20seq%201168113141%20and%20duplicate%20ack%20%2811681%29%20and%20teardown.jpeg)

Traceroute screenshots for both directions are in [`netcfg/Screenshots/`](netcfg/Screenshots/).

## Getting started

**Requirements:** Linux (developed on Ubuntu 22.04), g++ with C++17, root access, `iptables` and `ethtool`. There are no external libraries.

```bash
cd netcfg
make            # builds build/http_client and build/http_server
make clean
chmod +x client/run-client server/run-server netcfg/*.sh   # if execute bits were lost
```

**Network setup** (once per boot, as root, on each VM; pass the interface names):

```bash
sudo bash netcfg/client.sh IF_A IF_D
sudo bash netcfg/r1.sh     IF_A IF_B
sudo bash netcfg/r2.sh     IF_B IF_C IF_D
sudo bash netcfg/server.sh IF_C
```

**Run** (raw sockets need root):

```bash
sudo ./server/run-server [-p PORT] [-d DOCROOT] [--log LOGFILE]   # defaults: -p 8080 -d ./www
sudo ./client/run-client URL [-o OUTFILE] [--log LOGFILE]
# e.g. sudo ./client/run-client http://10.10.3.10:8080/blob.bin -o blob.bin --log trace.log
```

`--log` writes one line per sent or received segment (addresses, seq/ack, flags, window, length, MSS). The server handles one connection at a time and runs until it is killed.

## Project structure

```
netcfg/
├── src/
│   ├── tcp_conn.{h,cpp}       TCP state machine, RTO, Reno, reassembly
│   ├── tcp_segment.{h,cpp}    TCP header + MSS option build/parse
│   ├── ip.{h,cpp}             IPv4 header build/parse
│   ├── checksum.{h,cpp}       Internet checksum (incl. TCP pseudo-header)
│   ├── rawsock.{h,cpp}        SOCK_RAW + IP_HDRINCL wrapper
│   ├── pktlog.{h,cpp}         --log packet trace
│   ├── http_client.cpp        HTTP/1.1 client
│   └── http_server.cpp        HTTP/1.1 static file server
├── netcfg/                    client.sh, r1.sh, r2.sh, server.sh (topology config)
├── client/run-client          launcher (iptables RST drop, GRO off, exec binary)
├── server/run-server          launcher
├── Screenshots/               VM config, traceroute, rp_filter and tcpdump captures
├── report.pdf                 full write-up
└── Makefile
```

## Team & acknowledgements

Built by Atul Kumar with Aarohi Yadav.

Course project for COL334: Computer Networks, IIT Delhi (2026). The network topology and addressing plan come from the course assignment. All code and scripts are our own.
