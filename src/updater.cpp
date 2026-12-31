#include "updater.hpp"

#include "version.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <functional>
#include <vector>

namespace taskbai {

namespace {

constexpr const wchar_t* kLatestReleaseUrl =
    L"https://api.github.com/repos/leebayouk/TaskBai/releases/latest";

struct ScopedWinHttp {
    HINTERNET h = nullptr;
    ~ScopedWinHttp() { if (h != nullptr) WinHttpCloseHandle(h); }
    explicit operator bool() const noexcept { return h != nullptr; }
};

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

bool HttpGetToBuffer(
    const std::wstring& url,
    std::vector<uint8_t>& out_data,
    std::string& out_error,
    size_t max_bytes = 64 * 1024 * 1024,
    const std::function<void(size_t received, size_t total)>& on_progress = nullptr
) {
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host));
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path));

    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &uc)) {
        out_error = "Invalid release URL.";
        return false;
    }

    ScopedWinHttp session{WinHttpOpen(L"TaskBai-Updater/1.3", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)};
    if (!session) {
        out_error = "Failed to initialize WinHTTP session.";
        return false;
    }

    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(session.h, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
    WinHttpSetTimeouts(session.h, 8000, 8000, 15000, 30000);

    ScopedWinHttp connect{WinHttpConnect(session.h, host, uc.nPort, 0)};
    if (!connect) {
        out_error = "Failed to connect to GitHub.";
        return false;
    }

    const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    ScopedWinHttp req{WinHttpOpenRequest(connect.h, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags)};
    if (!req) {
        out_error = "Failed to open HTTP request.";
        return false;
    }

    WinHttpAddRequestHeaders(req.h, L"Accept: application/vnd.github+json\r\n", static_cast<DWORD>(-1), WINHTTP_ADDREQ_FLAG_ADD);

    if (!WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(req.h, nullptr)) {
        out_error = "Network error while contacting GitHub.";
        return false;
    }

    DWORD status_code = 0;
    DWORD status_size = sizeof(status_code);
    if (!WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status_code, &status_size, WINHTTP_NO_HEADER_INDEX) ||
        status_code < 200 || status_code >= 300) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "GitHub returned HTTP %lu.", static_cast<unsigned long>(status_code));
        out_error = buf;
        return false;
    }

    size_t content_length = 0;
    wchar_t cl_buf[64]{};
    DWORD cl_bytes = sizeof(cl_buf);
    if (WinHttpQueryHeaders(req.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl_buf, &cl_bytes, WINHTTP_NO_HEADER_INDEX)) {
        content_length = static_cast<size_t>(_wcstoui64(cl_buf, nullptr, 10));
    }

    out_data.clear();
    if (content_length > 0 && content_length <= max_bytes) {
        out_data.reserve(content_length);
    }

    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(req.h, &avail) || avail == 0) break;
        if (out_data.size() + avail > max_bytes) {
            out_error = "Downloaded payload exceeded safety size limit.";
            return false;
        }
        const size_t prev = out_data.size();
        out_data.resize(prev + avail);
        DWORD read_bytes = 0;
        if (!WinHttpReadData(req.h, out_data.data() + prev, avail, &read_bytes)) {
            out_error = "Error while reading HTTP response.";
            return false;
        }
        out_data.resize(prev + read_bytes);
        if (on_progress) {
            on_progress(out_data.size(), content_length);
        }
        if (read_bytes == 0) break;
    }
    return true;
}

bool ComputeSha256Hex(const std::vector<uint8_t>& data, std::string& out_hex) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;

    DWORD obj_len = 0, cb = 0;
    if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0) < 0) {
        BCryptCloseAlgorithmProvider(alg, 0);
        return false;
    }

    std::vector<uint8_t> hash_obj(obj_len);
    uint8_t digest[32]{};
    bool ok = false;
    if (BCryptCreateHash(alg, &hash, hash_obj.data(), obj_len, nullptr, 0, 0) >= 0) {
        if (BCryptHashData(hash, const_cast<PUCHAR>(data.data()), static_cast<ULONG>(data.size()), 0) >= 0 &&
            BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0) {
            ok = true;
        }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return false;

    static constexpr char kHex[] = "0123456789abcdef";
    out_hex.clear();
    out_hex.reserve(64);
    for (uint8_t b : digest) {
        out_hex.push_back(kHex[(b >> 4) & 0x0F]);
        out_hex.push_back(kHex[b & 0x0F]);
    }
    return true;
}

std::wstring EscapePsSingleQuotes(const std::wstring& in) {
    std::wstring out;
    out.reserve(in.size());
    for (wchar_t ch : in) {
        out.push_back(ch);
        if (ch == L'\'') out.push_back(L'\'');
    }
    return out;
}

bool LaunchSelfReplaceScript(const std::wstring& zip_path, const std::wstring& target_exe) {
    wchar_t temp_dir[MAX_PATH]{};
    if (GetTempPathW(MAX_PATH, temp_dir) == 0) return false;

    const std::wstring work_dir = std::wstring(temp_dir) + L"TaskBai_update";
    const std::wstring script_path = work_dir + L"\\apply_update.ps1";
    const DWORD self_pid = GetCurrentProcessId();

    std::wofstream ps(script_path);
    if (!ps.is_open()) return false;
    ps << L"$ErrorActionPreference = 'Stop'\n";
    ps << L"for ($i = 0; $i -lt 40; $i++) {\n";
    ps << L"  if (-not (Get-Process -Id " << self_pid << L" -ErrorAction SilentlyContinue)) { break }\n";
    ps << L"  Start-Sleep -Milliseconds 250\n";
    ps << L"}\n";
    ps << L"$extract = '" << EscapePsSingleQuotes(work_dir) << L"\\extracted'\n";
    ps << L"if (Test-Path $extract) { Remove-Item -Recurse -Force $extract }\n";
    ps << L"Expand-Archive -LiteralPath '" << EscapePsSingleQuotes(zip_path) << L"' -DestinationPath $extract -Force\n";
    ps << L"$newExe = Get-ChildItem -Path $extract -Filter 'TaskBai.exe' -Recurse | Select-Object -First 1\n";
    ps << L"if ($null -eq $newExe) { exit 1 }\n";
    ps << L"Copy-Item -LiteralPath $newExe.FullName -Destination '" << EscapePsSingleQuotes(target_exe) << L"' -Force\n";
    ps << L"Start-Process -FilePath '" << EscapePsSingleQuotes(target_exe) << L"'\n";
    ps.close();

    std::wstring cmd = L"powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File \"" + script_path + L"\"";
    std::vector<wchar_t> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, mutable_cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

}  // namespace

AutoUpdater::AutoUpdater(void* wake_event_handle) : wake_event_(wake_event_handle) {
    state_.status_text = std::string("Installed version: v") + kVersionString;
}

AutoUpdater::~AutoUpdater() {
    JoinWorker();
}

void AutoUpdater::JoinWorker() {
    if (worker_.joinable()) {
        worker_.join();
    }
}

void AutoUpdater::SetState(UpdatePhase phase, std::string text, float progress, const ReleaseInfo* rel) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.phase = phase;
        state_.status_text = std::move(text);
        if (progress >= 0.0f) {
            state_.progress = std::clamp(progress, 0.0f, 1.0f);
        }
        if (rel != nullptr) {
            state_.release = *rel;
        }
    }
    if (wake_event_ != nullptr) {
        SetEvent(static_cast<HANDLE>(wake_event_));
    }
}

UpdateSnapshot AutoUpdater::Snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
}

void AutoUpdater::CheckForUpdatesAsync() {
    if (busy_.exchange(true)) return;
    JoinWorker();

    SetState(UpdatePhase::Checking, "Checking GitHub for updates...", 0.0f);
    worker_ = std::thread([this]() {
        std::vector<uint8_t> payload;
        std::string err;
        if (!HttpGetToBuffer(kLatestReleaseUrl, payload, err, 2 * 1024 * 1024)) {
            SetState(UpdatePhase::Error, "Update check failed: " + err, 0.0f);
            busy_.store(false);
            return;
        }

        const std::string_view json(reinterpret_cast<const char*>(payload.data()), payload.size());
        const ReleaseInfo rel = ParseGithubReleaseJson(json);
        if (!rel.valid) {
            SetState(UpdatePhase::Error, "Could not parse latest GitHub release metadata.", 0.0f);
            busy_.store(false);
            return;
        }

        if (IsNewerVersion(kVersionString, rel.tag_name)) {
            SetState(UpdatePhase::UpdateAvailable, "New release available: " + rel.tag_name, 0.0f, &rel);
        } else {
            SetState(UpdatePhase::UpToDate, "TaskBai v" + std::string(kVersionString) + " is up to date.", 1.0f, &rel);
        }
        busy_.store(false);
    });
}

void AutoUpdater::DownloadAndInstallAsync(void* main_hwnd) {
    if (busy_.exchange(true)) return;
    JoinWorker();

    const UpdateSnapshot cur = Snapshot();
    if (cur.release.zip_download_url.empty()) {
        SetState(UpdatePhase::Error, "No TaskBai-win64.zip asset found in latest release.", 0.0f);
        busy_.store(false);
        return;
    }

    SetState(UpdatePhase::Downloading, "Downloading " + cur.release.tag_name + "...", 0.02f);
    worker_ = std::thread([this, rel = cur.release, main_hwnd]() {
        std::vector<uint8_t> zip_bytes;
        std::string err;
        float last_reported = 0.0f;
        auto on_prog = [this, &rel, &last_reported](size_t received, size_t total) {
            float p = total > 0
                ? std::clamp(static_cast<float>(received) / static_cast<float>(total), 0.02f, 0.88f)
                : std::min(0.85f, 0.05f + static_cast<float>(received) / (3.0f * 1024.0f * 1024.0f));
            if (p - last_reported >= 0.02f || (total > 0 && received >= total)) {
                last_reported = p;
                char msg[96]{};
                std::snprintf(msg, sizeof(msg), "Downloading %s (%d%%)...", rel.tag_name.c_str(), static_cast<int>(p * 100.0f));
                SetState(UpdatePhase::Downloading, msg, p);
            }
        };

        if (!HttpGetToBuffer(Utf8ToWide(rel.zip_download_url), zip_bytes, err, 64 * 1024 * 1024, on_prog)) {
            SetState(UpdatePhase::Error, "Download failed: " + err, 0.0f);
            busy_.store(false);
            return;
        }

        if (!rel.checksums_download_url.empty()) {
            SetState(UpdatePhase::Verifying, "Verifying SHA-256...", 0.92f);
            std::vector<uint8_t> sum_bytes;
            if (!HttpGetToBuffer(Utf8ToWide(rel.checksums_download_url), sum_bytes, err, 64 * 1024)) {
                SetState(UpdatePhase::Error, "Failed to download SHA256SUMS.txt: " + err, 0.0f);
                busy_.store(false);
                return;
            }
            const std::string expected = ParseSha256ForFile(
                std::string_view(reinterpret_cast<const char*>(sum_bytes.data()), sum_bytes.size()),
                "TaskBai-win64.zip"
            );
            std::string actual;
            if (expected.empty() || !ComputeSha256Hex(zip_bytes, actual) || !HexEqualIgnoreCase(expected, actual)) {
                SetState(UpdatePhase::Error, "SHA-256 verification failed. Update aborted.", 0.0f);
                busy_.store(false);
                return;
            }
        }

        wchar_t temp_dir[MAX_PATH]{};
        if (GetTempPathW(MAX_PATH, temp_dir) == 0) {
            SetState(UpdatePhase::Error, "Unable to locate Temp directory.", 0.0f);
            busy_.store(false);
            return;
        }

        const std::wstring work_dir = std::wstring(temp_dir) + L"TaskBai_update";
        CreateDirectoryW(work_dir.c_str(), nullptr);
        const std::wstring zip_path = work_dir + L"\\TaskBai-win64.zip";

        {
            std::ofstream out(zip_path, std::ios::binary | std::ios::trunc);
            if (!out.is_open()) {
                SetState(UpdatePhase::Error, "Unable to write downloaded ZIP to Temp folder.", 0.0f);
                busy_.store(false);
                return;
            }
            out.write(reinterpret_cast<const char*>(zip_bytes.data()), static_cast<std::streamsize>(zip_bytes.size()));
        }

        std::wstring self_exe(1024, L'\0');
        const DWORD len = GetModuleFileNameW(nullptr, self_exe.data(), static_cast<DWORD>(self_exe.size()));
        if (len == 0 || len >= self_exe.size()) {
            SetState(UpdatePhase::Error, "Unable to resolve current TaskBai.exe path.", 0.0f);
            busy_.store(false);
            return;
        }
        self_exe.resize(len);

        if (!LaunchSelfReplaceScript(zip_path, self_exe)) {
            SetState(UpdatePhase::Error, "Failed to launch updater swap helper.", 0.0f);
            busy_.store(false);
            return;
        }

        SetState(UpdatePhase::ReadyToRestart, "Restarting to apply update...", 1.0f);
        busy_.store(false);

        if (main_hwnd != nullptr) {
            PostMessageW(static_cast<HWND>(main_hwnd), WM_CLOSE, 0, 0);
        }
    });
}

}  // namespace taskbai
