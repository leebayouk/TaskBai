#pragma once

#include "net_connections.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace taskbai {

enum class SignatureTrust : uint8_t {
    Unknown = 0,
    VerifiedEmbedded,
    VerifiedCatalog,
    NotSigned,
    Untrusted
};

struct ProcessInspection {
    uint32_t pid = 0;
    std::string image_path;
    std::string command_line;
    uint64_t file_size_bytes = 0;
    std::string sha256_hex;
    SignatureTrust sig_trust = SignatureTrust::Unknown;
    std::string sig_status_text;
    std::string signer_name;
    std::vector<std::string> loaded_modules;
    std::vector<NetConnectionEntry> active_sockets;
    std::vector<std::string> env_vars;
};

ProcessInspection InspectProcessDetails(uint32_t pid);

}  // namespace taskbai
