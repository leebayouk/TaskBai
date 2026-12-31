#pragma once
#include "process_utils.hpp"
#include <cstdint>
#include <string>
#include <vector>
namespace taskbai {
struct ActionResult { bool ok = false; std::string message; };
ActionResult TerminateTargetProcess(uint32_t pid);
ActionResult TerminateTargetProcessTree(const std::vector<ProcessNodeRef>& nodes, uint32_t root_pid);
ActionResult SuspendTargetProcess(uint32_t pid);
ActionResult ResumeTargetProcess(uint32_t pid);
ActionResult SetTargetEfficiencyMode(uint32_t pid, bool enable);
bool QueryTargetPriority(uint32_t pid, uint32_t& out_priority_class);
ActionResult SetTargetPriority(uint32_t pid, uint32_t priority_class);
bool QueryTargetAffinity(uint32_t pid, uint64_t& out_proc_mask, uint64_t& out_sys_mask);
ActionResult SetTargetAffinity(uint32_t pid, uint64_t affinity_mask);
bool QueryTargetImagePath(uint32_t pid, std::string& out_utf8_path);
bool QueryTargetCommandLine(uint32_t pid, std::string& out_utf8_cmdline);
ActionResult OpenTargetFileLocation(uint32_t pid);
ActionResult RestartTargetProcess(uint32_t pid);
ActionResult RunNewTask(const std::string& command_utf8, bool run_as_admin);
}  // namespace taskbai
