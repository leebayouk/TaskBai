#include "theme.hpp"
#include "imgui.h"
#include <windows.h>
namespace taskbai {
namespace {
constexpr const wchar_t* kPrefsSubkey = L"Software\\TaskBai";
constexpr const wchar_t* kThemeValueName = L"ThemeMode";
}  // namespace
const char* ThemeModeName(ThemeMode mode) { return mode == ThemeMode::OledDark ? "OLED Dark" : "Slate"; }
void ApplyImGuiTheme(ThemeMode mode, float out_clear_color[4]) {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f; style.ChildRounding = 6.0f; style.FrameRounding = 5.0f;
    style.PopupRounding = 6.0f; style.TabRounding = 5.0f; style.ScrollbarRounding = 6.0f;
    style.WindowBorderSize = 0.0f; style.FrameBorderSize = 0.0f;
    style.WindowPadding = ImVec2(14.0f, 10.0f); style.ItemSpacing = ImVec2(8.0f, 6.0f); style.CellPadding = ImVec2(6.0f, 4.0f);
    ImVec4* c = style.Colors;
    if (mode == ThemeMode::OledDark) {
        out_clear_color[0] = 0.0f; out_clear_color[1] = 0.0f; out_clear_color[2] = 0.0f; out_clear_color[3] = 1.0f;
        c[ImGuiCol_WindowBg] = ImVec4(0.0f, 0.0f, 0.0f, 1.0f);
        c[ImGuiCol_ChildBg] = ImVec4(0.031f, 0.035f, 0.045f, 1.0f);
        c[ImGuiCol_PopupBg] = ImVec4(0.045f, 0.052f, 0.066f, 0.98f);
        c[ImGuiCol_FrameBg] = ImVec4(0.075f, 0.086f, 0.108f, 1.0f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.115f, 0.134f, 0.168f, 1.0f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.145f, 0.172f, 0.215f, 1.0f);
        c[ImGuiCol_Button] = ImVec4(0.082f, 0.095f, 0.118f, 1.0f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.135f, 0.165f, 0.210f, 1.0f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.170f, 0.220f, 0.285f, 1.0f);
        c[ImGuiCol_Header] = ImVec4(0.095f, 0.210f, 0.265f, 0.90f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.135f, 0.285f, 0.355f, 0.95f);
        c[ImGuiCol_HeaderActive] = ImVec4(0.170f, 0.345f, 0.425f, 1.0f);
        c[ImGuiCol_Tab] = ImVec4(0.055f, 0.064f, 0.080f, 1.0f);
        c[ImGuiCol_TabHovered] = ImVec4(0.125f, 0.260f, 0.320f, 1.0f);
        c[ImGuiCol_TabSelected] = ImVec4(0.100f, 0.220f, 0.275f, 1.0f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0.045f, 0.052f, 0.066f, 1.0f);
        c[ImGuiCol_TableRowBg] = ImVec4(0.012f, 0.014f, 0.018f, 1.0f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(0.032f, 0.037f, 0.047f, 1.0f);
        c[ImGuiCol_PlotLines] = ImVec4(0.22f, 0.84f, 0.91f, 1.0f);
        c[ImGuiCol_PlotHistogram] = ImVec4(0.19f, 0.72f, 0.82f, 1.0f);
        c[ImGuiCol_CheckMark] = ImVec4(0.28f, 0.88f, 0.94f, 1.0f);
        c[ImGuiCol_Text] = ImVec4(0.94f, 0.96f, 0.98f, 1.0f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.56f, 0.64f, 1.0f);
        c[ImGuiCol_Separator] = ImVec4(0.11f, 0.13f, 0.17f, 1.0f);
    } else {
        out_clear_color[0] = 0.055f; out_clear_color[1] = 0.063f; out_clear_color[2] = 0.075f; out_clear_color[3] = 1.0f;
        c[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.063f, 0.075f, 1.0f);
        c[ImGuiCol_ChildBg] = ImVec4(0.082f, 0.094f, 0.116f, 1.0f);
        c[ImGuiCol_PopupBg] = ImVec4(0.094f, 0.108f, 0.134f, 0.98f);
        c[ImGuiCol_FrameBg] = ImVec4(0.125f, 0.145f, 0.180f, 1.0f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.165f, 0.192f, 0.236f, 1.0f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.200f, 0.232f, 0.286f, 1.0f);
        c[ImGuiCol_Button] = ImVec4(0.138f, 0.160f, 0.198f, 1.0f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.196f, 0.232f, 0.292f, 1.0f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.245f, 0.295f, 0.375f, 1.0f);
        c[ImGuiCol_Header] = ImVec4(0.160f, 0.240f, 0.365f, 0.88f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.210f, 0.318f, 0.465f, 0.95f);
        c[ImGuiCol_HeaderActive] = ImVec4(0.245f, 0.370f, 0.535f, 1.0f);
        c[ImGuiCol_Tab] = ImVec4(0.105f, 0.122f, 0.152f, 1.0f);
        c[ImGuiCol_TabHovered] = ImVec4(0.205f, 0.305f, 0.445f, 1.0f);
        c[ImGuiCol_TabSelected] = ImVec4(0.175f, 0.265f, 0.395f, 1.0f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0.100f, 0.118f, 0.148f, 1.0f);
        c[ImGuiCol_TableRowBg] = ImVec4(0.068f, 0.078f, 0.096f, 1.0f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(0.084f, 0.096f, 0.118f, 1.0f);
        c[ImGuiCol_PlotLines] = ImVec4(0.32f, 0.72f, 0.98f, 1.0f);
        c[ImGuiCol_PlotHistogram] = ImVec4(0.28f, 0.65f, 0.92f, 1.0f);
        c[ImGuiCol_CheckMark] = ImVec4(0.38f, 0.78f, 0.98f, 1.0f);
        c[ImGuiCol_Text] = ImVec4(0.92f, 0.94f, 0.97f, 1.0f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.56f, 0.62f, 0.70f, 1.0f);
        c[ImGuiCol_Separator] = ImVec4(0.17f, 0.20f, 0.25f, 1.0f);
    }
}
ThemeMode LoadSavedThemeMode() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kPrefsSubkey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return ThemeMode::OledDark;
    DWORD value = 0, type = 0, size = sizeof(value);
    const LONG res = RegQueryValueExW(key, kThemeValueName, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size);
    RegCloseKey(key);
    return (res == ERROR_SUCCESS && type == REG_DWORD && value == static_cast<DWORD>(ThemeMode::Slate)) ? ThemeMode::Slate : ThemeMode::OledDark;
}
void SaveThemeMode(ThemeMode mode) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kPrefsSubkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    const DWORD value = static_cast<DWORD>(mode);
    RegSetValueExW(key, kThemeValueName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}
}  // namespace taskbai
