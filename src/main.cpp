#include "app.hpp"
#include "cmdline.hpp"
#include "dx11_context.hpp"
#include "nt_snapshot.hpp"
#include "privileges.hpp"
#include "process_inspector.hpp"
#include "single_instance.hpp"
#include "updater.hpp"
#include "window.hpp"

#include <objbase.h>
#include <windows.h>

namespace {
struct ScopedComInit {
    HRESULT hr = E_FAIL;
    ScopedComInit() { hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE); }
    ~ScopedComInit() { if (SUCCEEDED(hr)) CoUninitialize(); }
};
}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR cmd_line, int) {
    ScopedComInit com_init;

    const auto launch_opts = taskbai::ParseLaunchArgs(taskbai::TokenizeCommandLine(cmd_line != nullptr ? cmd_line : L""));
    taskbai::SingleInstanceGuard single_instance;
    if (!single_instance.Acquire()) {
        single_instance.ActivateExistingInstance();
        return 0;
    }

    const taskbai::PrivilegeStatus priv_status = taskbai::InitializeProcessPrivileges();
    HANDLE wake_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    taskbai::AppWindow window;
    if (!window.Create(instance, single_instance.ActivateMessageId(), launch_opts.start_minimized)) {
        if (wake_event != nullptr) CloseHandle(wake_event);
        return 1;
    }

    RECT rc{};
    GetClientRect(window.Handle(), &rc);
    taskbai::Dx11Context dx11;
    if (!dx11.Initialize(window.Handle(), static_cast<uint32_t>(rc.right - rc.left), static_cast<uint32_t>(rc.bottom - rc.top))) {
        window.Destroy();
        if (wake_event != nullptr) CloseHandle(wake_event);
        return 2;
    }

    taskbai::SnapshotEngine snapshot_engine;
    snapshot_engine.Start(1000, wake_event);

    taskbai::ProcessInspector inspector;
    inspector.Start(wake_event);

    taskbai::AutoUpdater updater(wake_event);

    taskbai::Application app(window, dx11, snapshot_engine, inspector, updater, priv_status, launch_opts, wake_event);
    if (!app.InitializeImGui()) {
        inspector.Stop();
        snapshot_engine.Stop();
        dx11.Shutdown();
        window.Destroy();
        if (wake_event != nullptr) CloseHandle(wake_event);
        return 3;
    }

    const int exit_code = app.Run();
    app.ShutdownImGui();
    inspector.Stop();
    snapshot_engine.Stop();
    dx11.Shutdown();
    window.Destroy();
    if (wake_event != nullptr) CloseHandle(wake_event);
    return exit_code;
}
