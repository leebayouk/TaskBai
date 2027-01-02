#include "app.hpp"
#include "metrics.hpp"
#include "ui_widgets.hpp"
#include "imgui.h"

#include <algorithm>
#include <cstdio>

namespace taskbai {

void Application::DrawHardwareTab(const SystemSnapshot* snap) {
    if (!hardware_loaded_) {
        hardware_profile_ = CollectHardwareProfile();
        hardware_loaded_ = true;
    }

    const bool light = (theme_mode_ == ThemeMode::Light);
    const ImVec4 accent = AccentImVec4(theme_mode_);
    const ImVec4 pill_bg(accent.x, accent.y, accent.z, light ? 0.13f : 0.20f);

    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Live user-mode hardware specification");
    const float btn_w = 96.0f;
    ImGui::SameLine();
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - btn_w);
    if (ImGui::Button("Refresh", ImVec2(btn_w, 26.0f))) hardware_profile_ = CollectHardwareProfile();
    ImGui::Spacing();

    constexpr ImGuiChildFlags card_flags =
        ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding;
    constexpr ImGuiWindowFlags no_scroll =
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;

    auto draw_card_header = [&](const char* title, const char* badge_text) {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(p.x, p.y + 2.0f),
            ImVec2(p.x + 3.0f, p.y + ImGui::GetTextLineHeight() - 1.0f),
            ImGui::GetColorU32(accent), 2.0f
        );
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 10.0f);
        if (font_bold_ != nullptr) ImGui::PushFont(font_bold_);
        ImGui::TextUnformatted(title);
        if (font_bold_ != nullptr) ImGui::PopFont();
        if (badge_text != nullptr && badge_text[0] != '\0') {
            ImGui::SameLine();
            const float bw = ImGui::CalcTextSize(badge_text).x + 14.0f;
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - bw);
            DrawStatusPill(badge_text, pill_bg, accent);
        }
        ImGui::Separator();
    };

    const float half_w = (ImGui::GetContentRegionAvail().x - 10.0f) * 0.5f;
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(6.0f, 3.0f));

    ImGui::BeginChild("##HwCpuCard", ImVec2(half_w, 0.0f), card_flags, no_scroll);
    {
        const auto& cpu = hardware_profile_.cpu;
        char cpu_badge[40]{};
        std::snprintf(cpu_badge, sizeof(cpu_badge), "%uC / %uT", cpu.physical_cores, cpu.logical_threads);
        draw_card_header("Processor", cpu_badge);

        if (ImGui::BeginTable("##CpuKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
            const uint32_t cur_mhz = (snap != nullptr && snap->cpu_current_mhz > 0) ? snap->cpu_current_mhz : cpu.current_clock_mhz;
            DrawKeyValueRow("Model", cpu.brand.empty() ? "Unknown" : cpu.brand);
            DrawKeyValueRow("Clock Speed", "Base " + std::to_string(cpu.max_clock_mhz) + " MHz   |   Current " + std::to_string(cur_mhz) + " MHz");

            const int32_t cpu_temp = (snap != nullptr) ? snap->cpu_temp_c : -1;
            if (cpu_temp >= 0) {
                std::string temp_str = std::to_string(cpu_temp) + " C";
                if (snap != nullptr && snap->cpu_tjmax_c > 0) temp_str += "  (TjMax " + std::to_string(snap->cpu_tjmax_c) + " C)";
                if (snap != nullptr && !snap->cpu_temp_source.empty()) temp_str += "  [" + snap->cpu_temp_source + "]";
                DrawKeyValueRow("Temperature", temp_str);
            }
            DrawKeyValueRow("Cache", "L1 " + std::to_string(cpu.l1_cache_kb) + " KB   |   L2 " + std::to_string(cpu.l2_cache_kb) + " KB   |   L3 " + std::to_string(cpu.l3_cache_kb) + " KB");
            DrawKeyValueRow("Features", cpu.instruction_sets.empty() ? "Standard x64" : cpu.instruction_sets);
            ImGui::EndTable();
        }

        if (snap != nullptr && !snap->cpu_core_temps_c.empty()) {
            ImGui::Spacing();
            const size_t shown = std::min<size_t>(snap->cpu_core_temps_c.size(), 8);
            for (size_t i = 0; i < shown; ++i) {
                char ct[24]{};
                std::snprintf(ct, sizeof(ct), "C%zu: %dC", i, snap->cpu_core_temps_c[i]);
                DrawStatusPill(ct, pill_bg, accent);
                if (i + 1 < shown) ImGui::SameLine(0.0f, 4.0f);
            }
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    ImGui::BeginChild("##HwGpuCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        const char* vendor_badge = "GPU";
        if (!hardware_profile_.gpus.empty()) {
            const uint32_t vid = hardware_profile_.gpus[0].vendor_id;
            if (vid == 0x1002) vendor_badge = "AMD Radeon";
            else if (vid == 0x10DE) vendor_badge = "NVIDIA";
            else if (vid == 0x8086) vendor_badge = "Intel";
        }
        draw_card_header("Graphics", vendor_badge);

        if (hardware_profile_.gpus.empty()) {
            ImGui::TextDisabled("No hardware GPU adapter enumerated.");
        } else if (ImGui::BeginTable("##GpuKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
            const auto& g = hardware_profile_.gpus[0];
            char pci[64]{};
            std::snprintf(pci, sizeof(pci), "VEN_%04X & DEV_%04X (Rev %02X)", g.vendor_id, g.device_id, g.revision);
            DrawKeyValueRow("Adapter", g.name);
            DrawKeyValueRow("Driver", g.driver_version);
            DrawKeyValueRow("VRAM", "Dedicated " + FormatBytes(g.dedicated_vram_bytes) + "   |   Shared " + FormatBytes(g.shared_vram_bytes));
            DrawKeyValueRow("PCI ID", pci);
            if (snap != nullptr && snap->gpu.available && snap->gpu.has_sensors) {
                const std::string sens = FormatGpuSensorLine(snap->gpu);
                if (!sens.empty()) DrawKeyValueRow("Live Sensors", sens);
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    const auto& sb = hardware_profile_.smbios;
    ImGui::BeginChild("##HwBoardCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        draw_card_header("Motherboard & BIOS", sb.bios_version.empty() ? nullptr : sb.bios_version.c_str());
        if (ImGui::BeginTable("##BoardKv", 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 108.0f);
            ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);
            std::string board = sb.board_manufacturer;
            if (!sb.board_product.empty()) board += (board.empty() ? "" : " ") + sb.board_product;
            if (!sb.board_version.empty()) board += " (" + sb.board_version + ")";
            DrawKeyValueRow("Motherboard", board);
            DrawKeyValueRow("BIOS", (sb.bios_vendor.empty() ? "Unknown" : sb.bios_vendor) +
                            "   |   Version " + (sb.bios_version.empty() ? "Unknown" : sb.bios_version) +
                            "   |   Date " + (sb.bios_release_date.empty() ? "Unknown" : sb.bios_release_date));
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();

    ImGui::BeginChild("##HwRamCard", ImVec2(half_w, 0.0f), card_flags, no_scroll);
    {
        char slot_badge[32]{};
        std::snprintf(slot_badge, sizeof(slot_badge), "%u / %u Slots", sb.populated_memory_slots, sb.total_memory_slots);
        draw_card_header("Memory Modules", slot_badge);

        if (sb.memory_sticks.empty()) {
            ImGui::TextDisabled("No SMBIOS memory device records exposed.");
        } else if (ImGui::BeginTable("##RamSticks", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Slot", ImGuiTableColumnFlags_WidthFixed, 72.0f);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 52.0f);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 70.0f);
            ImGui::TableSetupColumn("Speed / Module", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableHeadersRow();
            for (const auto& st : sb.memory_sticks) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextUnformatted(st.locator.empty() ? "DIMM" : st.locator.c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(accent, "%s", st.memory_type.c_str());
                ImGui::TableNextColumn();
                char sz_buf[32]{};
                std::snprintf(sz_buf, sizeof(sz_buf), "%llu MB", static_cast<unsigned long long>(st.size_mb));
                RightAlignedText(sz_buf);
                ImGui::TableNextColumn();
                ImGui::Text("%u MT/s  %s %s", st.speed_mts, st.manufacturer.c_str(), st.part_number.c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    ImGui::BeginChild("##HwDiskCard", ImVec2(0.0f, 0.0f), card_flags, no_scroll);
    {
        char drv_badge[32]{};
        std::snprintf(drv_badge, sizeof(drv_badge), "%zu Drive%s", hardware_profile_.drives.size(), hardware_profile_.drives.size() == 1 ? "" : "s");
        draw_card_header("Storage Drives", drv_badge);

        if (hardware_profile_.drives.empty()) {
            ImGui::TextDisabled("No physical drives enumerated.");
        } else if (ImGui::BeginTable("##DrivesTable", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("Model", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Bus", ImGuiTableColumnFlags_WidthFixed, 50.0f);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 44.0f);
            ImGui::TableSetupColumn("Capacity", ImGuiTableColumnFlags_WidthFixed, 82.0f);
            ImGui::TableHeadersRow();
            for (const auto& d : hardware_profile_.drives) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::Text("#%u  %s", d.index, d.model.c_str());
                ImGui::TableNextColumn(); ImGui::TextColored(accent, "%s", d.bus_type.c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(d.media_type.c_str());
                ImGui::TableNextColumn(); RightAlignedText(FormatBytes(d.capacity_bytes).c_str());
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();

    ImGui::PopStyleVar();
}

}  // namespace taskbai
