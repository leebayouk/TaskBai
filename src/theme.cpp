#include "theme.hpp"
#include "imgui.h"
#include <windows.h>

namespace taskbai {
namespace {
constexpr const wchar_t* kPrefsSubkey = L"Software\\TaskBai";
constexpr const wchar_t* kThemeValueName = L"ThemeMode";
}  // namespace

const char* ThemeModeName(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::OledDark: return "OLED Dark";
        case ThemeMode::Slate:    return "Slate Dark";
        case ThemeMode::Light:    return "Soft Light";
        default:                  return "Soft Light";
    }
}

const char* ThemeModeShortLabel(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::OledDark: return "OLED";
        case ThemeMode::Slate:    return "Slate";
        case ThemeMode::Light:    return "Light";
        default:                  return "Light";
    }
}

const char* AccentPresetName(uint32_t preset) {
    switch (preset) {
        case 0: return "Cyan";
        case 1: return "Blue";
        case 2: return "Emerald";
        case 3: return "Amber";
        case 4: return "Rose";
        case 5: return "Violet";
        default: return "Cyan";
    }
}

bool IsDarkTheme(ThemeMode mode) {
    return mode != ThemeMode::Light;
}

ThemeMode NextThemeMode(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::Light:    return ThemeMode::Slate;
        case ThemeMode::Slate:    return ThemeMode::OledDark;
        case ThemeMode::OledDark: return ThemeMode::Light;
        default:                  return ThemeMode::Light;
    }
}

void GetAccentRgba(ThemeMode mode, uint32_t accent_preset, float out_rgba[4]) {
    const bool light = (mode == ThemeMode::Light);
    switch (accent_preset) {
        case 1:  // Blue
            out_rgba[0] = light ? 0.04f : 0.36f; out_rgba[1] = light ? 0.34f : 0.68f; out_rgba[2] = light ? 0.72f : 0.98f; break;
        case 2:  // Emerald
            out_rgba[0] = light ? 0.04f : 0.24f; out_rgba[1] = light ? 0.46f : 0.84f; out_rgba[2] = light ? 0.26f : 0.56f; break;
        case 3:  // Amber
            out_rgba[0] = light ? 0.66f : 0.95f; out_rgba[1] = light ? 0.40f : 0.72f; out_rgba[2] = light ? 0.04f : 0.22f; break;
        case 4:  // Rose
            out_rgba[0] = light ? 0.70f : 0.94f; out_rgba[1] = light ? 0.16f : 0.42f; out_rgba[2] = light ? 0.34f : 0.58f; break;
        case 5:  // Violet
            out_rgba[0] = light ? 0.40f : 0.68f; out_rgba[1] = light ? 0.22f : 0.52f; out_rgba[2] = light ? 0.72f : 0.98f; break;
        case 0:
        default: // Cyan
            out_rgba[0] = light ? 0.03f : 0.26f; out_rgba[1] = light ? 0.42f : 0.84f; out_rgba[2] = light ? 0.56f : 0.92f; break;
    }
    out_rgba[3] = 1.0f;
}

void ApplyImGuiTheme(ThemeMode mode, uint32_t accent_preset, float out_clear_color[4]) {
    if (mode == ThemeMode::Light) {
        ImGui::StyleColorsLight();
    } else {
        ImGui::StyleColorsDark();
    }

    float ac[4]{};
    GetAccentRgba(mode, accent_preset, ac);

    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 8.0f;
    style.FrameRounding = 6.0f;
    style.PopupRounding = 8.0f;
    style.TabRounding = 6.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 6.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.PopupBorderSize = 1.0f;
    style.ScrollbarSize = 10.0f;
    style.WindowPadding = ImVec2(14.0f, 12.0f);
    style.FramePadding = ImVec2(10.0f, 5.0f);
    style.ItemSpacing = ImVec2(9.0f, 7.0f);
    style.CellPadding = ImVec2(9.0f, 5.0f);

    ImVec4* c = style.Colors;
    if (mode == ThemeMode::Light) {
        out_clear_color[0] = 0.804f; out_clear_color[1] = 0.827f; out_clear_color[2] = 0.863f; out_clear_color[3] = 1.000f;
        c[ImGuiCol_WindowBg] = ImVec4(0.804f, 0.827f, 0.863f, 1.00f);
        c[ImGuiCol_ChildBg] = ImVec4(0.858f, 0.878f, 0.908f, 1.00f);
        c[ImGuiCol_Border] = ImVec4(0.675f, 0.710f, 0.765f, 1.00f);
        c[ImGuiCol_PopupBg] = ImVec4(0.885f, 0.902f, 0.928f, 0.99f);
        c[ImGuiCol_FrameBg] = ImVec4(0.755f, 0.785f, 0.830f, 1.00f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.715f, 0.750f, 0.802f, 1.00f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.675f, 0.718f, 0.780f, 1.00f);
        c[ImGuiCol_Button] = ImVec4(0.745f, 0.775f, 0.820f, 1.00f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.680f, 0.722f, 0.782f, 1.00f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.615f, 0.670f, 0.745f, 1.00f);
        c[ImGuiCol_Header] = ImVec4(ac[0], ac[1], ac[2], 0.28f);
        c[ImGuiCol_HeaderHovered] = ImVec4(ac[0], ac[1], ac[2], 0.20f);
        c[ImGuiCol_HeaderActive] = ImVec4(ac[0], ac[1], ac[2], 0.36f);
        c[ImGuiCol_Tab] = ImVec4(0.760f, 0.788f, 0.830f, 1.00f);
        c[ImGuiCol_TabHovered] = ImVec4(ac[0], ac[1], ac[2], 0.26f);
        c[ImGuiCol_TabSelected] = ImVec4(ac[0], ac[1], ac[2], 0.30f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0.770f, 0.798f, 0.840f, 1.00f);
        c[ImGuiCol_TableBorderLight] = ImVec4(0.715f, 0.748f, 0.795f, 0.95f);
        c[ImGuiCol_TableRowBg] = ImVec4(0.862f, 0.880f, 0.908f, 1.00f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(0.832f, 0.852f, 0.884f, 1.00f);
        c[ImGuiCol_PlotLines] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_PlotHistogram] = ImVec4(ac[0], ac[1], ac[2], 0.88f);
        c[ImGuiCol_CheckMark] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_SliderGrab] = ImVec4(ac[0], ac[1], ac[2], 0.85f);
        c[ImGuiCol_SliderGrabActive] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_Text] = ImVec4(0.085f, 0.105f, 0.135f, 1.00f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.240f, 0.280f, 0.340f, 1.00f);
        c[ImGuiCol_Separator] = ImVec4(0.690f, 0.725f, 0.775f, 1.00f);
    } else if (mode == ThemeMode::OledDark) {
        out_clear_color[0] = 0.000f; out_clear_color[1] = 0.000f; out_clear_color[2] = 0.000f; out_clear_color[3] = 1.000f;
        c[ImGuiCol_WindowBg] = ImVec4(0.000f, 0.000f, 0.000f, 1.00f);
        c[ImGuiCol_ChildBg] = ImVec4(0.032f, 0.036f, 0.046f, 1.00f);
        c[ImGuiCol_Border] = ImVec4(0.115f, 0.135f, 0.172f, 0.75f);
        c[ImGuiCol_PopupBg] = ImVec4(0.045f, 0.052f, 0.068f, 0.98f);
        c[ImGuiCol_FrameBg] = ImVec4(0.072f, 0.084f, 0.106f, 1.00f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.110f, 0.130f, 0.165f, 1.00f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.145f, 0.175f, 0.220f, 1.00f);
        c[ImGuiCol_Button] = ImVec4(0.082f, 0.096f, 0.122f, 1.00f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.135f, 0.168f, 0.215f, 1.00f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.170f, 0.225f, 0.290f, 1.00f);
        c[ImGuiCol_Header] = ImVec4(ac[0] * 0.42f, ac[1] * 0.42f, ac[2] * 0.42f, 0.85f);
        c[ImGuiCol_HeaderHovered] = ImVec4(ac[0] * 0.52f, ac[1] * 0.52f, ac[2] * 0.52f, 0.92f);
        c[ImGuiCol_HeaderActive] = ImVec4(ac[0] * 0.62f, ac[1] * 0.62f, ac[2] * 0.62f, 1.00f);
        c[ImGuiCol_Tab] = ImVec4(0.055f, 0.064f, 0.082f, 1.00f);
        c[ImGuiCol_TabHovered] = ImVec4(ac[0] * 0.45f, ac[1] * 0.45f, ac[2] * 0.45f, 1.00f);
        c[ImGuiCol_TabSelected] = ImVec4(ac[0] * 0.36f, ac[1] * 0.36f, ac[2] * 0.36f, 1.00f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0.048f, 0.056f, 0.072f, 1.00f);
        c[ImGuiCol_TableBorderLight] = ImVec4(0.100f, 0.118f, 0.150f, 0.55f);
        c[ImGuiCol_TableRowBg] = ImVec4(0.014f, 0.016f, 0.022f, 1.00f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(0.030f, 0.035f, 0.045f, 1.00f);
        c[ImGuiCol_PlotLines] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_PlotHistogram] = ImVec4(ac[0] * 0.85f, ac[1] * 0.85f, ac[2] * 0.85f, 1.00f);
        c[ImGuiCol_CheckMark] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_SliderGrab] = ImVec4(ac[0] * 0.85f, ac[1] * 0.85f, ac[2] * 0.85f, 1.00f);
        c[ImGuiCol_SliderGrabActive] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_Text] = ImVec4(0.94f, 0.96f, 0.98f, 1.00f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.54f, 0.60f, 0.68f, 1.00f);
        c[ImGuiCol_Separator] = ImVec4(0.11f, 0.13f, 0.17f, 0.85f);
    } else {
        out_clear_color[0] = 0.055f; out_clear_color[1] = 0.063f; out_clear_color[2] = 0.076f; out_clear_color[3] = 1.000f;
        c[ImGuiCol_WindowBg] = ImVec4(0.055f, 0.063f, 0.076f, 1.00f);
        c[ImGuiCol_ChildBg] = ImVec4(0.082f, 0.094f, 0.116f, 1.00f);
        c[ImGuiCol_Border] = ImVec4(0.165f, 0.192f, 0.240f, 0.75f);
        c[ImGuiCol_PopupBg] = ImVec4(0.094f, 0.108f, 0.136f, 0.98f);
        c[ImGuiCol_FrameBg] = ImVec4(0.122f, 0.142f, 0.178f, 1.00f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.165f, 0.192f, 0.238f, 1.00f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.200f, 0.234f, 0.288f, 1.00f);
        c[ImGuiCol_Button] = ImVec4(0.135f, 0.158f, 0.196f, 1.00f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.194f, 0.230f, 0.290f, 1.00f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.242f, 0.292f, 0.372f, 1.00f);
        c[ImGuiCol_Header] = ImVec4(ac[0] * 0.45f, ac[1] * 0.45f, ac[2] * 0.45f, 0.85f);
        c[ImGuiCol_HeaderHovered] = ImVec4(ac[0] * 0.56f, ac[1] * 0.56f, ac[2] * 0.56f, 0.92f);
        c[ImGuiCol_HeaderActive] = ImVec4(ac[0] * 0.66f, ac[1] * 0.66f, ac[2] * 0.66f, 1.00f);
        c[ImGuiCol_Tab] = ImVec4(0.105f, 0.122f, 0.152f, 1.00f);
        c[ImGuiCol_TabHovered] = ImVec4(ac[0] * 0.48f, ac[1] * 0.48f, ac[2] * 0.48f, 1.00f);
        c[ImGuiCol_TabSelected] = ImVec4(ac[0] * 0.40f, ac[1] * 0.40f, ac[2] * 0.40f, 1.00f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0.102f, 0.120f, 0.150f, 1.00f);
        c[ImGuiCol_TableBorderLight] = ImVec4(0.160f, 0.188f, 0.235f, 0.55f);
        c[ImGuiCol_TableRowBg] = ImVec4(0.068f, 0.078f, 0.098f, 1.00f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(0.084f, 0.096f, 0.120f, 1.00f);
        c[ImGuiCol_PlotLines] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_PlotHistogram] = ImVec4(ac[0] * 0.85f, ac[1] * 0.85f, ac[2] * 0.85f, 1.00f);
        c[ImGuiCol_CheckMark] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_SliderGrab] = ImVec4(ac[0] * 0.85f, ac[1] * 0.85f, ac[2] * 0.85f, 1.00f);
        c[ImGuiCol_SliderGrabActive] = ImVec4(ac[0], ac[1], ac[2], 1.00f);
        c[ImGuiCol_Text] = ImVec4(0.92f, 0.94f, 0.97f, 1.00f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.58f, 0.64f, 0.72f, 1.00f);
        c[ImGuiCol_Separator] = ImVec4(0.17f, 0.20f, 0.25f, 0.85f);
    }
}

ThemeMode LoadSavedThemeMode() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kPrefsSubkey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return ThemeMode::OledDark;
    }
    DWORD value = 0, type = 0, size = sizeof(value);
    const LONG res = RegQueryValueExW(key, kThemeValueName, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size);
    RegCloseKey(key);
    if (res == ERROR_SUCCESS && type == REG_DWORD) {
        if (value == static_cast<DWORD>(ThemeMode::Slate)) return ThemeMode::Slate;
        if (value == static_cast<DWORD>(ThemeMode::Light)) return ThemeMode::Light;
    }
    return ThemeMode::OledDark;
}

void SaveThemeMode(ThemeMode mode) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kPrefsSubkey, 0, nullptr, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    const DWORD value = static_cast<DWORD>(mode);
    RegSetValueExW(key, kThemeValueName, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
    RegCloseKey(key);
}
}  // namespace taskbai
