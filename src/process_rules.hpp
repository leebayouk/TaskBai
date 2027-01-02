#pragma once

#include "process_utils.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace taskbai {

struct ProcessRule {
    std::string exe_name;
    bool enabled = true;
    bool set_priority = false;
    uint32_t priority_class = kPriorityNormal;
    bool set_affinity = false;
    uint64_t affinity_mask = 0;
    bool set_eco_qos = false;
    bool eco_qos_enable = true;
};

std::string NormalizeRuleExeName(std::string_view raw);
const ProcessRule* FindMatchingProcessRule(const std::vector<ProcessRule>& rules, std::string_view process_name);
std::string SerializeProcessRules(const std::vector<ProcessRule>& rules);
std::vector<ProcessRule> ParseProcessRules(std::string_view content);

}  // namespace taskbai
