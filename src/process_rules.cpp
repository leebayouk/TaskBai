#include "process_rules.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace taskbai {
namespace {

std::string TrimAscii(std::string_view in) {
    size_t b = 0;
    while (b < in.size() && (in[b] == ' ' || in[b] == '\t' || in[b] == '\r' || in[b] == '\n')) ++b;
    size_t e = in.size();
    while (e > b && (in[e - 1] == ' ' || in[e - 1] == '\t' || in[e - 1] == '\r' || in[e - 1] == '\n')) --e;
    return std::string(in.substr(b, e - b));
}

bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool IsValidPriorityClass(uint32_t p) {
    return p == kPriorityIdle || p == kPriorityBelowNormal || p == kPriorityNormal ||
           p == kPriorityAboveNormal || p == kPriorityHigh || p == kPriorityRealtime;
}

}  // namespace

std::string NormalizeRuleExeName(std::string_view raw) {
    std::string s = TrimAscii(raw);
    const size_t slash = s.find_last_of("\\/");
    if (slash != std::string::npos) {
        s = s.substr(slash + 1);
    }
    for (char& ch : s) {
        if (ch == '|' || ch == '\r' || ch == '\n') ch = '_';
        else ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

const ProcessRule* FindMatchingProcessRule(const std::vector<ProcessRule>& rules, std::string_view process_name) {
    if (process_name.empty()) return nullptr;
    for (const auto& r : rules) {
        if (!r.enabled || r.exe_name.empty()) continue;
        if (EqualsIgnoreCaseAscii(r.exe_name, process_name)) {
            return &r;
        }
    }
    return nullptr;
}

std::string SerializeProcessRules(const std::vector<ProcessRule>& rules) {
    std::string out;
    out += "# TaskBai Process Watchdog Rules (v1)\n";
    for (const auto& r : rules) {
        const std::string exe = NormalizeRuleExeName(r.exe_name);
        if (exe.empty()) continue;
        char buf[160]{};
        std::snprintf(
            buf, sizeof(buf),
            "|%d|%d|%u|%d|%llX|%d|%d\n",
            r.enabled ? 1 : 0,
            r.set_priority ? 1 : 0,
            IsValidPriorityClass(r.priority_class) ? r.priority_class : kPriorityNormal,
            r.set_affinity ? 1 : 0,
            static_cast<unsigned long long>(r.affinity_mask),
            r.set_eco_qos ? 1 : 0,
            r.eco_qos_enable ? 1 : 0
        );
        out += exe;
        out += buf;
    }
    return out;
}

std::vector<ProcessRule> ParseProcessRules(std::string_view content) {
    std::vector<ProcessRule> out;
    std::istringstream iss{std::string(content)};
    std::string line;
    while (std::getline(iss, line)) {
        const std::string trimmed = TrimAscii(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;

        std::vector<std::string> parts;
        size_t start = 0;
        for (;;) {
            const size_t sep = trimmed.find('|', start);
            if (sep == std::string::npos) {
                parts.push_back(trimmed.substr(start));
                break;
            }
            parts.push_back(trimmed.substr(start, sep - start));
            start = sep + 1;
        }
        if (parts.size() < 8) continue;

        ProcessRule r{};
        r.exe_name = NormalizeRuleExeName(parts[0]);
        if (r.exe_name.empty()) continue;
        r.enabled = (std::strtoul(parts[1].c_str(), nullptr, 10) != 0);
        r.set_priority = (std::strtoul(parts[2].c_str(), nullptr, 10) != 0);
        const uint32_t pri = static_cast<uint32_t>(std::strtoul(parts[3].c_str(), nullptr, 10));
        r.priority_class = IsValidPriorityClass(pri) ? pri : kPriorityNormal;
        r.set_affinity = (std::strtoul(parts[4].c_str(), nullptr, 10) != 0);
        r.affinity_mask = static_cast<uint64_t>(std::strtoull(parts[5].c_str(), nullptr, 16));
        r.set_eco_qos = (std::strtoul(parts[6].c_str(), nullptr, 10) != 0);
        r.eco_qos_enable = (std::strtoul(parts[7].c_str(), nullptr, 10) != 0);
        out.push_back(std::move(r));
    }
    return out;
}

}  // namespace taskbai
