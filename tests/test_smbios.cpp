#include "smbios_parser.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
namespace {
void AppendStrings(std::vector<uint8_t>& table, const std::vector<std::string>& strs) {
    for (const std::string& s : strs) { table.insert(table.end(), s.begin(), s.end()); table.push_back(0); }
    table.push_back(0);
}
}  // namespace
int main() {
    std::vector<uint8_t> table;
    table.insert(table.end(), {0x00, 0x12, 0x00, 0x00, 1, 2, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0});
    AppendStrings(table, {"AMI", "F12", "01/01/2025"});
    table.insert(table.end(), {0x02, 0x08, 0x01, 0x00, 1, 2, 3, 0});
    AppendStrings(table, {"Acer", "Veriton X2660G", "V1.0"});
    std::vector<uint8_t> t17(0x22, 0);
    t17[0] = 17; t17[1] = 0x22; t17[0x0C] = 0x00; t17[0x0D] = 0x40;
    t17[0x10] = 1; t17[0x12] = 0x1A; t17[0x15] = 0x80; t17[0x16] = 0x0C;
    t17[0x17] = 2; t17[0x1A] = 3; t17[0x20] = 0x80; t17[0x21] = 0x0C;
    table.insert(table.end(), t17.begin(), t17.end());
    AppendStrings(table, {"DIMM_A1", "Kingston", "KF3200C16"});
    table.insert(table.end(), {127, 4, 0xFF, 0xFF, 0, 0});

    const auto parsed = taskbai::ParseRawSmbiosTable(table.data(), table.size());
    if (parsed.bios_vendor != "AMI" || parsed.bios_version != "F12" || parsed.bios_release_date != "01/01/2025") return EXIT_FAILURE;
    if (parsed.board_manufacturer != "Acer" || parsed.board_product != "Veriton X2660G") return EXIT_FAILURE;
    if (parsed.populated_memory_slots != 1 || parsed.memory_sticks.size() != 1) return EXIT_FAILURE;
    if (parsed.memory_sticks[0].size_mb != 16384 || parsed.memory_sticks[0].memory_type != "DDR4" || parsed.memory_sticks[0].speed_mts != 3200) return EXIT_FAILURE;
    std::cout << "All smbios tests passed.\n";
    return EXIT_SUCCESS;
}
