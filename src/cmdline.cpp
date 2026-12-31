#include "cmdline.hpp"
#include <cwctype>
// ephs-tb-10
namespace taskbai {
namespace {
std::wstring ToLowerAscii(std::wstring_view input) {
    std::wstring out;
    out.reserve(input.size());
    for (wchar_t ch : input) {
        out.push_back((ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch);
    }
    return out;
}
std::wstring ExtractFileName(std::wstring_view path) {
    const size_t pos = path.find_last_of(L"\\/");
    return pos == std::wstring_view::npos ? std::wstring(path) : std::wstring(path.substr(pos + 1));
}
}  // namespace

std::vector<std::wstring> TokenizeCommandLine(std::wstring_view cmdline) {
    std::vector<std::wstring> tokens;
    std::wstring current;
    bool in_quotes = false;
    bool token_started = false;
    for (wchar_t ch : cmdline) {
        if (ch == L'"') { in_quotes = !in_quotes; token_started = true; continue; }
        if (!in_quotes && std::iswspace(static_cast<wint_t>(ch))) {
            if (token_started) { tokens.push_back(std::move(current)); current.clear(); token_started = false; }
            continue;
        }
        current.push_back(ch);
        token_started = true;
    }
    if (token_started) tokens.push_back(std::move(current));
    return tokens;
}

bool IsTaskMgrExecutableToken(std::wstring_view token) {
    if (token.empty()) return false;
    const std::wstring name = ToLowerAscii(ExtractFileName(token));
    return name == L"taskmgr.exe" || name == L"taskmgr";
}

LaunchOptions ParseLaunchArgs(const std::vector<std::wstring>& args) {
    LaunchOptions opts{};
    for (const std::wstring& arg : args) {
        if (arg.empty()) continue;
        if (IsTaskMgrExecutableToken(arg)) {
            opts.launched_via_ifeo = true;
            opts.ignored_ifeo_args.push_back(arg);
            continue;
        }
        const std::wstring lower = ToLowerAscii(arg);
        if (lower == L"--minimized" || lower == L"-m") {
            opts.start_minimized = true;
            continue;
        }
        if (opts.launched_via_ifeo && arg[0] == L'/') {
            opts.ignored_ifeo_args.push_back(arg);
        }
    }
    return opts;
}
}  // namespace taskbai
