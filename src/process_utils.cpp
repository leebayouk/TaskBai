#include "process_utils.hpp"
#include <cstdio>
#include <unordered_map>
#include <unordered_set>
namespace taskbai {
namespace {
void CollectDescendantsPostOrder(
    uint32_t pid,
    const std::unordered_map<uint32_t, std::vector<uint32_t>>& children_map,
    std::unordered_set<uint32_t>& visited,
    std::vector<uint32_t>& out,
    uint32_t depth
) {
    if (depth > 64 || !visited.insert(pid).second) return;
    auto it = children_map.find(pid);
    if (it != children_map.end()) {
        for (uint32_t child : it->second) CollectDescendantsPostOrder(child, children_map, visited, out, depth + 1);
    }
    out.push_back(pid);
}
void EmitTreePreOrder(
    size_t node_idx,
    const std::vector<ProcessNodeRef>& nodes,
    const std::unordered_map<uint32_t, std::vector<size_t>>& children_by_pid,
    std::vector<uint8_t>& visited,
    std::vector<TreeDisplayRow>& out,
    uint32_t depth
) {
    if (depth > 32 || node_idx >= nodes.size() || visited[node_idx]) return;
    visited[node_idx] = 1;
    out.push_back(TreeDisplayRow{nodes[node_idx].original_index, depth});
    auto it = children_by_pid.find(nodes[node_idx].pid);
    if (it != children_by_pid.end()) {
        for (size_t child_idx : it->second) EmitTreePreOrder(child_idx, nodes, children_by_pid, visited, out, depth + 1);
    }
}
}  // namespace

const char* PriorityClassName(uint32_t priority_class) {
    switch (priority_class) {
        case kPriorityIdle: return "Idle";
        case kPriorityBelowNormal: return "Below Normal";
        case kPriorityNormal: return "Normal";
        case kPriorityAboveNormal: return "Above Normal";
        case kPriorityHigh: return "High";
        case kPriorityRealtime: return "Realtime";
        default: return "Unknown";
    }
}
bool IsProtectedSystemPid(uint32_t pid, uint32_t self_pid) { return pid == 0 || pid == 4 || pid == self_pid; }
bool IsPotentiallyBlockingHandleAccess(uint32_t granted_access) {
    return granted_access == 0x0012019f || granted_access == 0x001a019f ||
           granted_access == 0x00120189 || granted_access == 0x00100000;
}
uint64_t SanitizeAffinityMask(uint64_t requested_mask, uint64_t system_mask) { return requested_mask & system_mask; }
std::string FormatAffinityMaskHex(uint64_t mask) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(mask));
    return std::string(buf);
}

std::vector<uint32_t> CollectProcessTreePids(const std::vector<ProcessNodeRef>& nodes, uint32_t root_pid) {
    std::unordered_map<uint32_t, std::vector<uint32_t>> children_map;
    bool root_exists = false;
    for (const ProcessNodeRef& n : nodes) {
        if (n.pid == root_pid) root_exists = true;
        if (n.parent_pid != 0 && n.parent_pid != n.pid) children_map[n.parent_pid].push_back(n.pid);
    }
    std::vector<uint32_t> out;
    if (!root_exists) return out;
    std::unordered_set<uint32_t> visited;
    CollectDescendantsPostOrder(root_pid, children_map, visited, out, 0);
    return out;
}

std::vector<TreeDisplayRow> BuildProcessTreeRows(const std::vector<ProcessNodeRef>& nodes) {
    std::unordered_map<uint32_t, size_t> pid_to_idx;
    pid_to_idx.reserve(nodes.size());
    for (size_t i = 0; i < nodes.size(); ++i) pid_to_idx.emplace(nodes[i].pid, i);

    std::unordered_map<uint32_t, std::vector<size_t>> children_by_pid;
    std::vector<size_t> roots;
    roots.reserve(nodes.size());
    for (size_t i = 0; i < nodes.size(); ++i) {
        const ProcessNodeRef& n = nodes[i];
        if (n.parent_pid != 0 && n.parent_pid != n.pid && pid_to_idx.count(n.parent_pid) > 0) {
            children_by_pid[n.parent_pid].push_back(i);
        } else {
            roots.push_back(i);
        }
    }

    std::vector<uint8_t> visited(nodes.size(), 0);
    std::vector<TreeDisplayRow> out;
    out.reserve(nodes.size());
    for (size_t root_idx : roots) EmitTreePreOrder(root_idx, nodes, children_by_pid, visited, out, 0);
    for (size_t i = 0; i < nodes.size(); ++i) {
        if (!visited[i]) EmitTreePreOrder(i, nodes, children_by_pid, visited, out, 0);
    }
    return out;
}
std::string NormalizeAppGroupKey(std::string_view display_name, std::string_view exe_name) {
    const std::string_view src = !display_name.empty() ? display_name : exe_name;
    std::string out;
    out.reserve(src.size());
    for (char c : src) {
        if (c >= 'A' && c <= 'Z') out.push_back(static_cast<char>(c - 'A' + 'a'));
        else out.push_back(c);
    }
    return out;
}

}  // namespace taskbai
