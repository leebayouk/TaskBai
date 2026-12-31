#include "ifeo_utils.hpp"
#include <cwctype>
namespace taskbai {
namespace {
std::wstring NormalizePathLower(std::wstring_view input) {
    const std::wstring stripped = StripOuterQuotes(input);
    std::wstring out;
    out.reserve(stripped.size());
    for (wchar_t ch : stripped) {
        if (ch == L'/') ch = L'\\';
        else if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
        out.push_back(ch);
    }
    return out;
}
}  // namespace

std::wstring StripOuterQuotes(std::wstring_view input) {
    size_t start = 0;
    size_t end = input.size();
    while (start < end && std::iswspace(static_cast<wint_t>(input[start]))) ++start;
    while (end > start && std::iswspace(static_cast<wint_t>(input[end - 1]))) --end;
    if (end - start >= 2 && input[start] == L'"' && input[end - 1] == L'"') { ++start; --end; }
    return std::wstring(input.substr(start, end - start));
}
std::wstring FormatIfeoDebuggerValue(std::wstring_view exe_path) {
    const std::wstring clean = StripOuterQuotes(exe_path);
    return clean.empty() ? std::wstring{} : (L"\"" + clean + L"\"");
}
bool PathsEqualIgnoreCase(std::wstring_view a, std::wstring_view b) {
    return NormalizePathLower(a) == NormalizePathLower(b);
}
bool IsVolatileInstallLocation(std::wstring_view exe_path) {
    const std::wstring lower = NormalizePathLower(exe_path);
    return lower.find(L"\\downloads\\") != std::wstring::npos ||
           lower.find(L"\\temp\\") != std::wstring::npos ||
           lower.find(L"\\tmp\\") != std::wstring::npos ||
           lower.find(L"\\desktop\\") != std::wstring::npos;
}
}  // namespace taskbai
