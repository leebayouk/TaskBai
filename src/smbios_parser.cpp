#include "smbios_parser.hpp"
#include <cctype>
namespace taskbai {
namespace {
uint16_t ReadU16(const uint8_t* ptr) { return static_cast<uint16_t>(ptr[0]) | (static_cast<uint16_t>(ptr[1]) << 8); }
uint32_t ReadU32(const uint8_t* ptr) {
    return static_cast<uint32_t>(ptr[0]) | (static_cast<uint32_t>(ptr[1]) << 8) |
           (static_cast<uint32_t>(ptr[2]) << 16) | (static_cast<uint32_t>(ptr[3]) << 24);
}
std::string TrimAscii(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}
std::string GetSmbiosString(const std::vector<std::string>& strings, uint8_t index) {
    return (index == 0 || index > strings.size()) ? std::string{} : TrimAscii(strings[index - 1]);
}
const char* SmbiosMemoryTypeName(uint8_t code) {
    switch (code) {
        case 0x12: return "DDR";
        case 0x13: return "DDR2";
        case 0x18: return "DDR3";
        case 0x1A: return "DDR4";
        case 0x1B: return "LPDDR";
        case 0x1C: return "LPDDR2";
        case 0x1D: return "LPDDR3";
        case 0x1E: return "LPDDR4";
        case 0x22: return "DDR5";
        case 0x23: return "LPDDR5";
        default:   return "RAM";
    }
}
}  // namespace

SmbiosData ParseRawSmbiosTable(const uint8_t* data, size_t size) {
    SmbiosData out{};
    if (data == nullptr || size < 4) return out;

    size_t pos = 0;
    while (pos + 4 <= size) {
        const uint8_t type = data[pos];
        const uint8_t len = data[pos + 1];
        if (len < 4 || pos + len > size) break;

        const uint8_t* struct_ptr = data + pos;
        size_t str_pos = pos + len;
        std::vector<std::string> strings;
        while (str_pos < size) {
            if (data[str_pos] == 0) {
                ++str_pos;
                if (strings.empty() && str_pos < size && data[str_pos] == 0) ++str_pos;
                break;
            }
            const size_t start = str_pos;
            while (str_pos < size && data[str_pos] != 0) ++str_pos;
            strings.emplace_back(reinterpret_cast<const char*>(data + start), str_pos - start);
            if (str_pos < size) ++str_pos;
            if (str_pos < size && data[str_pos] == 0) { ++str_pos; break; }
        }

        if (type == 0 && len >= 0x09) {
            out.bios_vendor = GetSmbiosString(strings, struct_ptr[0x04]);
            out.bios_version = GetSmbiosString(strings, struct_ptr[0x05]);
            out.bios_release_date = GetSmbiosString(strings, struct_ptr[0x08]);
        } else if (type == 2 && len >= 0x07) {
            out.board_manufacturer = GetSmbiosString(strings, struct_ptr[0x04]);
            out.board_product = GetSmbiosString(strings, struct_ptr[0x05]);
            out.board_version = GetSmbiosString(strings, struct_ptr[0x06]);
        } else if (type == 17 && len >= 0x15) {
            ++out.total_memory_slots;
            const uint16_t raw_size = ReadU16(struct_ptr + 0x0C);
            uint64_t size_mb = 0;
            if (raw_size == 0x7FFF && len >= 0x20) {
                size_mb = static_cast<uint64_t>(ReadU32(struct_ptr + 0x1C) & 0x7FFFFFFFu);
            } else if (raw_size != 0 && raw_size != 0xFFFF) {
                size_mb = (raw_size & 0x8000u) ? (static_cast<uint64_t>(raw_size & 0x7FFFu) / 1024u) : static_cast<uint64_t>(raw_size);
            }
            if (size_mb > 0) {
                ++out.populated_memory_slots;
                SmbiosMemoryStick stick{};
                stick.size_mb = size_mb;
                stick.locator = GetSmbiosString(strings, struct_ptr[0x10]);
                stick.memory_type = SmbiosMemoryTypeName(struct_ptr[0x12]);
                uint32_t speed = (len >= 0x22) ? ReadU16(struct_ptr + 0x20) : 0;
                if (speed == 0 && len >= 0x17) speed = ReadU16(struct_ptr + 0x15);
                stick.speed_mts = speed;
                if (len >= 0x18) stick.manufacturer = GetSmbiosString(strings, struct_ptr[0x17]);
                if (len >= 0x1B) stick.part_number = GetSmbiosString(strings, struct_ptr[0x1A]);
                out.memory_sticks.push_back(std::move(stick));
            }
        } else if (type == 127) {
            break;
        }
        if (str_pos <= pos) break;
        pos = str_pos;
    }
    return out;
}
}  // namespace taskbai
