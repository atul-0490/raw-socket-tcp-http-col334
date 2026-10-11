#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

#include "ip.h"
#include "pktlog.h"
#include "rawsock.h"
#include "tcp_segment.h"

enum class TcpState {
    Closed,
    Listen,
    SynSent,
    SynReceived,
    Established,
    FinWait1,
    FinWait2,
    CloseWait,
    LastAck,
    Closing,
};

enum class TcpError {
    None,
    Refused,
    Reset,
    Timeout,
};

class TcpConnection {
public:
    TcpConnection(RawSocket& sock, PacketLog& log);

    bool connect(uint32_t remote_ip, uint16_t remote_port); // active open on random port

    bool accept(uint16_t local_port); // block until a syn arrives

    bool send_all(const uint8_t* data, size_t len); // returns after everything is acked

    long receive(uint8_t* buf, size_t cap, int timeout_ms); // zero means the peer closed

    void close(); // send fin then stop waiting

    TcpError error() const { return error_; }
    TcpState state() const { return state_; }

private:
    struct Packet {
        Ipv4Info ip;
        TcpInfo tcp;
    };

    void reset();
    bool next_packet(int timeout_ms, Packet& p);
    bool belongs(const Packet& p) const;
    void step(int64_t deadline);

    void send_segment(uint8_t flags, uint32_t seq, const uint8_t* payload, size_t len,
                      bool with_mss);
    void send_ack();
    void send_syn_ack();
    void send_data(uint32_t seq, size_t len, bool fin);
    void retransmit_first();
    void output();
    void on_timeout();
    void established(const TcpInfo& t, int64_t first_send, bool retransmitted);

    void handle_segment(const TcpInfo& t);
    void handle_ack(const TcpInfo& t);
    void new_ack(uint32_t ack);
    void duplicate_ack();
    void handle_data(const TcpInfo& t);
    void drain_out_of_order();
    void peer_fin_reached();
    void rtt_sample(int64_t ms);
    void fail(TcpError e);

    uint32_t data_end() const { return send_seq_ + uint32_t(send_len_); }

    RawSocket& sock_;
    PacketLog& log_;
    uint8_t rx_[65536];

    TcpState state_ = TcpState::Closed;
    TcpError error_ = TcpError::None;
    uint32_t local_ip_ = 0, remote_ip_ = 0;
    uint16_t local_port_ = 0, remote_port_ = 0;
    uint16_t ip_id_ = 0;

    uint32_t iss_ = 0, snd_una_ = 0, snd_nxt_ = 0, snd_max_ = 0;
    uint32_t snd_wnd_ = 0, snd_wl1_ = 0, snd_wl2_ = 0;
    uint32_t mss_ = 536;
    const uint8_t* send_buf_ = nullptr;
    size_t send_len_ = 0;
    uint32_t send_seq_ = 0;
    bool fin_pending_ = false, fin_sent_ = false, fin_acked_ = false;
    uint32_t fin_seq_ = 0;
    int64_t last_progress_ = 0;

    int64_t rto_ms_ = 1000;
    int64_t rto_deadline_ = -1; // negative means timer is off
    bool have_rtt_ = false;
    double srtt_ = 0, rttvar_ = 0;
    bool rtt_timing_ = false;
    uint32_t rtt_seq_ = 0;
    int64_t rtt_start_ = 0;

    uint32_t cwnd_ = 0, ssthresh_ = 0, ca_bytes_ = 0;
    int dupacks_ = 0;
    bool in_recovery_ = false;
    uint32_t recover_ = 0;

    uint32_t irs_ = 0, rcv_nxt_ = 0;
    std::map<uint32_t, std::string> out_of_order_; // stored by offset from irs
    std::string ready_; // bytes not yet read
    bool peer_fin_ = false, have_peer_fin_seq_ = false;
    uint32_t peer_fin_seq_ = 0;
};
