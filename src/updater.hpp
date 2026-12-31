#pragma once

#include "updater_utils.hpp"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace taskbai {

enum class UpdatePhase {
    Idle = 0,
    Checking,
    UpToDate,
    UpdateAvailable,
    Downloading,
    Verifying,
    ReadyToRestart,
    Error
};

struct UpdateSnapshot {
    UpdatePhase phase = UpdatePhase::Idle;
    float progress = 0.0f;  // 0.0 .. 1.0
    std::string status_text;
    ReleaseInfo release{};
};

class AutoUpdater {
public:
    explicit AutoUpdater(void* wake_event_handle = nullptr);
    ~AutoUpdater();

    AutoUpdater(const AutoUpdater&) = delete;
    AutoUpdater& operator=(const AutoUpdater&) = delete;

    void CheckForUpdatesAsync();
    void DownloadAndInstallAsync(void* main_hwnd);
    UpdateSnapshot Snapshot() const;

private:
    void SetState(UpdatePhase phase, std::string text, float progress = -1.0f, const ReleaseInfo* rel = nullptr);
    void JoinWorker();

    void* wake_event_ = nullptr;
    mutable std::mutex mutex_;
    UpdateSnapshot state_{};
    std::atomic<bool> busy_{false};
    std::thread worker_;
};

}  // namespace taskbai
