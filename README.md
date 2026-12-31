# TaskBai

Lightweight native C++20 Windows 10/11 Task Manager replacement built on Win32, DirectX 11, Dear ImGui (`v1.93.0`), and native NT system queries.

## Features (v1.2.0)
- **Windows 10-Style Processes Tab:** Per-process 16x16 icons, **App** vs **Background** category labels and one-click filter pills (`All`, `Apps`, `Background`), heat-tinted CPU/Memory cells, Flat/Tree view toggle, End Task, End Process Tree, EcoQoS Efficiency Mode, Suspend/Resume, Priority, Affinity, Open File Location, Copy Path/Command Line, and Restart Process.
- **Redesigned Header & Themes:** Embedded TaskBai logo, clean pill badges (`Admin`, `SeDebug`, `IFEO`), centered telemetry, Always-on-Top pin, and **Soft Light (Low Glare)**, **Slate Dark**, and **OLED Dark** themes.
- **Performance & Hardware (No Scrollbars):** Live CPU (with ACPI thermal zone temperature when exposed), RAM/Commit, GPU/VRAM graphs, and compact scrollbar-free Hardware cards (Processor, Graphics + AMD ADL / NVIDIA NVAPI sensors, Motherboard & BIOS, Memory, Storage).
- **Startup, Auto-Updater & IFEO:** Clear `[ON] Enabled` / `[OFF] Disabled` startup table, SHA-256 verified GitHub auto-updater, and safe IFEO `taskmgr.exe` hook + revert scripts.
