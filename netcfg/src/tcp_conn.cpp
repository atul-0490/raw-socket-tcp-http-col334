#include "tcp_conn.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>

namespace {

constexpr int64_t HANDSHAKE_RETRY_MS = 1000;
constexpr int64_t HANDSHAKE_GIVE_UP_MS = 8000;  // keeps trying for at least 6 s
constexpr int64_t MIN_RTO_MS = 200;
constexpr int64_t MAX_RTO_MS = 1000;
constexpr int64_t NO_PROGRESS_MS = 10000;
constexpr int64_t CLOSE_MS = 2000;
constexpr uint32_t DEFAULT_PEER_MSS = 536;  // RFC 9293 default when no MSS option
constexpr uint32_t INITIAL_WINDOW_SEGMENTS = 10;
constexpr uint32_t MAX_CWND = 4u << 20;

int64_t now_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::mt19937& rng() {
    static std::mt19937 gen{std::random_device{}()};
    return gen;
}

uint32_t random32() { return std::uniform_int_distribution<uint32_t>()(rng()); }

// Sequence-number comparisons modulo 2^32.
bool seq_lt(uint32_t a, uint32_t b) { return int32_t(a - b) < 0; }
bool seq_le(uint32_t a, uint32_t b) { return int32_t(a - b) <= 0; }
bool seq_gt(uint32_t a, uint32_t b) { return int32_t(a - b) > 0; }
bool seq_ge(uint32_t a, uint32_t b) { return int32_t(a - b) >= 0; }

}  // namespace

TcpConnection::TcpConnection(RawSocket& sock, PacketLog& log) : sock_(sock), log_(log) {
    ip_id_ = uint16_t(random32());
}

void TcpConnection::reset() {
    state_ = TcpState::Closed;
    error_ = TcpError::None;
    local_ip_ = remote_ip_ = 0;
    local_port_ = remote_port_ = 0;
    iss_ = snd_una_ = snd_nxt_ = snd_max_ = 0;
    snd_wnd_ = snd_wl1_ = snd_wl2_ = 0;
    mss_ = DEFAULT_PEER_MSS;
    send_buf_ = nullptr;
    send_len_ = 0;
    send_seq_ = 0;
    fin_pending_ = fin_sent_ = fin_acked_ = false;
    fin_seq_ = 0;
    last_progress_ = 0;
    rto_ms_ = MAX_RTO_MS;
    rto_deadline_ = -1;
    have_rtt_ = false;
    srtt_ = rttvar_ = 0;
    rtt_timing_ = false;
    cwnd_ = ssthresh_ = ca_bytes_ = 0;
    dupacks_ = 0;
    in_recovery_ = false;
    recover_ = 0;
    irs_ = rcv_nxt_ = 0;
    out_of_order_.clear();
    ready_.clear();
    peer_fin_ = have_peer_fin_seq_ = false;
    peer_fin_seq_ = 0;
}

void TcpConnection::fail(TcpError e) {
    error_ = e;
    state_ = TcpState::Closed;
    rto_deadline_ = -1;
}

// ---------------------------------------------------------------------------
// Packet I/O

bool TcpConnection::next_packet(int timeout_ms, Packet& p) {
    ssize_t n = sock_.receive(rx_, sizeof rx_, timeout_ms);
    if (n <= 0) return false;
    if (!parse_ipv4_header(rx_, size_t(n), p.ip)) return false;
    if (p.ip.protocol != IPPROTO_TCP_NUM) return false;
    return parse_tcp_segment(rx_ + p.ip.header_len, p.ip.total_len - p.ip.header_len, p.ip.src,
                             p.ip.dst, p.tcp);
}

bool TcpConnection::belongs(const Packet& p) const {
    return p.ip.src == remote_ip_ && p.ip.dst == local_ip_ && p.tcp.src_port == remote_port_ &&
           p.tcp.dst_port == local_port_;
}

void TcpConnection::send_segment(uint8_t flags, uint32_t seq, const uint8_t* payload, size_t len,
                                 bool with_mss) {
    uint8_t packet[IPV4_HEADER_LEN + TCP_HEADER_LEN + TCP_MSS_OPTION_LEN + OUR_MSS];
    TcpInfo t;
    t.src_port = local_port_;
    t.dst_port = remote_port_;
    t.seq = seq;
    t.ack = (flags & TCP_ACK) ? rcv_nxt_ : 0;
    t.flags = flags;
    t.window = OUR_WINDOW;
    t.mss = with_mss ? OUR_MSS : -1;
    t.payload = payload;
    t.payload_len = len;
    size_t tcp_len = build_tcp_segment(packet + IPV4_HEADER_LEN, local_ip_, remote_ip_, t);

    if (++ip_id_ == 0) ip_id_ = 1;
    build_ipv4_header(packet, local_ip_, remote_ip_, ip_id_, IPPROTO_TCP_NUM, tcp_len);

    Ipv4Info ip;
    ip.src = local_ip_;
    ip.dst = remote_ip_;
    ip.ttl = 64;
    ip.id = ip_id_;
    ip.protocol = IPPROTO_TCP_NUM;
    log_.write("SEND", ip, t);
    sock_.send(packet, IPV4_HEADER_LEN + tcp_len, remote_ip_);
}

void TcpConnection::send_ack() { send_segment(TCP_ACK, snd_nxt_, nullptr, 0, false); }

void TcpConnection::send_syn_ack() { send_segment(TCP_SYN | TCP_ACK, iss_, nullptr, 0, true); }

void TcpConnection::send_data(uint32_t seq, size_t len, bool fin) {
    const uint8_t* payload = send_buf_ + (seq - send_seq_);
    send_segment(TCP_ACK | TCP_PSH | (fin ? TCP_FIN : 0), seq, payload, len, false);
}

// ---------------------------------------------------------------------------
// Event loop

void TcpConnection::step(int64_t deadline) {
    int64_t now = now_ms();
    int64_t wait = std::max<int64_t>(0, deadline - now);
    if (rto_deadline_ >= 0) wait = std::min(wait, std::max<int64_t>(0, rto_deadline_ - now));

    Packet p;
    bool got = next_packet(int(wait), p);
    // Handle the whole burst that is already queued before sleeping again.
    for (int burst = 0; got && burst < 512; ++burst) {
        if (belongs(p)) {
            log_.write("RECV", p.ip, p.tcp);
            handle_segment(p.tcp);
            if (state_ == TcpState::Closed) return;
            output();
        }
        got = next_packet(0, p);
    }

    if (rto_deadline_ >= 0 && now_ms() >= rto_deadline_) on_timeout();
    output();
}

// ---------------------------------------------------------------------------
// Connection setup

void TcpConnection::established(const TcpInfo& t, int64_t first_send, bool retransmitted) {
    snd_una_ = iss_ + 1;
    snd_wnd_ = t.window;
    snd_wl1_ = t.seq;
    snd_wl2_ = t.ack;
    send_seq_ = snd_una_;
    send_len_ = 0;
    if (!retransmitted) rtt_sample(now_ms() - first_send);
    cwnd_ = INITIAL_WINDOW_SEGMENTS * mss_;
    ssthresh_ = 0xFFFFFFFFu;
    recover_ = iss_;
    last_progress_ = now_ms();
    state_ = TcpState::Established;
}

bool TcpConnection::connect(uint32_t remote_ip, uint16_t remote_port) {
    reset();
    remote_ip_ = remote_ip;
    remote_port_ = remote_port;
    local_ip_ = local_address_for(remote_ip);
    if (local_ip_ == 0) {
        fail(TcpError::Timeout);
        return false;
    }
    local_port_ = uint16_t(61000 + random32() % (65535 - 61000 + 1));
    iss_ = random32();
    snd_una_ = iss_;
    snd_nxt_ = snd_max_ = iss_ + 1;
    state_ = TcpState::SynSent;

    int64_t start = now_ms();
    int64_t give_up = start + HANDSHAKE_GIVE_UP_MS;
    int64_t next_send = start;
    int sends = 0;
    while (now_ms() < give_up) {
        if (now_ms() >= next_send) {
            send_segment(TCP_SYN, iss_, nullptr, 0, true);
            ++sends;
            next_send = now_ms() + HANDSHAKE_RETRY_MS;
        }
        Packet p;
        int wait = int(std::max<int64_t>(0, std::min(next_send, give_up) - now_ms()));
        if (!next_packet(wait, p) || !belongs(p)) continue;
        log_.write("RECV", p.ip, p.tcp);
        const TcpInfo& t = p.tcp;
        bool ack_ok = (t.flags & TCP_ACK) && t.ack == iss_ + 1;
        if (t.flags & TCP_RST) {
            if (ack_ok) {
                fail(TcpError::Refused);
                return false;
            }
            continue;
        }
        if ((t.flags & TCP_SYN) && ack_ok) {
            irs_ = t.seq;
            rcv_nxt_ = irs_ + 1;
            mss_ = std::min<uint32_t>(OUR_MSS, t.mss > 0 ? uint32_t(t.mss) : DEFAULT_PEER_MSS);
            established(t, start, sends > 1);
            send_ack();
            return true;
        }
    }
    fail(TcpError::Timeout);
    return false;
}

bool TcpConnection::accept(uint16_t local_port) {
    reset();
    local_port_ = local_port;
    state_ = TcpState::Listen;

    Packet p;
    for (;;) {
        if (!next_packet(1000, p)) continue;
        const TcpInfo& t = p.tcp;
        if (t.dst_port != local_port) continue;
        if ((t.flags & TCP_SYN) && !(t.flags & (TCP_ACK | TCP_RST | TCP_FIN))) break;
    }
    local_ip_ = p.ip.dst;  // reply from the address the SYN was sent to
    remote_ip_ = p.ip.src;
    remote_port_ = p.tcp.src_port;
    log_.write("RECV", p.ip, p.tcp);
    irs_ = p.tcp.seq;
    rcv_nxt_ = irs_ + 1;
    mss_ = std::min<uint32_t>(OUR_MSS, p.tcp.mss > 0 ? uint32_t(p.tcp.mss) : DEFAULT_PEER_MSS);
    iss_ = random32();
    snd_una_ = iss_;
    snd_nxt_ = snd_max_ = iss_ + 1;
    state_ = TcpState::SynReceived;

    int64_t start = now_ms();
    int64_t give_up = start + HANDSHAKE_GIVE_UP_MS;
    int64_t next_send = start;
    int sends = 0;
    while (now_ms() < give_up) {
        if (now_ms() >= next_send) {
            send_syn_ack();
            ++sends;
            next_send = now_ms() + HANDSHAKE_RETRY_MS;
        }
        int wait = int(std::max<int64_t>(0, std::min(next_send, give_up) - now_ms()));
        if (!next_packet(wait, p) || !belongs(p)) continue;
        log_.write("RECV", p.ip, p.tcp);
        const TcpInfo& t = p.tcp;
        if (t.flags & TCP_RST) {
            fail(TcpError::Reset);
            return false;
        }
        if ((t.flags & TCP_SYN) && !(t.flags & TCP_ACK)) {
            if (t.seq == irs_) send_syn_ack();  // our SYN-ACK was lost
            continue;
        }
        if ((t.flags & TCP_ACK) && t.ack == iss_ + 1) {
            established(t, start, sends > 1);
            // The request may already ride on this segment.
            handle_data(t);
            return true;
        }
    }
    fail(TcpError::Timeout);
    return false;
}

// ---------------------------------------------------------------------------
// Incoming segments on a synchronized connection

void TcpConnection::handle_segment(const TcpInfo& t) {
    if (t.flags & TCP_RST) {
        fail(TcpError::Reset);
        return;
    }
    if (t.flags & TCP_SYN) {
        // A retransmitted SYN or SYN-ACK: our handshake ACK was lost.
        send_ack();
        return;
    }
    if (!(t.flags & TCP_ACK)) return;
    handle_ack(t);
    if (state_ == TcpState::Closed) return;
    handle_data(t);
}

void TcpConnection::handle_ack(const TcpInfo& t) {
    uint32_t ack = t.ack;
    if (seq_gt(ack, snd_max_)) return;  // acknowledges data never sent
    uint32_t old_window = snd_wnd_;
    if (seq_le(snd_una_, ack) &&
        (seq_lt(snd_wl1_, t.seq) || (snd_wl1_ == t.seq && seq_le(snd_wl2_, ack)))) {
        snd_wnd_ = t.window;
        snd_wl1_ = t.seq;
        snd_wl2_ = ack;
    }
    if (seq_gt(ack, snd_una_)) {
        new_ack(ack);
    } else if (ack == snd_una_ && t.payload_len == 0 && !(t.flags & TCP_FIN) &&
               t.window == old_window && snd_max_ != snd_una_) {
        duplicate_ack();
    }
}

void TcpConnection::new_ack(uint32_t ack) {
    uint32_t acked = ack - snd_una_;
    int64_t now = now_ms();
    if (rtt_timing_ && seq_ge(ack, rtt_seq_)) {
        rtt_sample(now - rtt_start_);
        rtt_timing_ = false;
    }
    if (fin_sent_ && seq_gt(ack, fin_seq_)) fin_acked_ = true;
    snd_una_ = ack;
    if (seq_lt(snd_nxt_, snd_una_)) snd_nxt_ = snd_una_;
    last_progress_ = now;
    dupacks_ = 0;

    if (in_recovery_) {
        if (seq_ge(ack, recover_)) {
            cwnd_ = ssthresh_;  // full ACK: leave fast recovery
            in_recovery_ = false;
        } else {
            // Partial ACK: the next hole is lost too. Resend it and deflate.
            retransmit_first();
            cwnd_ = (cwnd_ > acked ? cwnd_ - acked : 0) + mss_;
        }
    } else if (cwnd_ < ssthresh_) {
        cwnd_ += std::min(acked, mss_);  // slow start
    } else {
        ca_bytes_ += acked;  // congestion avoidance: about one MSS per RTT
        if (ca_bytes_ >= cwnd_) {
            ca_bytes_ -= cwnd_;
            cwnd_ += mss_;
        }
    }
    cwnd_ = std::min(cwnd_, MAX_CWND);

    rto_deadline_ = (snd_una_ == snd_max_) ? -1 : now + rto_ms_;

    if (fin_acked_) {
        if (state_ == TcpState::FinWait1)
            state_ = TcpState::FinWait2;
        else if (state_ == TcpState::Closing || state_ == TcpState::LastAck)
            state_ = TcpState::Closed;
    }
}

void TcpConnection::duplicate_ack() {
    ++dupacks_;
    if (in_recovery_) {
        cwnd_ += mss_;  // each dup ACK means one more segment has left the network
        return;
    }
    // Only one window reduction per window of data (RFC 6582 section 3.2 step 2).
    if (dupacks_ == 3 && seq_gt(snd_una_, recover_)) {
        uint32_t flight = snd_max_ - snd_una_;
        ssthresh_ = std::max(flight / 2, 2 * mss_);
        recover_ = snd_max_;
        retransmit_first();
        cwnd_ = ssthresh_ + 3 * mss_;
        in_recovery_ = true;
        rto_deadline_ = now_ms() + rto_ms_;
    }
}

void TcpConnection::handle_data(const TcpInfo& t) {
    bool fin = t.flags & TCP_FIN;
    if (t.payload_len == 0 && !fin) return;
    if (peer_fin_) {
        send_ack();  // duplicate of something we already have
        return;
    }

    uint32_t seq = t.seq;
    if (fin && !have_peer_fin_seq_) {
        have_peer_fin_seq_ = true;
        peer_fin_seq_ = seq + uint32_t(t.payload_len);
    }

    // Keep only the part inside [rcv_nxt, rcv_nxt + window).
    const uint8_t* data = t.payload;
    size_t len = t.payload_len;
    if (seq_lt(seq, rcv_nxt_)) {
        uint32_t skip = rcv_nxt_ - seq;
        if (skip >= len) {
            len = 0;
        } else {
            data += skip;
            len -= skip;
            seq = rcv_nxt_;
        }
    }
    uint32_t window_end = rcv_nxt_ + OUR_WINDOW;
    if (len > 0 && seq_gt(seq + uint32_t(len), window_end))
        len = seq_ge(seq, window_end) ? 0 : size_t(window_end - seq);

    if (len > 0) {
        if (seq == rcv_nxt_) {
            ready_.append(reinterpret_cast<const char*>(data), len);
            rcv_nxt_ += uint32_t(len);
            drain_out_of_order();
        } else {
            std::string& slot = out_of_order_[seq - irs_];
            if (slot.size() < len) slot.assign(reinterpret_cast<const char*>(data), len);
        }
    }

    if (have_peer_fin_seq_ && rcv_nxt_ == peer_fin_seq_) peer_fin_reached();
    send_ack();  // for every data segment, including duplicates and out-of-order ones
}

void TcpConnection::drain_out_of_order() {
    while (!out_of_order_.empty()) {
        auto it = out_of_order_.begin();
        uint32_t start = irs_ + it->first;
        if (seq_gt(start, rcv_nxt_)) break;
        uint32_t end = start + uint32_t(it->second.size());
        if (seq_gt(end, rcv_nxt_)) {
            ready_.append(it->second, size_t(rcv_nxt_ - start), std::string::npos);
            rcv_nxt_ = end;
        }
        out_of_order_.erase(it);
    }
}

void TcpConnection::peer_fin_reached() {
    rcv_nxt_ += 1;  // the FIN occupies one sequence number
    peer_fin_ = true;
    out_of_order_.clear();
    switch (state_) {
        case TcpState::Established: state_ = TcpState::CloseWait; break;
        case TcpState::FinWait1:
            state_ = fin_acked_ ? TcpState::Closed : TcpState::Closing;
            break;
        case TcpState::FinWait2: state_ = TcpState::Closed; break;
        default: break;
    }
}

void TcpConnection::rtt_sample(int64_t ms) {
    double m = double(std::max<int64_t>(ms, 1));
    if (!have_rtt_) {
        srtt_ = m;
        rttvar_ = m / 2;
        have_rtt_ = true;
    } else {
        rttvar_ = 0.75 * rttvar_ + 0.25 * (srtt_ > m ? srtt_ - m : m - srtt_);
        srtt_ = 0.875 * srtt_ + 0.125 * m;
    }
    int64_t rto = int64_t(srtt_ + std::max(1.0, 4 * rttvar_));
    rto_ms_ = std::clamp(rto, MIN_RTO_MS, MAX_RTO_MS);
}

// ---------------------------------------------------------------------------
// Sending

void TcpConnection::retransmit_first() {
    rtt_timing_ = false;  // Karn: never time a retransmitted segment
    if (seq_lt(snd_una_, data_end())) {
        size_t len = std::min<size_t>(mss_, data_end() - snd_una_);
        bool fin = fin_sent_ && snd_una_ + uint32_t(len) == fin_seq_;
        send_data(snd_una_, len, fin);
    } else if (fin_sent_ && snd_una_ == fin_seq_) {
        send_segment(TCP_FIN | TCP_ACK, fin_seq_, nullptr, 0, false);
    }
}

void TcpConnection::output() {
    switch (state_) {
        case TcpState::Established:
        case TcpState::CloseWait:
        case TcpState::FinWait1:
        case TcpState::LastAck:
        case TcpState::Closing: break;
        default: return;
    }
    for (;;) {
        if (seq_lt(snd_nxt_, data_end())) {
            uint32_t flight = snd_nxt_ - snd_una_;
            uint32_t window = std::min(cwnd_, snd_wnd_);
            uint32_t usable = window > flight ? window - flight : 0;
            uint32_t unsent = data_end() - snd_nxt_;
            uint32_t len = std::min({mss_, unsent, usable});
            if (len == 0) return;
            // Avoid a stream of tiny segments while data is still in flight.
            if (len < mss_ && len < unsent && flight > 0) return;
            bool fin = fin_pending_ && len == unsent;
            bool new_data = seq_ge(snd_nxt_, snd_max_);
            send_data(snd_nxt_, len, fin);
            if (new_data && !rtt_timing_) {
                rtt_timing_ = true;
                rtt_seq_ = snd_nxt_ + len;
                rtt_start_ = now_ms();
            }
            snd_nxt_ += len;
            if (fin) {
                fin_sent_ = true;
                fin_seq_ = snd_nxt_;
                snd_nxt_ += 1;
            }
        } else if (fin_pending_ && snd_nxt_ == data_end()) {
            send_segment(TCP_FIN | TCP_ACK, snd_nxt_, nullptr, 0, false);
            fin_sent_ = true;
            fin_seq_ = snd_nxt_;
            snd_nxt_ += 1;
        } else {
            return;
        }
        if (seq_gt(snd_nxt_, snd_max_)) snd_max_ = snd_nxt_;
        if (rto_deadline_ < 0) rto_deadline_ = now_ms() + rto_ms_;
    }
}

void TcpConnection::on_timeout() {
    if (snd_una_ == snd_max_) {
        rto_deadline_ = -1;
        return;
    }
    uint32_t flight = snd_max_ - snd_una_;
    ssthresh_ = std::max(flight / 2, 2 * mss_);
    cwnd_ = mss_;
    ca_bytes_ = 0;
    dupacks_ = 0;
    in_recovery_ = false;
    recover_ = snd_max_;
    rto_ms_ = std::min(rto_ms_ * 2, MAX_RTO_MS);
    rtt_timing_ = false;
    // Go back to the first unacknowledged byte and resend from there.
    snd_nxt_ = snd_una_;
    rto_deadline_ = -1;
    output();
    if (rto_deadline_ < 0) rto_deadline_ = now_ms() + rto_ms_;
}

// ---------------------------------------------------------------------------
// Application interface

bool TcpConnection::send_all(const uint8_t* data, size_t len) {
    if (state_ != TcpState::Established && state_ != TcpState::CloseWait) return false;
    if (len == 0) return true;
    send_buf_ = data;
    send_len_ = len;
    send_seq_ = snd_una_;
    last_progress_ = now_ms();
    output();
    while (seq_lt(snd_una_, data_end())) {
        if (error_ != TcpError::None || state_ == TcpState::Closed) return false;
        if (now_ms() - last_progress_ > NO_PROGRESS_MS) {
            fail(TcpError::Timeout);
            return false;
        }
        step(now_ms() + 200);
    }
    send_buf_ = nullptr;
    send_seq_ = snd_una_;
    send_len_ = 0;
    return true;
}

long TcpConnection::receive(uint8_t* buf, size_t cap, int timeout_ms) {
    int64_t deadline = now_ms() + timeout_ms;
    while (ready_.empty()) {
        if (peer_fin_) return 0;
        if (error_ != TcpError::None || state_ == TcpState::Closed) return -1;
        if (now_ms() >= deadline) return -2;
        step(deadline);
    }
    size_t n = std::min(cap, ready_.size());
    std::memcpy(buf, ready_.data(), n);
    ready_.erase(0, n);
    return long(n);
}

void TcpConnection::close() {
    if (error_ != TcpError::None) return;
    if (state_ == TcpState::Established)
        state_ = TcpState::FinWait1;
    else if (state_ == TcpState::CloseWait)
        state_ = TcpState::LastAck;
    else {
        state_ = TcpState::Closed;
        return;
    }
    fin_pending_ = true;
    int64_t deadline = now_ms() + CLOSE_MS;
    output();
    while (now_ms() < deadline && error_ == TcpError::None) {
        if (fin_acked_ && peer_fin_) break;
        step(deadline);
    }
    state_ = TcpState::Closed;
    rto_deadline_ = -1;
}
