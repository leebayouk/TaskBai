#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace taskbai {

enum class NetProto : uint8_t {
    Tcp4 = 0,
    Tcp6,
    Udp4,
    Udp6
};

struct NetConnectionEntry {
    uint32_t pid = 0;
    NetProto proto = NetProto::Tcp4;
    std::string local_addr;
    uint16_t local_port = 0;
    std::string remote_addr;
    uint16_t remote_port = 0;
    std::string state;
    bool is_established = false;
    bool is_listening = false;
};

const char* NetProtoLabel(NetProto proto);
std::vector<NetConnectionEntry> EnumerateNetworkConnections();

}  // namespace taskbai
