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

    bool open(const std::string& path); // empty path leaves logging off

    void write(const char* dir, const Ipv4Info& ip, const TcpInfo& tcp); // one send or recv line

private:
    FILE* file_ = nullptr;
};
