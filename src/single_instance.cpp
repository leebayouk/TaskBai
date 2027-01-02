#include "single_instance.hpp"

namespace taskbai {

SingleInstanceGuard::~SingleInstanceGuard() {
    if (mutex_ != nullptr) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
}

bool SingleInstanceGuard::Acquire() {
    activate_msg_ = RegisterWindowMessageW(kActivateMessageName);
    mutex_ = CreateMutexW(nullptr, FALSE, kMutexName);
    return mutex_ != nullptr && GetLastError() != ERROR_ALREADY_EXISTS;
}

void SingleInstanceGuard::ActivateExistingInstance() const {
    HWND existing = FindWindowW(kWindowClassName, nullptr);
    if (existing == nullptr) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(existing, &pid);
    AllowSetForegroundWindow(pid != 0 ? pid : ASFW_ANY);

    if (activate_msg_ != 0) {
        PostMessageW(existing, activate_msg_, 0, 0);
    } else {
        ShowWindow(existing, IsIconic(existing) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(existing);
    }
}

}  // namespace taskbai
