# TaskBai

Ultra-light native C++20 Windows 10/11 Task Manager replacement built on Win32, DirectX 11 (DXGI Flip-Model), Dear ImGui (`v1.93.0`), native NT system queries, and real-time ETW.

## Features (v1.3.3)
- **Windows 10-Style Processes Tab:** Collapsible **Apps (N)** and **Background processes (N)** sections, expandable multi-instance app groups (`>` / `v` chevron with summed metrics), background-extracted 16x16 process icons, heat-tinted `CPU` / `Memory` / `Disk` / **Per-Process Network (ETW)** / **Per-Process GPU** columns (plus **VRAM** in Detailed mode), End Task, End Process Tree, EcoQoS, Suspend/Resume, Priority, Affinity, and Run New Task (`Ctrl+Shift+N`).
- **Ultra-Light Architecture:** Event-driven DX11 Flip-Model (`DXGI_SWAP_EFFECT_FLIP_DISCARD` + waitable frame latency) with 0% idle GPU, background icon worker thread, multi-monitor `WM_DPICHANGED` sharp font scaling, TDR-safe PDH counter auto-rebind, and MSVC `/O2 /GL /LTCG /OPT:REF /OPT:ICF`.
- **System Tray, Shortcuts & Services:** Dynamic 16x16 live CPU bar tray icon + tooltip, minimize-to-tray, saved window layout, keyboard shortcuts (`Ctrl+F`, `F5`, `Del`, `Shift+Del`, `Ctrl+1..6`), native Win32 **Services** tab, and live CPU/RAM/GPU/Network/Disk Performance cards.
- **Hardware, Themes & Auto-Updater:** Scrollbar-free Hardware cards (CPU + ACPI temp, GPU + AMD ADL / NVIDIA NVAPI sensors, SMBIOS Board/BIOS/RAM, Storage), Soft Light / Slate Dark / OLED Dark themes with 6 accent presets, row density, UI scale, opacity, SHA-256 GitHub auto-updater, and safe IFEO `taskmgr.exe` hook + revert scripts.
