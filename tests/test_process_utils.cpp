#include "process_utils.hpp"
#include <cstdlib>
#include <iostream>
#include <vector>
int main() {
    std::vector<taskbai::ProcessNodeRef> nodes = {{100, 0, 0}, {200, 100, 1}, {300, 200, 2}, {400, 100, 3}, {500, 0, 4}};
    auto tree_pids = taskbai::CollectProcessTreePids(nodes, 100);
    if (tree_pids.size() != 4 || tree_pids.back() != 100) return EXIT_FAILURE;
    auto rows = taskbai::BuildProcessTreeRows(nodes);
    if (rows.size() != 5 || rows[0].depth != 0 || rows[1].depth != 1 || rows[2].depth != 2) return EXIT_FAILURE;
    if (taskbai::NormalizeAppGroupKey("Microsoft Edge WebView2", "msedgewebview2.exe") != "microsoft edge webview2") return EXIT_FAILURE;
    if (taskbai::NormalizeAppGroupKey("", "Chrome.exe") != "chrome.exe") return EXIT_FAILURE;
    std::cout << "All process_utils tests passed.\n";
    return EXIT_SUCCESS;
}
