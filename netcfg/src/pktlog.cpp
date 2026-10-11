#include "pktlog.h"

PacketLog::~PacketLog() {
    if (file_) fclose(file_);
}

bool PacketLog::open(const std::string& path) {
    if (path.empty()) return true; // empty path disables logging
    file_ = fopen(path.c_str(), "w");
    return file_ != nullptr;
}

void PacketLog::write(const char* dir, const Ipv4Info& ip, const TcpInfo& tcp) {
    if (!file_) return;
    char mss[16] = "-";
    if (tcp.mss >= 0) snprintf(mss, sizeof mss, "%d", tcp.mss);
    fprintf(file_, "%s %s:%u > %s:%u ttl=%u id=%u seq=%u ack=%u flags=0x%02x win=%u len=%zu mss=%s\n",
            dir, ipv4_to_string(ip.src).c_str(), unsigned(tcp.src_port),
            ipv4_to_string(ip.dst).c_str(), unsigned(tcp.dst_port), unsigned(ip.ttl),
            unsigned(ip.id), unsigned(tcp.seq), unsigned(tcp.ack), unsigned(tcp.flags),
            unsigned(tcp.window), tcp.payload_len, mss);
    fflush(file_); // flush after each line
}
