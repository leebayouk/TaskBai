#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace taskbai {

struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    bool valid = false;
};

struct ReleaseInfo {
    bool valid = false;
    std::string tag_name;
    std::string html_url;
    std::string zip_download_url;
    std::string checksums_download_url;
    std::string notes_summary;
};

SemVer ParseSemVer(std::string_view text);
bool IsNewerVersion(std::string_view current_ver, std::string_view latest_ver);
ReleaseInfo ParseGithubReleaseJson(std::string_view json);
std::string ParseSha256ForFile(std::string_view sums_content, std::string_view filename);
bool HexEqualIgnoreCase(std::string_view a, std::string_view b);

}  // namespace taskbai
