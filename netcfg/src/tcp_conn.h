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
    TcpConnection(RawSocket& socket, PacketLog& log);

    bool connect(uint32_t remoteIp, uint16_t remotePort); // active open on random port

    bool accept(uint16_t localPort); // block until a syn arrives

    bool sendAll(const uint8_t* data, size_t length); // returns after everything is acked

    long receive(uint8_t* buffer, size_t capacity, int timeoutMs); // zero means the peer closed

    void close();

    TcpError error() const { return err; }
    TcpState state() const { return connState; }

private:
    struct Packet {
        Ipv4Info ip;
        TcpInfo tcp;
    };

    void reset();
    bool nextPacket(int timeoutMs, Packet& packet);
    bool belongs(const Packet& packet) const;
    void step(int64_t deadline);

    void sendSegment(uint8_t flags, uint32_t sequence, const uint8_t* payload, size_t length,
                      bool withMss);
    void sendAck();
    void sendSynAck();
    void sendData(uint32_t sequence, size_t length, bool includeFin);
    void retransmitFirst();
    void output();
    void onTimeout();
    void established(const TcpInfo& segment, int64_t firstSend, bool retransmitted);

    void handleSegment(const TcpInfo& segment);
    void handleAck(const TcpInfo& segment);
    void newAck(uint32_t ack);
    void duplicateAck();
    void handleData(const TcpInfo& segment);
    void drainOutOfOrder();
    void peerFinReached();
    void rttSample(int64_t elapsedMs);
    void fail(TcpError failure);

    uint32_t dataEnd() const { return sendSeq + uint32_t(sendLen); }

    RawSocket& socket;
    PacketLog& log;
    uint8_t receiveBuffer[65536];

    TcpState connState = TcpState::Closed;
    TcpError err = TcpError::None;
    uint32_t localIp = 0, remoteIp = 0;
    uint16_t localPort = 0, remotePort = 0;
    uint16_t packetId = 0;

    uint32_t initialSendSeq = 0, unackedSeq = 0, nextSendSeq = 0, highestSentSeq = 0;
    uint32_t peerWindow = 0, wndSeq = 0, wndAck = 0;
    uint32_t mss = 536;
    const uint8_t* sendBuf = nullptr;
    size_t sendLen = 0;
    uint32_t sendSeq = 0;
    bool finPending = false, finSent = false, finAcked = false;
    uint32_t finSeq = 0;
    int64_t lastProgress = 0;

    int64_t rtoMs = 1000;
    int64_t rtoDeadline = -1; // negative means timer is off
    bool haveRtt = false;
    double smoothedRtt = 0, rttVar = 0;
    bool rttTiming = false;
    uint32_t rttSeq = 0;
    int64_t rttStart = 0;

    uint32_t congestionWindow = 0, ssThresh = 0, avoidBytes = 0;
    int dupAcks = 0;
    bool inRecovery = false;
    uint32_t recoverySeq = 0;

    uint32_t initialReceiveSeq = 0, nextReceiveSeq = 0;
    std::map<uint32_t, std::string> outOfOrder; // stored by offset from the initial receive sequence
    std::string ready;
    bool peerFin = false, sawFin = false;
    uint32_t peerFinSeq = 0;
};
