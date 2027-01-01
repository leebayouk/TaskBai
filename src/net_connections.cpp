#include "net_connections.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace taskbai {
namespace {

const char* TcpStateLabel(DWORD state) {
    switch (state) {
        case MIB_TCP_STATE_CLOSED:     return "Closed";
        case MIB_TCP_STATE_LISTEN:     return "Listening";
        case MIB_TCP_STATE_SYN_SENT:   return "SYN Sent";
        case MIB_TCP_STATE_SYN_RCVD:   return "SYN Recv";
        case MIB_TCP_STATE_ESTAB:      return "Established";
        case MIB_TCP_STATE_FIN_WAIT1:  return "FIN Wait 1";
        case MIB_TCP_STATE_FIN_WAIT2:  return "FIN Wait 2";
        case MIB_TCP_STATE_CLOSE_WAIT: return "Close Wait";
        case MIB_TCP_STATE_CLOSING:    return "Closing";
        case MIB_TCP_STATE_LAST_ACK:   return "Last ACK";
        case MIB_TCP_STATE_TIME_WAIT:  return "Time Wait";
        case MIB_TCP_STATE_DELETE_TCB: return "Delete TCB";
        default:                       return "Unknown";
    }
}

std::string FormatIpv4(DWORD addr) {
    IN_ADDR in{};
    in.S_un.S_addr = addr;
    char buf[INET_ADDRSTRLEN]{};
    if (InetNtopA(AF_INET, &in, buf, sizeof(buf)) != nullptr) return std::string(buf);
    return "0.0.0.0";
}

std::string FormatIpv6(const UCHAR addr[16]) {
    IN6_ADDR in6{};
    std::memcpy(&in6, addr, 16);
    char buf[INET6_ADDRSTRLEN]{};
    if (InetNtopA(AF_INET6, &in6, buf, sizeof(buf)) != nullptr) return std::string(buf);
    return "::";
}

void CollectTcp4(std::vector<NetConnectionEntry>& out) {
    DWORD size = 0;
    if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != ERROR_INSUFFICIENT_BUFFER ||
        size == 0 || size > 16u * 1024u * 1024u) {
        return;
    }
    std::vector<uint8_t> buf(size);
    if (GetExtendedTcpTable(buf.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0) != NO_ERROR) return;

    const auto* tbl = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(buf.data());
    out.reserve(out.size() + tbl->dwNumEntries);
    for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
        const auto& row = tbl->table[i];
        NetConnectionEntry e{};
        e.pid = row.dwOwningPid;
        e.proto = NetProto::Tcp4;
        e.local_addr = FormatIpv4(row.dwLocalAddr);
        e.local_port = ntohs(static_cast<u_short>(row.dwLocalPort));
        e.is_listening = (row.dwState == MIB_TCP_STATE_LISTEN);
        e.is_established = (row.dwState == MIB_TCP_STATE_ESTAB);
        e.remote_addr = e.is_listening ? "*" : FormatIpv4(row.dwRemoteAddr);
        e.remote_port = e.is_listening ? 0u : ntohs(static_cast<u_short>(row.dwRemotePort));
        e.state = TcpStateLabel(row.dwState);
        out.push_back(std::move(e));
    }
}

void CollectTcp6(std::vector<NetConnectionEntry>& out) {
    DWORD size = 0;
    if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0) != ERROR_INSUFFICIENT_BUFFER ||
        size == 0 || size > 16u * 1024u * 1024u) {
        return;
    }
    std::vector<uint8_t> buf(size);
    if (GetExtendedTcpTable(buf.data(), &size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0) != NO_ERROR) return;

    const auto* tbl = reinterpret_cast<const MIB_TCP6TABLE_OWNER_PID*>(buf.data());
    out.reserve(out.size() + tbl->dwNumEntries);
    for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
        const auto& row = tbl->table[i];
        NetConnectionEntry e{};
        e.pid = row.dwOwningPid;
        e.proto = NetProto::Tcp6;
        e.local_addr = FormatIpv6(row.ucLocalAddr);
        e.local_port = ntohs(static_cast<u_short>(row.dwLocalPort));
        e.is_listening = (row.dwState == MIB_TCP_STATE_LISTEN);
        e.is_established = (row.dwState == MIB_TCP_STATE_ESTAB);
        e.remote_addr = e.is_listening ? "*" : FormatIpv6(row.ucRemoteAddr);
        e.remote_port = e.is_listening ? 0u : ntohs(static_cast<u_short>(row.dwRemotePort));
        e.state = TcpStateLabel(row.dwState);
        out.push_back(std::move(e));
    }
}

void CollectUdp4(std::vector<NetConnectionEntry>& out) {
    DWORD size = 0;
    if (GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) != ERROR_INSUFFICIENT_BUFFER ||
        size == 0 || size > 16u * 1024u * 1024u) {
        return;
    }
    std::vector<uint8_t> buf(size);
    if (GetExtendedUdpTable(buf.data(), &size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0) != NO_ERROR) return;

    const auto* tbl = reinterpret_cast<const MIB_UDPTABLE_OWNER_PID*>(buf.data());
    out.reserve(out.size() + tbl->dwNumEntries);
    for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
        const auto& row = tbl->table[i];
        NetConnectionEntry e{};
        e.pid = row.dwOwningPid;
        e.proto = NetProto::Udp4;
        e.local_addr = FormatIpv4(row.dwLocalAddr);
        e.local_port = ntohs(static_cast<u_short>(row.dwLocalPort));
        e.remote_addr = "*";
        e.remote_port = 0;
        e.state = "UDP";
        e.is_listening = true;
        out.push_back(std::move(e));
    }
}

void CollectUdp6(std::vector<NetConnectionEntry>& out) {
    DWORD size = 0;
    if (GetExtendedUdpTable(nullptr, &size, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0) != ERROR_INSUFFICIENT_BUFFER ||
        size == 0 || size > 16u * 1024u * 1024u) {
        return;
    }
    std::vector<uint8_t> buf(size);
    if (GetExtendedUdpTable(buf.data(), &size, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0) != NO_ERROR) return;

    const auto* tbl = reinterpret_cast<const MIB_UDP6TABLE_OWNER_PID*>(buf.data());
    out.reserve(out.size() + tbl->dwNumEntries);
    for (DWORD i = 0; i < tbl->dwNumEntries; ++i) {
        const auto& row = tbl->table[i];
        NetConnectionEntry e{};
        e.pid = row.dwOwningPid;
        e.proto = NetProto::Udp6;
        e.local_addr = FormatIpv6(row.ucLocalAddr);
        e.local_port = ntohs(static_cast<u_short>(row.dwLocalPort));
        e.remote_addr = "*";
        e.remote_port = 0;
        e.state = "UDP";
        e.is_listening = true;
        out.push_back(std::move(e));
    }
}

}  // namespace

const char* NetProtoLabel(NetProto proto) {
    switch (proto) {
        case NetProto::Tcp4: return "TCP";
        case NetProto::Tcp6: return "TCPv6";
        case NetProto::Udp4: return "UDP";
        case NetProto::Udp6: return "UDPv6";
        default:             return "Unknown";
    }
}

std::vector<NetConnectionEntry> EnumerateNetworkConnections() {
    std::vector<NetConnectionEntry> out;
    CollectTcp4(out);
    CollectTcp6(out);
    CollectUdp4(out);
    CollectUdp6(out);

    std::sort(out.begin(), out.end(), [](const NetConnectionEntry& a, const NetConnectionEntry& b) {
        if (a.is_established != b.is_established) return a.is_established > b.is_established;
        if (a.proto != b.proto) return static_cast<uint8_t>(a.proto) < static_cast<uint8_t>(b.proto);
        if (a.pid != b.pid) return a.pid < b.pid;
        return a.local_port < b.local_port;
    });
    return out;
}

}  // namespace taskbai
