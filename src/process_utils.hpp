#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
namespace taskbai {
inline constexpr uint32_t kPriorityIdle = 0x00000040;
inline constexpr uint32_t kPriorityBelowNormal = 0x00004000;
inline constexpr uint32_t kPriorityNormal = 0x00000020;
inline constexpr uint32_t kPriorityAboveNormal = 0x00008000;
inline constexpr uint32_t kPriorityHigh = 0x00000080;
inline constexpr uint32_t kPriorityRealtime = 0x00000100;

struct ProcessNodeRef {
    uint32_t pid = 0;
    uint32_t parent_pid = 0;
    size_t original_index = 0;
};
struct TreeDisplayRow {
    size_t original_index = 0;
    uint32_t depth = 0;
};

const char* PriorityClassName(uint32_t priority_class);
bool IsProtectedSystemPid(uint32_t pid, uint32_t self_pid);
bool IsPotentiallyBlockingHandleAccess(uint32_t granted_access);
uint64_t SanitizeAffinityMask(uint64_t requested_mask, uint64_t system_mask);
std::string FormatAffinityMaskHex(uint64_t mask);
std::vector<uint32_t> CollectProcessTreePids(const std::vector<ProcessNodeRef>& nodes, uint32_t root_pid);
std::vector<TreeDisplayRow> BuildProcessTreeRows(const std::vector<ProcessNodeRef>& nodes);
std::string NormalizeAppGroupKey(std::string_view display_name, std::string_view exe_name);
}  // namespace taskbai
