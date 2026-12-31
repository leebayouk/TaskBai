# TaskBai

Lightweight native C++20 Windows 10/11 Task Manager replacement built on Win32, DirectX 11, Dear ImGui (`v1.93.0`), and native NT system queries.

## Features (v1.1.0)
- **Windows 10-Style Process Table:** Real per-process 16x16 icons beside each process name, subtle heat-tinted CPU and Memory cells, right-aligned numeric columns, Flat/Tree view toggle, End Task, End Process Tree, Efficiency Mode (EcoQoS), Suspend/Resume, Priority, Affinity, Open File Location, Copy Path/Command Line, and Restart Process.
- **Themes & Polish:** Persistent **Light**, **Slate Dark**, and **OLED Dark** themes with synced DWM frame mode, embedded TaskBai logo in the title bar, generous inner margins, and smooth interpolated performance meters with event-driven 0% idle GPU rendering.
- **GitHub Auto-Updater:** Checks `leebayouk/TaskBai` releases in the background, verifies downloads against `SHA256SUMS.txt` via Windows CNG (`bcrypt`), and self-updates cleanly.
- **Performance & Hardware:** Live CPU/RAM/GPU/VRAM cards plus 100% user-mode Hardware specs (Processor, Graphics + AMD ADL / NVIDIA NVAPI sensors, Motherboard & BIOS, Memory modules, Storage drives).
- **Startup, Inspector & Settings:** Unambiguous `[ON] Enabled` / `[OFF] Disabled` startup status with explicit `Enable`/`Disable` actions, PEB/module/handle Inspector, Always-on-Top pin, and safe IFEO `taskmgr.exe` hook + revert scripts.
