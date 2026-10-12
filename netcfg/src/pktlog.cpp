#include "pktlog.h"

PacketLog::~PacketLog() {
    if (file) fclose(file);
}

bool PacketLog::open(const std::string& path) {
    if (path.empty()) return true; // empty path disables logging
    file = fopen(path.c_str(), "w");
    return file != nullptr;
}

void PacketLog::write(const char* direction, const Ipv4Info& ip, const TcpInfo& tcp) {
    if (!file) return;
    char maximumSegment[16] = "-";
    if (tcp.mss >= 0) snprintf(maximumSegment, sizeof maximumSegment, "%d", tcp.mss);
    fprintf(file, "%s %s:%u > %s:%u ttl=%u id=%u seq=%u ack=%u flags=0x%02x win=%u len=%zu mss=%s\n",
            direction, ipv4ToString(ip.src).c_str(), unsigned(tcp.srcPort),
            ipv4ToString(ip.dst).c_str(), unsigned(tcp.dstPort), unsigned(ip.ttl),
            unsigned(ip.id), unsigned(tcp.seq), unsigned(tcp.ack), unsigned(tcp.flags),
            unsigned(tcp.window), tcp.payloadLen, maximumSegment);
    fflush(file);
}
