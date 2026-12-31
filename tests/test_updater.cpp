#include "updater_utils.hpp"

#include <cstdlib>
#include <iostream>

int main() {
    if (!taskbai::IsNewerVersion("1.0.1", "v1.1.0")) return EXIT_FAILURE;
    if (taskbai::IsNewerVersion("1.1.0", "v1.1.0")) return EXIT_FAILURE;
    if (taskbai::IsNewerVersion("1.2.0", "v1.1.9")) return EXIT_FAILURE;

    const char* sample_json = R"({
        "tag_name": "v1.2.0",
        "html_url": "https://github.com/leebayouk/TaskBai/releases/tag/v1.2.0",
        "body": "Added auto-updater and light theme.",
        "assets": [
            {"browser_download_url": "https://github.com/leebayouk/TaskBai/releases/download/v1.2.0/TaskBai-win64.zip"},
            {"browser_download_url": "https://github.com/leebayouk/TaskBai/releases/download/v1.2.0/SHA256SUMS.txt"}
        ]
    })";

    const auto rel = taskbai::ParseGithubReleaseJson(sample_json);
    if (!rel.valid || rel.tag_name != "v1.2.0") return EXIT_FAILURE;
    if (rel.zip_download_url.find("TaskBai-win64.zip") == std::string::npos) return EXIT_FAILURE;
    if (rel.checksums_download_url.find("SHA256SUMS.txt") == std::string::npos) return EXIT_FAILURE;

    const std::string sums = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef  TaskBai-win64.zip\n";
    const std::string parsed_hash = taskbai::ParseSha256ForFile(sums, "TaskBai-win64.zip");
    if (!taskbai::HexEqualIgnoreCase(parsed_hash, "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF")) {
        return EXIT_FAILURE;
    }

    std::cout << "All updater tests passed.\n";
    return EXIT_SUCCESS;
}
