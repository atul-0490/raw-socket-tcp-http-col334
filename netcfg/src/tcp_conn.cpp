#include "tcp_conn.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>

namespace {

constexpr int64_t handshakeRetryMs = 1000;
constexpr int64_t handshakeGiveUpMs = 8000;
constexpr int64_t minRtoMs = 200;
constexpr int64_t maxRtoMs = 1000;
constexpr int64_t noProgressMs = 10000;
constexpr int64_t closeMs = 2000;
constexpr uint32_t defaultPeerMss = 536; // used when peer omits mss
constexpr uint32_t initialWindowSegments = 10;
constexpr uint32_t maxCwnd = 4u << 20;

int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

std::mt19937& rng() {
    static std::mt19937 generator{std::random_device{}()};
    return generator;
}

uint32_t random32() { return std::uniform_int_distribution<uint32_t>()(rng()); }

// wrapped sequence number comparison
bool seqLt(uint32_t left, uint32_t right) { return int32_t(left - right) < 0; }
bool seqLe(uint32_t left, uint32_t right) { return int32_t(left - right) <= 0; }
bool seqGt(uint32_t left, uint32_t right) { return int32_t(left - right) > 0; }
bool seqGe(uint32_t left, uint32_t right) { return int32_t(left - right) >= 0; }

}

TcpConnection::TcpConnection(RawSocket& socket, PacketLog& log) : socket(socket), log(log) {
    packetId = uint16_t(random32());
}

void TcpConnection::reset() {
    connState = TcpState::Closed;
    err = TcpError::None;
    localIp = remoteIp = 0;
    localPort = remotePort = 0;
    initialSendSeq = unackedSeq = nextSendSeq = highestSentSeq = 0;
    peerWindow = wndSeq = wndAck = 0;
    mss = defaultPeerMss;
    sendBuf = nullptr;
    sendLen = 0;
    sendSeq = 0;
    finPending = finSent = finAcked = false;
    finSeq = 0;
    lastProgress = 0;
    rtoMs = maxRtoMs;
    rtoDeadline = -1;
    haveRtt = false;
    smoothedRtt = rttVar = 0;
    rttTiming = false;
    congestionWindow = ssThresh = avoidBytes = 0;
    dupAcks = 0;
    inRecovery = false;
    recoverySeq = 0;
    initialReceiveSeq = nextReceiveSeq = 0;
    outOfOrder.clear();
    ready.clear();
    peerFin = sawFin = false;
    peerFinSeq = 0;
}

void TcpConnection::fail(TcpError failure) {
    err = failure;
    connState = TcpState::Closed;
    rtoDeadline = -1;
}

bool TcpConnection::nextPacket(int timeoutMs, Packet& packet) {
    ssize_t received = socket.receive(receiveBuffer, sizeof receiveBuffer, timeoutMs);
    if (received <= 0) return false;
    if (!parseIpv4Header(receiveBuffer, size_t(received), packet.ip)) return false;
    if (packet.ip.protocol != ipprotoTcpNum) return false;
    return parseTcpSegment(receiveBuffer + packet.ip.headerLen, packet.ip.totalLen - packet.ip.headerLen, packet.ip.src, packet.ip.dst, packet.tcp);
}

bool TcpConnection::belongs(const Packet& packet) const {
    return packet.ip.src == remoteIp && packet.ip.dst == localIp && packet.tcp.srcPort == remotePort && packet.tcp.dstPort == localPort;
}

void TcpConnection::sendSegment(uint8_t flags, uint32_t sequence, const uint8_t* payload, size_t length, bool withMss) {
    uint8_t packet[ipv4HeaderLen + tcpHeaderLen + tcpMssOptionLen + ourMss];
    TcpInfo segment;
    segment.srcPort = localPort;
    segment.dstPort = remotePort;
    segment.seq = sequence;
    segment.ack = (flags & tcpAck) ? nextReceiveSeq : 0;
    segment.flags = flags;
    segment.window = ourWindow;
    segment.mss = withMss ? ourMss : -1;
    segment.payload = payload;
    segment.payloadLen = length;
    size_t tcpLength = buildTcpSegment(packet + ipv4HeaderLen, localIp, remoteIp, segment);

    if (++packetId == 0) packetId = 1; // never send ip id zero
    buildIpv4Header(packet, localIp, remoteIp, packetId, ipprotoTcpNum, tcpLength);

    Ipv4Info ip;
    ip.src = localIp;
    ip.dst = remoteIp;
    ip.ttl = 64;
    ip.id = packetId;
    ip.protocol = ipprotoTcpNum;
    log.write("SEND", ip, segment);
    socket.send(packet, ipv4HeaderLen + tcpLength, remoteIp);
}

void TcpConnection::sendAck() { sendSegment(tcpAck, nextSendSeq, nullptr, 0, false); }
void TcpConnection::sendSynAck() { sendSegment(tcpSyn | tcpAck, initialSendSeq, nullptr, 0, true); }
void TcpConnection::sendData(uint32_t sequence, size_t length, bool includeFin) {
    const uint8_t* payload = sendBuf + (sequence - sendSeq);
    sendSegment(tcpAck | tcpPsh | (includeFin ? tcpFin : 0), sequence, payload, length, false);
}

void TcpConnection::step(int64_t deadline) {
    int64_t now = nowMs();
    int64_t waitMs = std::max<int64_t>(0, deadline - now);
    if (rtoDeadline >= 0) waitMs = std::min(waitMs, std::max<int64_t>(0, rtoDeadline - now));

    Packet packet;
    bool arrived = nextPacket(int(waitMs), packet);

    for (int burstCount = 0; arrived && burstCount < 512; ++burstCount) {
        if (belongs(packet)) {
            log.write("RECV", packet.ip, packet.tcp);
            handleSegment(packet.tcp);
            if (connState == TcpState::Closed) return;
            output();
        }
        arrived = nextPacket(0, packet);
    }

    if (rtoDeadline >= 0 && nowMs() >= rtoDeadline) onTimeout();
    output();
}

void TcpConnection::established(const TcpInfo& segment, int64_t firstSend, bool retransmitted) {
    unackedSeq = initialSendSeq + 1;
    peerWindow = segment.window;
    wndSeq = segment.seq;
    wndAck = segment.ack;
    sendSeq = unackedSeq;
    sendLen = 0;
    if (!retransmitted) rttSample(nowMs() - firstSend);
    congestionWindow = initialWindowSegments * mss;
    ssThresh = 0xFFFFFFFFu;
    recoverySeq = initialSendSeq;
    lastProgress = nowMs();
    connState = TcpState::Established;
}

bool TcpConnection::connect(uint32_t remoteIp, uint16_t remotePort) {
    reset();
    this->remoteIp = remoteIp;
    this->remotePort = remotePort;
    localIp = localAddressFor(remoteIp);
    if (localIp == 0) {
        fail(TcpError::Timeout);
        return false;
    }
    localPort = uint16_t(61000 + random32() % (65535 - 61000 + 1)); // stay above ephemeral port range
    initialSendSeq = random32();
    unackedSeq = initialSendSeq;
    nextSendSeq = highestSentSeq = initialSendSeq + 1;
    connState = TcpState::SynSent;

    int64_t startedAt = nowMs();
    int64_t giveUpAt = startedAt + handshakeGiveUpMs;
    int64_t nextSendAt = startedAt;
    int sendCount = 0;
    while (nowMs() < giveUpAt) {
        if (nowMs() >= nextSendAt) {
            sendSegment(tcpSyn, initialSendSeq, nullptr, 0, true);
            ++sendCount;
            nextSendAt = nowMs() + handshakeRetryMs;
        }
        Packet packet;
        int waitMs = int(std::max<int64_t>(0, std::min(nextSendAt, giveUpAt) - nowMs()));
        if (!nextPacket(waitMs, packet) || !belongs(packet)) continue;
        log.write("RECV", packet.ip, packet.tcp);
        const TcpInfo& segment = packet.tcp;
        bool ackOk = (segment.flags & tcpAck) && segment.ack == initialSendSeq + 1;
        if (segment.flags & tcpRst) {
            if (ackOk) {
                fail(TcpError::Refused);
                return false;
            }
            continue;
        }
        if ((segment.flags & tcpSyn) && ackOk) {
            initialReceiveSeq = segment.seq;
            nextReceiveSeq = initialReceiveSeq + 1;
            mss = std::min<uint32_t>(ourMss, segment.mss > 0 ? uint32_t(segment.mss) : defaultPeerMss);
            established(segment, startedAt, sendCount > 1);
            sendAck();
            return true;
        }
    }
    fail(TcpError::Timeout);
    return false;
}

bool TcpConnection::accept(uint16_t localPort) {
    reset();
    this->localPort = localPort;
    connState = TcpState::Listen;

    Packet packet;
    for (;;) {
        if (!nextPacket(1000, packet)) continue;
        const TcpInfo& segment = packet.tcp;
        if (segment.dstPort != localPort) continue;
        if ((segment.flags & tcpSyn) && !(segment.flags & (tcpAck | tcpRst | tcpFin))) break;
    }
    localIp = packet.ip.dst; // answer on the syn address
    remoteIp = packet.ip.src;
    remotePort = packet.tcp.srcPort;
    log.write("RECV", packet.ip, packet.tcp);
    initialReceiveSeq = packet.tcp.seq;
    nextReceiveSeq = initialReceiveSeq + 1;
    mss = std::min<uint32_t>(ourMss, packet.tcp.mss > 0 ? uint32_t(packet.tcp.mss) : defaultPeerMss);
    initialSendSeq = random32();
    unackedSeq = initialSendSeq;
    nextSendSeq = highestSentSeq = initialSendSeq + 1;
    connState = TcpState::SynReceived;

    int64_t startedAt = nowMs();
    int64_t giveUpAt = startedAt + handshakeGiveUpMs;
    int64_t nextSendAt = startedAt;
    int sendCount = 0;
    while (nowMs() < giveUpAt) {
        if (nowMs() >= nextSendAt) {
            sendSynAck();
            ++sendCount;
            nextSendAt = nowMs() + handshakeRetryMs;
        }
        int waitMs = int(std::max<int64_t>(0, std::min(nextSendAt, giveUpAt) - nowMs()));
        if (!nextPacket(waitMs, packet) || !belongs(packet)) continue;
        log.write("RECV", packet.ip, packet.tcp);
        const TcpInfo& segment = packet.tcp;
        if (segment.flags & tcpRst) {
            fail(TcpError::Reset);
            return false;
        }
        if ((segment.flags & tcpSyn) && !(segment.flags & tcpAck)) {
            if (segment.seq == initialReceiveSeq) sendSynAck(); // our syn ack was lost
            continue;
        }
        if ((segment.flags & tcpAck) && segment.ack == initialSendSeq + 1) {
            established(segment, startedAt, sendCount > 1);
            handleData(segment); // request can ride this segment
            return true;
        }
    }
    fail(TcpError::Timeout);
    return false;
}

void TcpConnection::handleSegment(const TcpInfo& segment) {
    if (segment.flags & tcpRst) {
        fail(TcpError::Reset);
        return;
    }
    if (segment.flags & tcpSyn) {
        sendAck(); // lost handshake ack retry
        return;
    }
    if (!(segment.flags & tcpAck)) return;
    handleAck(segment);
    if (connState == TcpState::Closed) return;
    handleData(segment);
}

void TcpConnection::handleAck(const TcpInfo& segment) {
    uint32_t ack = segment.ack;
    if (seqGt(ack, highestSentSeq)) return; // ack covers unsent data
    uint32_t oldWindow = peerWindow;
    if (seqLe(unackedSeq, ack) && (seqLt(wndSeq, segment.seq) || (wndSeq == segment.seq && seqLe(wndAck, ack)))) {
        peerWindow = segment.window;
        wndSeq = segment.seq;
        wndAck = ack;
    }
    if (seqGt(ack, unackedSeq)) {
        newAck(ack);
    } else if (ack == unackedSeq && segment.payloadLen == 0 && !(segment.flags & tcpFin) && segment.window == oldWindow && highestSentSeq != unackedSeq) {
        duplicateAck();
    }
}

void TcpConnection::newAck(uint32_t ack) {
    uint32_t acked = ack - unackedSeq;
    int64_t now = nowMs();
    if (rttTiming && seqGe(ack, rttSeq)) {
        rttSample(now - rttStart);
        rttTiming = false;
    }
    if (finSent && seqGt(ack, finSeq)) finAcked = true;
    unackedSeq = ack;
    if (seqLt(nextSendSeq, unackedSeq)) nextSendSeq = unackedSeq;
    lastProgress = now;
    dupAcks = 0;

    if (inRecovery) {
        if (seqGe(ack, recoverySeq)) {
            congestionWindow = ssThresh;
            inRecovery = false;
        } else {
            retransmitFirst(); // partial ack means another loss
            congestionWindow = (congestionWindow > acked ? congestionWindow - acked : 0) + mss;
        }
    } else if (congestionWindow < ssThresh) { congestionWindow += std::min(acked, mss);
    } else {
        avoidBytes += acked; // about one mss each rtt
        if (avoidBytes >= congestionWindow) {
            avoidBytes -= congestionWindow;
            congestionWindow += mss;
        }
    }
    congestionWindow = std::min(congestionWindow, maxCwnd);

    rtoDeadline = (unackedSeq == highestSentSeq) ? -1 : now + rtoMs;

    if (finAcked) {
        if (connState == TcpState::FinWait1) connState = TcpState::FinWait2;
        else if (connState == TcpState::Closing || connState == TcpState::LastAck) connState = TcpState::Closed;
    }
}

void TcpConnection::duplicateAck() {
    ++dupAcks;
    if (inRecovery) {
        congestionWindow += mss; // extra dupack inflates window
        return;
    }
    if (dupAcks == 3 && seqGt(unackedSeq, recoverySeq)) { // reduce window once per round
        uint32_t inFlight = highestSentSeq - unackedSeq;
        ssThresh = std::max(inFlight / 2, 2 * mss);
        recoverySeq = highestSentSeq;
        retransmitFirst();
        congestionWindow = ssThresh + 3 * mss;
        inRecovery = true;
        rtoDeadline = nowMs() + rtoMs;
    }
}

void TcpConnection::handleData(const TcpInfo& segment) {
    bool hasFin = segment.flags & tcpFin;
    if (segment.payloadLen == 0 && !hasFin) return;
    if (peerFin) {
        sendAck();
        return;
    }

    uint32_t sequence = segment.seq;
    if (hasFin && !sawFin) {
        sawFin = true;
        peerFinSeq = sequence + uint32_t(segment.payloadLen);
    }

    const uint8_t* data = segment.payload;
    size_t length = segment.payloadLen;
    if (seqLt(sequence, nextReceiveSeq)) {
        uint32_t skip = nextReceiveSeq - sequence;
        if (skip >= length) {
            length = 0;
        } else {
            data += skip;
            length -= skip;
            sequence = nextReceiveSeq;
        }
    }
    uint32_t windowEnd = nextReceiveSeq + ourWindow;
    if (length > 0 && seqGt(sequence + uint32_t(length), windowEnd))
        length = seqGe(sequence, windowEnd) ? 0 : size_t(windowEnd - sequence);

    if (length > 0) {
        if (sequence == nextReceiveSeq) {
            ready.append(reinterpret_cast<const char*>(data), length);
            nextReceiveSeq += uint32_t(length);
            drainOutOfOrder();
        } else {
            std::string& slot = outOfOrder[sequence - initialReceiveSeq]; // key ignores sequence wrap
            if (slot.size() < length) slot.assign(reinterpret_cast<const char*>(data), length);
        }
    }

    if (sawFin && nextReceiveSeq == peerFinSeq) peerFinReached();
    sendAck();
}

void TcpConnection::drainOutOfOrder() {
    while (!outOfOrder.empty()) {
        auto entry = outOfOrder.begin();
        uint32_t segmentStart = initialReceiveSeq + entry->first;
        if (seqGt(segmentStart, nextReceiveSeq)) break;
        uint32_t segmentEnd = segmentStart + uint32_t(entry->second.size());
        if (seqGt(segmentEnd, nextReceiveSeq)) {
            ready.append(entry->second, size_t(nextReceiveSeq - segmentStart), std::string::npos);
            nextReceiveSeq = segmentEnd;
        }
        outOfOrder.erase(entry);
    }
}

void TcpConnection::peerFinReached() {
    nextReceiveSeq += 1; // fin consumes one sequence number
    peerFin = true;
    outOfOrder.clear();
    switch (connState) {
        case TcpState::Established: connState = TcpState::CloseWait; break;
        case TcpState::FinWait1:
            connState = finAcked ? TcpState::Closed : TcpState::Closing;
            break;
        case TcpState::FinWait2: connState = TcpState::Closed; break;
        default: break;
    }
}

void TcpConnection::rttSample(int64_t elapsedMs) {
    double measured = double(std::max<int64_t>(elapsedMs, 1));
    if (!haveRtt) {
        smoothedRtt = measured;
        rttVar = measured / 2;
        haveRtt = true;
    } else {
        rttVar = 0.75 * rttVar + 0.25 * (smoothedRtt > measured ? smoothedRtt - measured : measured - smoothedRtt);
        smoothedRtt = 0.875 * smoothedRtt + 0.125 * measured;
    }
    int64_t timeout = int64_t(smoothedRtt + std::max(1.0, 4 * rttVar));
    rtoMs = std::clamp(timeout, minRtoMs, maxRtoMs);
}

void TcpConnection::retransmitFirst() {
    rttTiming = false; // karn skips retransmitted samples
    if (seqLt(unackedSeq, dataEnd())) {
        size_t length = std::min<size_t>(mss, dataEnd() - unackedSeq);
        bool includeFin = finSent && unackedSeq + uint32_t(length) == finSeq;
        sendData(unackedSeq, length, includeFin);
    } else if (finSent && unackedSeq == finSeq) {
        sendSegment(tcpFin | tcpAck, finSeq, nullptr, 0, false);
    }
}

void TcpConnection::output() {
    switch (connState) {
        case TcpState::Established:
        case TcpState::CloseWait:
        case TcpState::FinWait1:
        case TcpState::LastAck:
        case TcpState::Closing: break;
        default: return;
    }
    for (;;) {
        if (seqLt(nextSendSeq, dataEnd())) {
            uint32_t inFlight = nextSendSeq - unackedSeq;
            uint32_t window = std::min(congestionWindow, peerWindow);
            uint32_t usableBytes = window > inFlight ? window - inFlight : 0;
            uint32_t unsentBytes = dataEnd() - nextSendSeq;
            uint32_t length = std::min({mss, unsentBytes, usableBytes});
            if (length == 0) return;

            if (length < mss && length < unsentBytes && inFlight > 0) return; // wait instead of tiny segments
            bool includeFin = finPending && length == unsentBytes;
            bool newData = seqGe(nextSendSeq, highestSentSeq);
            sendData(nextSendSeq, length, includeFin);
            if (newData && !rttTiming) {
                rttTiming = true;
                rttSeq = nextSendSeq + length;
                rttStart = nowMs();
            }
            nextSendSeq += length;
            if (includeFin) {
                finSent = true;
                finSeq = nextSendSeq;
                nextSendSeq += 1;
            }
        } else if (finPending && nextSendSeq == dataEnd()) {
            sendSegment(tcpFin | tcpAck, nextSendSeq, nullptr, 0, false);
            finSent = true;
            finSeq = nextSendSeq;
            nextSendSeq += 1;
        } else {
            return;
        }
        if (seqGt(nextSendSeq, highestSentSeq)) highestSentSeq = nextSendSeq;
        if (rtoDeadline < 0) rtoDeadline = nowMs() + rtoMs;
    }
}

void TcpConnection::onTimeout() {
    if (unackedSeq == highestSentSeq) {
        rtoDeadline = -1;
        return;
    }
    uint32_t inFlight = highestSentSeq - unackedSeq;
    ssThresh = std::max(inFlight / 2, 2 * mss);
    congestionWindow = mss;
    avoidBytes = 0;
    dupAcks = 0;
    inRecovery = false;
    recoverySeq = highestSentSeq;
    rtoMs = std::min(rtoMs * 2, maxRtoMs);
    rttTiming = false;
    nextSendSeq = unackedSeq; // resend from the first hole
    rtoDeadline = -1;
    output();
    if (rtoDeadline < 0) rtoDeadline = nowMs() + rtoMs;
}

bool TcpConnection::sendAll(const uint8_t* data, size_t length) {
    if (connState != TcpState::Established && connState != TcpState::CloseWait) return false;
    if (length == 0) return true;
    sendBuf = data;
    sendLen = length;
    sendSeq = unackedSeq;
    lastProgress = nowMs();
    output();
    while (seqLt(unackedSeq, dataEnd())) {
        if (err != TcpError::None || connState == TcpState::Closed) return false;
        if (nowMs() - lastProgress > noProgressMs) {
            fail(TcpError::Timeout);
            return false;
        }
        step(nowMs() + 200);
    }
    sendBuf = nullptr;
    sendSeq = unackedSeq;
    sendLen = 0;
    return true;
}

long TcpConnection::receive(uint8_t* buffer, size_t capacity, int timeoutMs) {
    int64_t deadline = nowMs() + timeoutMs;
    while (ready.empty()) {
        if (peerFin) return 0;
        if (err != TcpError::None || connState == TcpState::Closed) return -1;
        if (nowMs() >= deadline) return -2;
        step(deadline);
    }
    size_t byteCount = std::min(capacity, ready.size());
    std::memcpy(buffer, ready.data(), byteCount);
    ready.erase(0, byteCount);
    return long(byteCount);
}

void TcpConnection::close() {
    if (err != TcpError::None) return;
    if (connState == TcpState::Established) connState = TcpState::FinWait1;
    else if (connState == TcpState::CloseWait) connState = TcpState::LastAck;
    else {
        connState = TcpState::Closed;
        return;
    }
    finPending = true;
    int64_t deadline = nowMs() + closeMs;
    output();
    while (nowMs() < deadline && err == TcpError::None) {
        if (finAcked && peerFin) break;
        step(deadline);
    }
    connState = TcpState::Closed; // no time wait after close
    rtoDeadline = -1;
}
