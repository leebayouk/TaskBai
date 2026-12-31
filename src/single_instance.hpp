#pragma once
#include <windows.h>
namespace taskbai {
inline constexpr const wchar_t* kWindowClassName = L"TaskBaiMainWindowClass";
inline constexpr const wchar_t* kMutexName = L"Local\\TaskBai.SingleInstance.v1";
inline constexpr const wchar_t* kActivateMessageName = L"TaskBai.ActivateExistingInstance";
class SingleInstanceGuard {
public:
    SingleInstanceGuard() = default;
    ~SingleInstanceGuard();
    SingleInstanceGuard(const SingleInstanceGuard&) = delete;
    SingleInstanceGuard& operator=(const SingleInstanceGuard&) = delete;
    bool Acquire();
    void ActivateExistingInstance() const;
    UINT ActivateMessageId() const noexcept { return activate_msg_; }
private:
    HANDLE mutex_ = nullptr;
    UINT activate_msg_ = 0;
};
}  // namespace taskbai
