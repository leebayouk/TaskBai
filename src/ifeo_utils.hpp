#pragma once
#include <string>
#include <string_view>
namespace taskbai {
std::wstring StripOuterQuotes(std::wstring_view input);
std::wstring FormatIfeoDebuggerValue(std::wstring_view exe_path);
bool PathsEqualIgnoreCase(std::wstring_view a, std::wstring_view b);
bool IsVolatileInstallLocation(std::wstring_view exe_path);
}  // namespace taskbai
