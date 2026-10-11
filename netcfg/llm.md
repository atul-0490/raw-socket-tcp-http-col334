# COL334 Assignment 3 — Shared Context for AI Assistants

Read this whole file before helping. It is the hand-off document between chat sessions/agents.
The authoritative spec is `COL334_assignment_3.pdf` in this folder; if this file and the PDF disagree, the PDF wins.

---

## 0. Ground rules for any assistant (MANDATORY)

The assignment PDF says: *"Directly copy-pasting code from AI tools or LLMs is prohibited."* There is a viva (20%) and plagiarism checking. The student is responsible for understanding the code and for complying with course rules before submission.

The student has asked that assistants **write code directly** in this workspace:

- DO write and edit the project files (netcfg scripts, C++ sources, launchers, Makefile, tests, README) when implementing or fixing the assignment. Put the code in the files; do not stop at pseudocode or chat-only snippets.
- DO explain the design briefly alongside the code so the student can follow it, review it, and defend it in the viva.
- Still review for bugs and *why*, and give concrete tests.
- Do not invent requirements or silently change them. Quote/cite the PDF section when relevant.
- Work stage by stage (Section 6). Do not advance until the current stage is logically correct and tested.
- Do not mark a checklist item PASSED without an actual test or evidence (Section 9).
- After each session, update Section 10 (Status) and Section 11 (Decisions log).

---

## 1. Project facts

| Item | Value |
|---|---|
| Course | COL334 (Computer Networks), Assignment 3 |
| Language | **C++** (decided). Use `-std=c++17` (target: Ubuntu 22.04, gcc 11, x86-64, no Internet). |
| Allowed libs | C++ standard library + POSIX/Linux system headers only. |
| Build | Makefile at top level (run as root, no Internet, before programs are used). Output to e.g. `build/`. No binaries in the ZIP. |
| Workspace | Windows host; code runs on 4 Ubuntu VMs (VirtualBox or similar). |
| Repo state | Only the PDF and this file exist (as of 2026-10-07). Not a git repo yet; recommend `git init`. |

### Required submission layout

```
A3_<ENTRY1>_<ENTRY2>.zip/     # entry numbers sorted alphabetically, CAPITALS, no spaces/hyphens
├── netcfg/{client.sh, r1.sh, r2.sh, server.sh}
├── client/run-client         # executable launcher, uses exec, passes "$@", works from any cwd
├── server/run-server
├── src/                      # source code
├── Makefile                  # optional, but needed for C++
├── README.md                 # team members, language + compiler, how to build
└── report.pdf
```

---

## 2. Spec digest

### Part A — Network (10%)

Addresses (exact):

| Machine | Network | Address |
|---|---|---|
| client | LAN A | 10.10.1.10/24 |
| client | Link D | 10.10.4.2/30 |
| r1 | LAN A | 10.10.1.1/24 |
| r1 | LAN B | 10.10.2.1/24 |
| r2 | LAN B | 10.10.2.2/24 |
| r2 | LAN C | 10.10.3.1/24 |
| r2 | Link D | 10.10.4.1/30 |
| server | LAN C | 10.10.3.10/24 |

Requirements:
- A1 every machine reaches every address on LANs A, B, C; client and r2 reach each other over Link D.
- A2 client→server path: client → r1 → r2 → server.
- A3 server→client path: server → r2 → client over Link D.
- A4 r1, r2 forward; client and server must NOT forward.
- A5 r1: exactly one route for all non-attached networks, no other routes besides connected ones.
- A6 r2: no default route.
- A7 all start with rp_filter=1; must stay strict on r1 and server.
- A8 static only: no DHCP, no routing daemons.

Scripts: `client.sh IF_A IF_D`, `r1.sh IF_A IF_B`, `r2.sh IF_B IF_C IF_D`, `server.sh IF_C`.
Run once as root on a fresh boot (interfaces exist, down, no addresses). Only `ip` and `sysctl`. Refer to interfaces only through arguments; don't touch other interfaces. Need not survive reboot.

VMs: 4 Ubuntu (22.04 preferred). LANs A, B, C, D = four separate isolated internal networks (no DHCP, no host connection). NAT adapter only temporarily for installing packages. Set rp_filter=1 on every interface of every VM before running scripts (Ubuntu default is 2).

### Part B — TCP/IPv4 over raw sockets (15%)

- T1 build full IPv4 header incl. checksum; IP ID non-zero.
- T2 build full TCP header incl. checksum.
- T3 SYN and SYN-ACK carry exactly one option: MSS=1460. Data segments ≤ min(1460, peer MSS).
- T4 verify checksums of every received packet, silently drop invalid; use peer MSS, ignore other options.
- T5 process only packets of your connection (addresses + ports).
- T6 random ISN.
- T7 handshake: unanswered SYN / SYN-ACK retransmitted after ≤ 1 s; keep trying ≥ 6 s before giving up.
- T8 abort immediately on RST for the connection.
- T9 teardown: ACK peer's FIN. After sending FIN, retransmit until ACKed and wait for peer FIN, but give up after ≤ 2 s. No TIME_WAIT.
- T10 sending: unacked data ≤ min(cwnd, peer advertised window). Cumulative ACKs. Retransmit lost data, RTO ≤ 1 s. Give up if nothing ACKed for 10 s.
- T11 receiving: deliver in order, exactly once. Cumulative ACK for every data segment received (incl. duplicates and out-of-order). Advertise fixed window 65535.
- T12 must work under loss and reordering; keep in-window out-of-order segments.
- T13 client source port random in 61000–65535; server listens on `-p` port.
- T14 Reno-style congestion control; roughly fair sharing with kernel TCP (e.g. curl vs standard web server) on a shared bottleneck, also with several connections of each kind.

Raw sockets: must supply complete IPv4 header (IP_HDRINCL / IPPROTO_RAW). A raw socket without IP_HDRINCL = **zero for Part B**.

Packet log (`--log FILE`), one line per TCP segment sent (incl. retransmissions, pure ACKs) or received-and-accepted (belongs to connection, passes both checksums):

```
DIR SRC_IP:SPORT > DST_IP:DPORT ttl=T id=I seq=S ack=A flags=0xFF win=W len=L mss=M
```
- DIR = SEND | RECV; ttl, id decimal; seq/ack raw unsigned 32-bit decimal (print ack even if ACK flag off);
  flags = TCP byte 13 as `0x` + 2 lowercase hex; win raw 16-bit decimal; len = payload bytes; mss = option value or `-`.
- SEND lines = values you put in the packet; RECV = values you parsed. Flush after every line.

Not required: window scaling, SACK, timestamps, TIME_WAIT, urgent data, IP options, fragmentation, IPv6, zero-window probing, >1 connection at a time, keep-alive, HTTPS, redirects, compression, request bodies.

### Part C — HTTP client (15%)

`sudo ./client/run-client URL [-o OUTFILE] [--log LOGFILE]`
- URL `http://HOST[:PORT][/PATH]`; HOST = IPv4 or hostname; default port 80, path `/`; PATH may include query.
- Exactly one HTTP/1.1 GET. Request target = PATH exactly as in URL (incl. query). Host header exactly as written in URL. Include `Connection: close`. No `Accept-Encoding`.
- Framing: Content-Length; chunked (ignore extensions and trailers); close-delimited. Header names case-insensitive.
- Body only → OUTFILE or stdout. Status line → stderr.
- Exit: 0 = complete + 2xx; 1 = complete + other status (still save body, no redirects); 2 = anything else (invalid URL, DNS failure, refused, timeout, incomplete body).
- Close connection (T9) once response complete.

### Part D — HTTP server (15%)

`sudo ./server/run-server [-p PORT] [-d DOCROOT] [--log LOGFILE]`, defaults `-p 8080 -d ./www`.
- Runs until killed; one connection at a time; never exits due to a misbehaving client.
- Accepts on PORT for any local address; replies from the address the SYN was sent to.
- Per connection: read request head, send one response, close (T9). Head not complete within 10 s → close without response.
- Response choice, checked **in order**:
  1. request line not `METHOD SP TARGET SP HTTP/x.y`, or TARGET doesn't start with `/` → 400
  2. METHOD not GET/HEAD → 501
  3. a path segment of TARGET is `..` → 403
  4. file doesn't exist → 404
  5. else → 200
- Mapping: strip query (from `?`), append to DOCROOT; path ending in `/` or naming a directory → `index.html` in it. No percent-decoding.
- Every response (incl. errors): HTTP/1.1, correct Content-Length, Content-Type, `Connection: close`. Errors have small HTML body. HEAD = same headers as GET, no body.
- Content-Type (case-insensitive extension): .html/.htm text/html; .txt text/plain; .css text/css; .js application/javascript; .json application/json; .png image/png; .jpg/.jpeg image/jpeg; .gif image/gif; .pdf application/pdf; else application/octet-stream.

### Part E — Interop (15%)

Your client on the client VM downloads from your server on the server VM. Never loopback.

### Forbidden (→ zero for Parts B–E)

SOCK_STREAM sockets; `connect()` on a TCP socket; `listen()`; `accept()`; AF_PACKET; packet/HTTP libs (scapy, dpkt, libpcap, libnet, http.client, http.server, urllib, requests, socketserver, asyncio, libcurl); running other programs (`system()`, `popen()`, `subprocess`, `exec*()`) **except in the launchers**.
Debug tools (Wireshark, tcpdump, scapy) fine outside submitted code.

### Report (10%) — screenshots from the real 4 VMs, readable, showing the command

- R1 adapter settings of all 4 VMs; `ip -br addr` and `ip route` on each.
- R2 `traceroute -n` client→server and server→client; explain every hop, why directions differ, why r2 shows the address it does.
- R3 rp_filter chosen on each machine and why.
- R4 your client downloading an HTML page and a ≥100 KB binary from a standard server on the server VM (e.g. `python3 -m http.server`), with exit codes; md5sum matches curl.
- R5 curl, wget and your client downloading the same file from your server; all md5sums match the original.
- R6 Wireshark / `tcpdump -nn` capture of one complete connection of your client + short description of retransmission, out-of-order buffering, congestion control.

### Grading

A 10, B 15, C 15, D 15, E 15 (implementation 70) · Report 10 · Viva 20.

---

## 3. Part A design (agreed reasoning; assistant may write the scripts)

| Machine | Non-connected routes | Forwarding | rp_filter |
|---|---|---|---|
| client | LAN B and LAN C via 10.10.1.1 (r1). No default needed. | 0 | IF_D = 2 (loose); IF_A = 1 |
| r1 | single default via 10.10.2.2 (r2) | 1 | 1 on both |
| r2 | 10.10.1.0/24 via 10.10.2.1 (r1) **and** 10.10.1.10/32 via 10.10.4.2 (client on Link D). No default. | 1 | IF_B = 2; IF_C, IF_D = 1 |
| server | default (or LAN A + LAN B) via 10.10.3.1 (r2) | 0 | 1 |

Why:
- Forward path: client's route for LAN C points at r1. Reverse path: r2's /32 host route beats its /24, so traffic to 10.10.1.10 exits Link D. A /24 over Link D would break A1 (r2 → 10.10.1.1 would hit the client, which can't forward).
- rp_filter: strict drops a packet if the reverse route to its source uses a different interface than it arrived on.
  - r2 receives client→server packets (src 10.10.1.10) on IF_B, but its route back is via IF_D → needs loose on IF_B.
  - client receives server/r2 replies on IF_D, but its route back to them is via IF_A → needs loose on IF_D.
  - r1 and server see symmetric traffic → strict OK (A7).
- Effective rp_filter = max(conf.all, conf.IF). With `all`=1, setting IF to 2 gives loose; setting IF to 0 would NOT relax it.
- Set `net.ipv4.ip_forward` before per-interface sysctls (changing it resets per-interface forwarding).
- Expected traceroute (R2): client→server: 10.10.1.1, **10.10.4.1**, 10.10.3.10. r2 appears as 10.10.4.1 because Linux sends ICMP Time Exceeded with the primary address of the *outgoing* interface (default `icmp_errors_use_inbound_ifaddr=0`), and the route back to the client is Link D. server→client: 10.10.3.1, 10.10.1.10.

Script structure (each): read/validate args → `set -e` → forwarding sysctls → rp_filter sysctls → add addresses + link up → routes.

VM setup notes:
- Adapters (internal networks): client {A, D}; r1 {A, B}; r2 {B, C, D}; server {C}. Identify interface names by MAC.
- Install packages before removing NAT: build-essential, tcpdump, tshark/wireshark, traceroute, curl, wget, ethtool, iptables, python3.
- Prevent NetworkManager/netplan/systemd-networkd from managing the internal interfaces (otherwise DHCP/addresses appear).
- Before running scripts: rp_filter=1 on all, default, and every interface.

---

## 4. Known pitfalls / open questions

1. **Kernel RSTs.** The kernel's TCP doesn't know about raw-socket connections. A SYN-ACK arriving at the client's port, or a SYN at the server's port, makes the kernel reply with RST, killing the peer (e.g. curl). Must be suppressed. Likely intended approach: an iptables rule in the launcher (the only place allowed to run programs) dropping outgoing RSTs on our ports. Client port range 61000–65535 lies outside Linux's default ephemeral range 32768–60999, which supports this. **Inference, not stated in the PDF — confirm with TAs.** Our own stack should then never rely on sending RSTs.
2. **GRO/offloads.** The NIC/driver may merge received segments (GRO) before raw-socket delivery → len > MSS and TCP checksum not valid → our T4 check drops them. If large transfers stall, check with tcpdump and try `ethtool -K <if> gro off` (manually on VMs, not in netcfg). Prefer Intel PRO/1000 adapters in VirtualBox.
3. **Source IP for client.** With IP_HDRINCL we write the source address. Determine it via a UDP socket `connect()` + `getsockname()` (spec only bans connect() on TCP sockets) or by parsing routes. Confirm allowed if unsure.
4. **Server source IP.** Use the destination IP of the received SYN.
5. **No window scaling.** We never send WS in SYN/SYN-ACK, so the peer's window field is unscaled — use it literally.
6. **Sequence arithmetic** is mod 2^32; use signed-difference comparisons (`int32_t(a - b) < 0`).
7. **Receiving.** Raw `IPPROTO_TCP` socket receives *all* TCP on the host: filter by 4-tuple. `IPPROTO_RAW` sockets are send-only.
8. Linux with IP_HDRINCL fills IP checksum/ID if zero — compute them yourself anyway (T1, logs must show your values).
9. Request head may arrive in the handshake's final ACK or the ACK may be lost; first data segment can complete the handshake on the server.
10. Duplicate SYN while in SYN-RECEIVED → resend SYN-ACK.
11. HTTP client: 1xx/204/304 have no body; HEAD not used by client.

---

## 5. Suggested C++ module layout (assistant may implement)

| Module | Responsibility |
|---|---|
| `checksum.{h,cpp}` | Internet checksum, partial sum, TCP pseudo-header |
| `ip.{h,cpp}` | IPv4 header build/parse/validate |
| `rawsock.{h,cpp}` | raw send socket (IP_HDRINCL) + raw receive socket, poll with timeout |
| `tcp_segment.{h,cpp}` | TCP header build/parse, MSS option |
| `tcp_conn.{h,cpp}` | state machine, timers, send/recv buffers, RTO, congestion control |
| `pktlog.{h,cpp}` | `--log` writer |
| `http_client.cpp`, `http_server.cpp` | Parts C, D (each has `main`) |
| `tests/` | standalone test programs (not part of submission logic) |

Suggested TCP abstraction (single-threaded, event loop with poll() timeouts):
- active open: `connect_to(dst_ip, dst_port)` → established or error (refused/RST, timeout).
- passive open: `wait_for_connection(port)` → established connection; local IP = SYN's dst.
- `send_all(bytes)` → returns when all data ACKed or error.
- `recv(buf, max, timeout)` → bytes; 0 on peer FIN (EOF); error on RST/timeout.
- `close()` → T9 teardown (≤ 2 s); `abort()`.
- Errors: Reset, Refused, Timeout.

---

## 6. Stage plan (Part B), current stage marked in Section 10

1. IPv4 checksum utility
2. TCP checksum / pseudo-header
3. IPv4 packet construction
4. IPv4 parsing and validation
5. Raw socket send/receive
6. TCP header construction/parsing
7. SYN → SYN-ACK → ACK
8. Basic established connection
9. Reliable data transmission
10. Cumulative ACK processing
11. Out-of-order receive buffer
12. Retransmission timer
13. RST handling
14. FIN/ACK teardown
15. Flow-control window
16. Congestion control
17. Packet logging

Per stage: explain design → implement in the source files → review → bugs + why → concrete test → only then advance.

### Stage 1 notes (already given to student)

- Sum 16-bit big-endian words byte-by-byte (no `uint16_t*` casts), pad odd trailing byte as high byte, fold carries, complement.
- Checksum field zero when computing; verifying over header incl. checksum yields 0.
- IPv4 checksum covers header only (IHL×4).
- Test vectors:
  - `45 00 00 73 00 00 40 00 40 11 00 00 c0 a8 00 01 c0 a8 00 c7` → `0xB861`
  - same with `b8 61` at bytes 10–11 → `0`
  - `01` → `0xFEFF`; `FF FF FF FF` → `0x0000`; empty → `0xFFFF`

### TCP state machine reasoning (to cover in Stages 7–14)

States: CLOSED, LISTEN (server), SYN-SENT, SYN-RECEIVED, ESTABLISHED, FIN-WAIT-1, FIN-WAIT-2, CLOSE-WAIT, LAST-ACK, CLOSING (TIME-WAIT not required).
For every incoming packet decide: valid checksums? belongs to 4-tuple? current state? expected seq (rcv_nxt)? ACK it? buffer it? retransmit? congestion-state change? close/abort?

### Congestion control (Stage 16)

Reno/NewReno: cwnd, ssthresh, slow start (cwnd += MSS per ACK), congestion avoidance (≈ +MSS per RTT), 3 dup ACKs → fast retransmit + fast recovery (ssthresh = max(flight/2, 2·MSS)), timeout → ssthresh = max(flight/2, 2·MSS), cwnd = 1 MSS, RTO backoff (capped at 1 s). RTT estimation per RFC 6298 with Karn's rule, RTO clamped ≤ 1 s. Send limit = min(cwnd, peer window) − in-flight. Validate with tcpdump/Wireshark (tcptrace / stevens graphs), induce loss with `tc netem` on r1/r2.

---

## 7. Test plan

Part A: `ip -br addr`, `ip route` on each; ping all LAN A/B/C addresses from every machine and Link D between client/r2; `traceroute -n` both ways; `sysctl net.ipv4.ip_forward` (1 on routers, 0 on hosts); `sysctl -a | grep rp_filter`; tcpdump on r1 confirming replies don't pass through it.

Part B: checksum unit tests; packet build tests checked against tcpdump/Wireshark decoding ("checksum correct"); handshake vs `python3 -m http.server` and vs curl; small and large transfers; loss/reorder/dup via `tc qdisc add dev X root netem loss 5% reorder 25% 50% delay 20ms` on routers; verify retransmissions, dup ACKs, OOO buffering in log; RST (kill peer / send to closed port); FIN both orders; congestion: cwnd log + fairness vs curl through a rate-limited bottleneck (`tc tbf`/`netem rate`).

Part C: HTML; binary ≥100 KB (md5 vs curl); Content-Length; chunked; close-delimited; non-2xx (exit 1, body saved); invalid URL (exit 2); unresolvable host; refused port; timeout / incomplete body (exit 2); query string and Host-with-port preserved (check via log/tcpdump).

Part D: GET, HEAD (headers equal to GET, no body); 400 (bad line, target w/o `/`); 501; 403 (`/../x`, `/a/../b`); 404; 200; directory with/without trailing `/` → index.html; query string ignored; every MIME type incl. uppercase extension; 10 s head timeout (e.g. `nc` connecting and sending nothing); server survives misbehaving clients.

Part E: curl, wget and our client fetching the same file from our server; md5sums all match original.

---

## 8. Report evidence checklist

| ID | Evidence | Have? |
|---|---|---|
| R1 | Adapter settings screenshots ×4 | no |
| R1 | `ip -br addr` + `ip route` ×4 | no |
| R2 | traceroute client→server + explanation | no |
| R2 | traceroute server→client + explanation | no |
| R3 | rp_filter values ×4 + justification | no |
| R4 | our client: HTML + ≥100 KB binary from python http.server, exit codes, md5 vs curl | no |
| R5 | curl + wget + our client from our server, md5s vs original | no |
| R6 | full capture of one connection + retransmission/OOO/CC description | no |

---

## 9. Requirement checklist

Statuses: NOT STARTED / IN PROGRESS / PASSED / FAILED. PASSED only with test evidence.

Evidence "WSL" = 2026-10-10 runs in WSL2 Ubuntu 24.04 network namespaces: client ns -- router ns -- server ns over veth, with checksum/GRO offloads off on the veths. Re-run on the four VMs before treating as final.

| Req | Status | Evidence / notes |
|---|---|---|
| A (A1–A8) | IN PROGRESS | netcfg scripts written 2026-10-10. Student reports Part A done on the VMs (2026-10-10); attach R1–R3 screenshots as evidence before marking PASSED |
| T1 | PASSED (WSL) | `make test` checksum vectors; python/curl/wget accept all our packets; IP id counter skips 0 |
| T2 | PASSED (WSL) | `make test` build/parse round trip; kernel peers accept our segments |
| T3 | PASSED (WSL) | log: SYN/SYN-ACK mss=1460, data segments ≤ 1460 |
| T4 | PASSED (WSL) | corrupted segment rejected in `make test`; MSS parsed, other options skipped |
| T5 | PASSED (WSL) | 4-tuple filter; 2+2 concurrent flows on one host in the fairness test |
| T6 | PASSED (WSL) | random ISN visible in logs |
| T7 | PASSED (WSL) | SYN to blackholed host: 8 SYNs 1 s apart, gives up at 8.0 s, exit 2 |
| T8 | PASSED (WSL) | router-forged RST mid-download: client aborts at once, exit 2 |
| T9 | PASSED (WSL) | FIN both orders and simultaneous close in logs; close bounded by 2 s |
| T10 | PASSED (WSL) | dead link: server gives up after 10 s without progress, then serves next request |
| T11 | PASSED (WSL) | 3559 ACKs for 3558 data segments under loss; win=65535 always |
| T12 | PASSED (WSL) | netem loss 5% dup 2% reorder 25% delay 10ms±4ms both ways: 5 MB md5 OK for python→ours, ours→curl, ours→ours |
| T13 | PASSED (WSL) | client ports 61000–65535 in logs; server listens on -p |
| T14 | PASSED (WSL) | 20 Mbit/s netem bottleneck, queue 40 pkts: 1 vs 1 kernel flow ours 47%; 2 vs 2 ours 51% |
| Log format | PASSED (WSL) | lines match PDF 2.6, flushed per line |
| C | IN PROGRESS | WSL: python http.server HTML + 200 KB + 5 MB md5 OK exit 0; 404 exit 1; refused exit 2; dead link exit 2. Chunked/close-delimited not yet tested |
| D | IN PROGRESS | WSL: curl/wget/ours md5 OK; 200/400/403/404/501, HEAD, dir→index.html, query ignored, uppercase ext, 10 s head timeout, survives |
| E | IN PROGRESS | WSL ours↔ours 5 MB md5 OK (also under netem); VM run pending |
| R1–R6 | NOT STARTED | see Section 8 |

---

## 10. Current status (update every session)

- 2026-10-07: Spec analysed. Language = C++. Part A routing design explained (Section 3); student to write the 4 netcfg scripts. Stage 1 (Internet checksum) design + test vectors given; student to implement. No student code exists yet.
- 2026-10-07: Skeleton created (comment-only plan stubs, no implementation): netcfg/*.sh, client/run-client, server/run-server, src/{checksum,ip,rawsock,tcp_segment,tcp_conn,pktlog}.{h,cpp}, src/http_client.cpp, src/http_server.cpp, tests/test_checksum.cpp, Makefile, README.md, .gitignore. Student replaces the comments with their own code.
- **Next:** review student's netcfg scripts and Stage 1 checksum code.
- 2026-10-10: Ground rules changed. Assistants may write and edit project code directly (Section 0). Course rule on submitting LLM code is unchanged; student reviews and understands before submission.
- 2026-10-10: `netcfg/{client,r1,r2,server}.sh` implemented from PDF §1 and Section 3. Addresses, forwarding, rp_filter, and routes match Table 1 and A1–A8. `bash -n` and usage-argument checks passed on the host. Not marked PASSED: no full run confirmed on all four Ubuntu VMs yet.
- 2026-10-10: Student reports Part A working on all four VMs. Starting Part B; all `src/` files, `Makefile` and launchers are still comment-only stubs.
- 2026-10-10: Student chose "write the whole TCP stack plus client/server now". Implemented all of `src/`, `Makefile`, `tests/test_checksum.cpp`, both launchers. Clean build with -Wall -Wextra (g++ 13, -std=c++17). Tested in WSL namespaces (Section 9). **Next:** copy to the VMs, `make`, `chmod +x` launchers, repeat the tests on the real topology; test chunked and close-delimited responses for Part C; ask TAs about the iptables/ethtool lines in the launchers.
- 2026-10-10: Screenshot of `sysctl` rp_filter on the four VMs. Effective value is max(all, interface). client and r1 are still 0 (off) — scripts not applied there. server all=1 with the NIC strict. r2 all=1, one NIC 2 and two NICs 1, which matches r2.sh if the 2 is LAN B. Scripts were not changed.

- 2026-10-10: Part B on the real VMs. "connection refused" was the kernels' own RSTs: binaries had been started from `build/` directly, bypassing the launchers' iptables rules (tcpdump on server: kernel `[R.]` 60 µs after the SYN, then our SYN-ACK, then client kernel `[R]`). Fixed by always using `server/run-server` and `client/run-client`; no source change. Launchers: `iptables -C` now silences stdout too. VM evidence: 300 KB ours↔ours md5 OK, 421 packets, no retransmissions; with netem on r2 enp0s9 (delay 10ms loss 5% reorder 25% 50%) md5 OK in 1.1 s, 20 retransmitted segments, 19 dup-ACK runs. R4 done (ours vs python http.server, HTML + 300 KB, md5 = curl), R5 done (curl/wget/ours vs our server), R6 done (20 KB at 10% loss: IW 10 segments, 6 dup ACKs at 11681, fast retransmit, ack jumps to 20102, full FIN exchange). **Next:** R1–R3 screenshots; T14 fairness on VMs; Part C chunked/close-delimited tests.
- 2026-10-11: Remaining VM tests done. Part D (student, 10-10): 200/400/403/404/501, HEAD, dir→index.html, query ignored, MIME incl. uppercase ext, 10 s head timeout. Part C: 404 exit 1 with body saved; invalid URL / unknown host / refused exit 2; chunked with extension + trailer OK; close-delimited OK; query and Host:port sent verbatim, no Accept-Encoding (seen via nc and python log). Part B: T7 100% loss on r2 enp0s9 → 8 SYNs, gives up ~8 s, exit 2, server 13 SYN-ACK resends; T10 1 Mbit then 100% loss mid-download → client `incomplete response` ~10 s, exit 2, server recovers (curl 200); T8 curl Ctrl+C → server log ends at RECV flags=0x04, nothing sent after. T14: netem delay 10ms rate 20mbit limit 40, ours (our server) vs kernel (python) via curl 20 s: shares 49.8% and 56.9%, total ≈ 2.39 MB/s. **Next:** README names, report text (R2, R3, R6), clean build check, ZIP.

## 11. Decisions log

| Date | Decision | Reason |
|---|---|---|
| 2026-10-07 | C++17, gcc 11 compatible, Makefile build | student choice; grader env Ubuntu 22.04 |
| 2026-10-07 | Assistants act as tutor/reviewer only | assignment forbids copy-pasting LLM code |
| 2026-10-10 | Supersedes tutor-only rule: assistants write code directly in the repo | student request |
| 2026-10-07 | r2 uses /32 host route to client via Link D | satisfies A3 without breaking A1 |
| 2026-10-07 | Loose rp_filter on client IF_D and r2 IF_B only | asymmetric routing; A7 keeps r1/server strict |
| 2026-10-10 | Each netcfg script sets `net.ipv4.conf.all.rp_filter=1`, then the per-interface value | Effective rp_filter is max(all, interface). This keeps r1 and the server strict even if Ubuntu left `all` at 2, and lets client IF_D and r2 IF_B be loose (2). |
| 2026-10-10 | Server uses one default via 10.10.3.1 | Covers LAN A and LAN B for A1. A5 and A6 constrain r1 and r2 only. r2's /32 then sends the client over Link D (A3). |
| 2026-10-10 | Launchers add `iptables -A OUTPUT -p tcp --sport <ports> --tcp-flags RST RST -j DROP` (checked with `-C` first) | kernel would RST our raw-socket connections; client ports 61000–65535 are outside the kernel ephemeral range. Still to confirm with TAs |
| 2026-10-10 | Launchers turn GRO/LRO off with ethtool if present | merged segments fail our TCP checksum check (T4) |
| 2026-10-10 | One raw socket (SOCK_RAW, IPPROTO_TCP, IP_HDRINCL) for send and receive; 8 MB SO_RCVBUFFORCE | receives every TCP packet; filtered by 4-tuple |
| 2026-10-10 | Client source IP from a connected UDP socket's getsockname | spec bans connect() only on TCP sockets |
| 2026-10-10 | Handshake: retry every 1 s, give up after 8 s | T7 needs ≤ 1 s and ≥ 6 s |
| 2026-10-10 | RTO per RFC 6298 + Karn, clamped 200 ms–1 s; timeout → ssthresh = flight/2, cwnd = 1 MSS, go-back-N from snd_una | T10 |
| 2026-10-10 | Reno + NewReno partial ACKs; IW = 10 MSS; ssthresh starts unlimited; CA by byte counting | T14; fair share measured 47–51% |
| 2026-10-10 | Out-of-order store keyed by offset from IRS, trimmed to [rcv_nxt, rcv_nxt+65535) | wraparound-safe map ordering; T12 |
| 2026-10-10 | Any RST matching the 4-tuple aborts; in SYN-SENT only with ack = ISS+1 | T8 says abort immediately |
| 2026-10-10 | Our stack never sends RST | the launcher rule would drop it anyway |
| 2026-10-10 | Client buffers the body in memory and writes it at the end; nothing written if incomplete before body | simple; exit code 2 signals failure |
