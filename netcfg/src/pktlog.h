// pktlog.h — the --log packet log (PDF section 2.6).
#pragma once

#include <cstdio>
#include <string>

#include "ip.h"
#include "tcp_segment.h"

class PacketLog {
public:
    PacketLog() = default;
    ~PacketLog();
    PacketLog(const PacketLog&) = delete;
    PacketLog& operator=(const PacketLog&) = delete;

    // Empty path means logging is off. Returns false if the file cannot be opened.
    bool open(const std::string& path);

    // dir is "SEND" or "RECV". Flushes after every line.
    void write(const char* dir, const Ipv4Info& ip, const TcpInfo& tcp);

private:
    FILE* file_ = nullptr;
};
