#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace taskbai {
struct SmbiosMemoryStick {
    std::string locator;
    std::string manufacturer;
    std::string part_number;
    std::string memory_type;
    uint64_t size_mb = 0;
    uint32_t speed_mts = 0;
};
struct SmbiosData {
    std::string bios_vendor;
    std::string bios_version;
    std::string bios_release_date;
    std::string board_manufacturer;
    std::string board_product;
    std::string board_version;
    uint32_t total_memory_slots = 0;
    uint32_t populated_memory_slots = 0;
    std::vector<SmbiosMemoryStick> memory_sticks;
};
SmbiosData ParseRawSmbiosTable(const uint8_t* data, size_t size);
}  // namespace taskbai
