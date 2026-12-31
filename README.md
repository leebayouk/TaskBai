# TaskBai

Lightweight native C++20 Windows 10/11 Task Manager replacement built on Win32, DirectX 11, Dear ImGui (`v1.93.0`), and native NT system queries.

## Features (v1.0.0)
- **Event-Driven DX11 Rendering (0% Idle GPU):** Uses `MsgWaitForMultipleObjects` so frames render only on input or snapshot updates, with automatic pause when minimized and tab-scoped GPU/sensor polling.
- **Processes Tab:** Flat sortable view and indented **Tree View** toggle, **End Process Tree**, **Efficiency Mode (EcoQoS)**, Suspend/Resume, Priority, CPU Affinity, Open File Location, Copy Path/Command Line, and Restart Process.
- **Performance Tab:** Live CPU, per-core bars, RAM/Commit, and **GPU Load + Dedicated/Shared VRAM** graphs.
- **Hardware Tab (CPU-Z + GPU-Z Lite, 100% User-Mode):** CPU topology/cache/ISA/clocks, DXGI GPU + dynamic AMD ADL / NVIDIA NVAPI live temp/clocks/fan, SMBIOS Motherboard/BIOS/RAM sticks, and NVMe/SATA/SSD storage info.
- **Startup Manager:** Fast `HKCU`/`HKLM` Run and Startup folder viewer with Windows `StartupApproved` enable/disable toggles.
- **Inspector & Settings:** `SeDebugPrivilege`, PEB command line, loaded modules, timeout-safe open handle inspection, Always-on-Top pin, OLED Dark / Slate theme toggle, embedded multi-size icon, and safe IFEO `taskmgr.exe` hook + revert scripts.
