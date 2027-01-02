#include "process_rules.hpp"

#include <cassert>
#include <iostream>

int main() {
    using namespace taskbai;

    assert(NormalizeRuleExeName("  C:\\Games\\VALORANT.exe  ") == "valorant.exe");
    assert(NormalizeRuleExeName("Chrome.EXE") == "chrome.exe");

    std::vector<ProcessRule> rules;
    ProcessRule r1{};
    r1.exe_name = "VALORANT-Win64-Shipping.exe";
    r1.enabled = true;
    r1.set_priority = true;
    r1.priority_class = kPriorityHigh;
    r1.set_affinity = true;
    r1.affinity_mask = 0x3FULL;
    r1.set_eco_qos = false;
    rules.push_back(r1);

    ProcessRule r2{};
    r2.exe_name = "chrome.exe";
    r2.enabled = false;
    r2.set_eco_qos = true;
    r2.eco_qos_enable = true;
    rules.push_back(r2);

    const std::string saved = SerializeProcessRules(rules);
    const std::vector<ProcessRule> loaded = ParseProcessRules(saved);
    assert(loaded.size() == 2);
    assert(loaded[0].exe_name == "valorant-win64-shipping.exe");
    assert(loaded[0].enabled);
    assert(loaded[0].set_priority && loaded[0].priority_class == kPriorityHigh);
    assert(loaded[0].set_affinity && loaded[0].affinity_mask == 0x3FULL);
    assert(!loaded[0].set_eco_qos);

    assert(loaded[1].exe_name == "chrome.exe");
    assert(!loaded[1].enabled);
    assert(loaded[1].set_eco_qos && loaded[1].eco_qos_enable);

    assert(FindMatchingProcessRule(loaded, "VALORANT-Win64-Shipping.EXE") != nullptr);
    assert(FindMatchingProcessRule(loaded, "chrome.exe") == nullptr);  // disabled
    assert(FindMatchingProcessRule(loaded, "notepad.exe") == nullptr);

    std::cout << "All process_rules tests passed.\n";
    return 0;
}
