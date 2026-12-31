#include "updater_utils.hpp"

#include <algorithm>
#include <cctype>

namespace taskbai {

namespace {

std::string UnescapeJsonString(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size()) {
            const char next = raw[++i];
            switch (next) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  break;
                case 't':  out.push_back(' '); break;
                default:   out.push_back(next); break;
            }
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

bool ExtractJsonStringField(std::string_view json, std::string_view key, size_t start_pos, std::string& out_val, size_t& out_end) {
    const std::string needle = "\"" + std::string(key) + "\"";
    size_t pos = json.find(needle, start_pos);
    if (pos == std::string_view::npos) return false;
    pos += needle.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t' || json[pos] == '\r' || json[pos] == '\n' || json[pos] == ':')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    const size_t val_start = pos;
    while (pos < json.size()) {
        if (json[pos] == '\\') {
            pos += 2;
            continue;
        }
        if (json[pos] == '"') {
            out_val = UnescapeJsonString(json.substr(val_start, pos - val_start));
            out_end = pos + 1;
            return true;
        }
        ++pos;
    }
    return false;
}

char ToLowerAscii(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool EndsWithIgnoreCase(std::string_view str, std::string_view suffix) {
    if (suffix.size() > str.size()) return false;
    const size_t off = str.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (ToLowerAscii(str[off + i]) != ToLowerAscii(suffix[i])) return false;
    }
    return true;
}

}  // namespace

SemVer ParseSemVer(std::string_view text) {
    SemVer v{};
    size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    if (i < text.size() && (text[i] == 'v' || text[i] == 'V')) ++i;

    int parts[3] = {0, 0, 0};
    int part_idx = 0;
    bool any_digit = false;

    while (i < text.size() && part_idx < 3) {
        if (std::isdigit(static_cast<unsigned char>(text[i]))) {
            any_digit = true;
            parts[part_idx] = parts[part_idx] * 10 + (text[i] - '0');
            ++i;
        } else if (text[i] == '.') {
            ++part_idx;
            ++i;
        } else {
            break;
        }
    }

    if (!any_digit) return v;
    v.major = parts[0];
    v.minor = parts[1];
    v.patch = parts[2];
    v.valid = true;
    return v;
}

bool IsNewerVersion(std::string_view current_ver, std::string_view latest_ver) {
    const SemVer cur = ParseSemVer(current_ver);
    const SemVer lat = ParseSemVer(latest_ver);
    if (!cur.valid || !lat.valid) return false;
    if (lat.major != cur.major) return lat.major > cur.major;
    if (lat.minor != cur.minor) return lat.minor > cur.minor;
    return lat.patch > cur.patch;
}

ReleaseInfo ParseGithubReleaseJson(std::string_view json) {
    ReleaseInfo info{};
    size_t end = 0;
    if (!ExtractJsonStringField(json, "tag_name", 0, info.tag_name, end)) {
        return info;
    }
    ExtractJsonStringField(json, "html_url", 0, info.html_url, end);

    std::string body;
    if (ExtractJsonStringField(json, "body", 0, body, end)) {
        if (body.size() > 240) {
            body.resize(237);
            body += "...";
        }
        info.notes_summary = std::move(body);
    }

    // Scan all browser_download_url entries for TaskBai-win64.zip and SHA256SUMS.txt
    size_t scan = 0;
    std::string url;
    while (ExtractJsonStringField(json, "browser_download_url", scan, url, scan)) {
        if (EndsWithIgnoreCase(url, "TaskBai-win64.zip")) {
            info.zip_download_url = url;
        } else if (EndsWithIgnoreCase(url, "SHA256SUMS.txt")) {
            info.checksums_download_url = url;
        }
    }

    info.valid = !info.tag_name.empty();
    return info;
}

std::string ParseSha256ForFile(std::string_view sums_content, std::string_view filename) {
    size_t pos = 0;
    while (pos < sums_content.size()) {
        size_t eol = sums_content.find('\n', pos);
        if (eol == std::string_view::npos) eol = sums_content.size();
        std::string_view line = sums_content.substr(pos, eol - pos);
        pos = eol + 1;

        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.remove_suffix(1);
        }
        if (line.size() < 65) continue;

        std::string_view hash = line.substr(0, 64);
        bool hex_ok = true;
        for (char c : hash) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) { hex_ok = false; break; }
        }
        if (!hex_ok) continue;

        std::string_view rest = line.substr(64);
        while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t' || rest.front() == '*')) {
            rest.remove_prefix(1);
        }
        if (EndsWithIgnoreCase(rest, filename)) {
            return std::string(hash);
        }
    }
    return {};
}

bool HexEqualIgnoreCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ToLowerAscii(a[i]) != ToLowerAscii(b[i])) return false;
    }
    return true;
}

}  // namespace taskbai
