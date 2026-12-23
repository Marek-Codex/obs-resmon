<div align="center">

# OBS Resource Monitor

<img src="https://count.getloli.com/@marek-codex.obs-resmon?theme=booru-lewd" alt="README image loads — anime counter" width="480" />

<br />

[![Latest Release](https://img.shields.io/github/v/release/Marek-Codex/obs-resmon?style=flat-square&color=3CA0FF&label=Release)](https://github.com/Marek-Codex/obs-resmon/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/Marek-Codex/obs-resmon/total?style=flat-square&color=A03CFF&label=Downloads)](https://github.com/Marek-Codex/obs-resmon/releases)
[![Stars](https://img.shields.io/github/stars/Marek-Codex/obs-resmon?style=flat-square&color=F0B35A&label=Stars)](https://github.com/Marek-Codex/obs-resmon/stargazers)
![OBS Studio 33+](https://img.shields.io/badge/OBS%20Studio-33%2B-3CA0FF?style=flat-square&logo=obsstudio&logoColor=white)
![Rust + C++17](https://img.shields.io/badge/Rust%20%2B%20C%2B%2B17-Core-A03CFF?style=flat-square&logo=rust&logoColor=white)
![Windows x64](https://img.shields.io/badge/Windows-x64-07111C?style=flat-square&logo=windows&logoColor=white)
[![License: MIT](https://img.shields.io/badge/license-MIT-4ED6A7?style=flat-square)](LICENSE)
[![Twitch](https://img.shields.io/badge/Twitch-marekcodex-A03CFF?style=flat-square&logo=twitch&logoColor=white)](https://twitch.tv/marekcodex)
[![Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20Plexus%20Forge-3CA0FF?style=flat-square&logo=kofi&logoColor=white)](https://ko-fi.com/marekcodex)

</div>

A Task Manager / Resource Monitor built specifically for **OBS Studio 33+** scenes, sources, filters, pipeline timings, and `obs-browser-page.exe` child processes — built in Rust + C++17 by **Plexus Forge** (**MarekCodex**).

> When OBS starts eating GPU or creeping up in RAM, Task Manager only tells you *"it's obs64.exe."* **OBS Resource Monitor** opens as a spacious floating dock (`Docks → Resource Monitor`) that points straight at the exact scene, source, filter, oversized image, or hidden browser overlay causing it — and lets you fix or kill it right there.

---

## What It Does

- **Native per-source, per-scene & per-filter CPU/GPU timings** — Uses OBS 33's built-in `source_profiler_*` API dynamically (zero extra `.lib` dependencies) and turns it **completely off** whenever the dock is hidden, paused, or closed.
- **Inline sparklines & Plexus blue meter bars** — Lightweight `QPainter` bars with 30-sample rolling sparklines right inside the `Frame %` column so you can still spot a brief spike even if you blinked past it.
- **Real pipeline timing header** — Clean 2-row summary bar showing live `Frame`, `Tick`, `Render`, `GPU Flush`, `Preview`, and `Audio` times (in real milliseconds) alongside total **OBS + CEF** RAM and active issue count.
- **Live `obs-browser-page.exe` process tree** — Tracks `obs64.exe` plus every child CEF browser subprocess with real delta **CPU %**, **RAM MB**, **MB/min growth slope**, **Threads**, and **Handles**.
- **Automated leak & waste diagnostics** — Automatically catches:
  - **Hidden Browser Running** (including off-scene browser sources with *Shutdown when not visible* disabled!) + **1-click fix**
  - **Hidden Media Playing** + **1-click *Close when inactive* fix**
  - **Oversized Asset** (e.g., 4K badge scaled down to 200px)
  - **Heavy Filter Stack** & **Heavy Frame Cost** (`>= 20%` Warn / `>= 50%` Crit)
  - **Async FPS Drop** (capture cards/webcams rendering `< 85%` of input FPS)
  - **Capture Conflict** (2+ game/display/window captures active in the same scene)
  - **Missing Files** & **RAM Climbing** (`+25 MB/min` per PID)
- **Built for power users, clean for everyone else** — Recursive **OBS Group** walking, **scene-level filters**, **right-click column chooser** (column layout persists across restarts!), **active-tab-only refresh** for minimal overhead, **1-click Copy Report**, and clean menu placement (**`Docks → Resource Monitor`** + **`Tools → Resource Monitor Settings`**).

---

## 4 Tabs

| Tab | What You See | Quick Actions |
| :--- | :--- | :--- |
| **Sources** | Live CPU ms, GPU ms, Frame % + sparkline, Est. VRAM, Filter count, Diagnostics, search & *All / Current Scene / Active / Issues* filters | Hide/Show (even inside Groups!), Mute, **1-Click Quick Fix**, Refresh Browser, Filters..., Properties... |
| **Scenes** | Rollup per scene (OBS Groups excluded): status, source count, CPU/GPU ms, Frame % + sparkline, VRAM, heaviest source | Double-click or right-click to switch on Program |
| **Filters** | Every input **and scene-level** filter with live CPU/GPU ms, Frame % + sparkline, and state | Double-click to toggle Enable/Bypass, or jump to parent Filters/Properties |
| **Processes** | `obs64.exe` and all `obs-browser-page.exe` / child subprocesses with CPU %, RAM + bar, MB/min trend, Threads, Handles | Spot leaking browser overlays and runaway subprocesses instantly |

---

## Installation

### Option A: Windows Installer (Recommended)
1. Download **`obs-resmon-1.0.2-windows-x64-installer.exe`** from [Releases](https://github.com/Marek-Codex/obs-resmon/releases).
2. Close OBS Studio and run the installer.
   - Checks if OBS is running, detects existing installs cleanly, and registers in Windows **Installed Apps** for easy updates/uninstall.

### Option B: Portable ZIP
1. Download **`obs-resmon-1.0.2-windows-x64.zip`** from [Releases](https://github.com/Marek-Codex/obs-resmon/releases).
2. Close OBS Studio and extract the `obs-resmon` folder into:
   - **Standard Windows OBS:** `C:\ProgramData\obs-studio\plugins\` → `C:\ProgramData\obs-studio\plugins\obs-resmon\obs-resmon.dll` + `data\`
   - **Portable OBS (`portable_mode` / `--portable`):** `<OBS root>\plugins\` *(portable OBS ignores `ProgramData`)*
3. If upgrading via ZIP from an older release, delete any legacy `obs-resmon\bin\64bit\` folder after extracting so OBS loads only the new flattened DLL without a legacy warning.
4. Reopen OBS Studio.

---

## Quick Setup

1. Open **`Docks → Resource Monitor`** (drag it out to float like Windows Task Manager on a second monitor if you want).
2. Right-click any table header to show/hide columns — your layout saves automatically across restarts.
3. Open **`Tools → Resource Monitor Settings`** (or click the gear icon) to adjust refresh rate, default tab, GPU profiling toggle, and warning thresholds.

---

## Under the Hood

- **Pure-Rust analyzer core (`crates/resmon-core`)**: Microsecond-accurate `libobs` pipeline delta engine, per-source/scene/filter frame-budget & VRAM modeling, rolling 30-sample frame sparklines with auto-pruning, per-PID RAM slope detection, leak/conflict diagnostics, W3C SVG path compiler (incl. `S`/`s` & `A`/`a`), and atomic `.tmp` + `.bak` JSON config store.
- **C ABI staticlib (`crates/obs-resmon-ffi`)**: Thin JSON boundary linked statically into the plugin DLL (`8/8` standard `obs_module_*` exports).
- **Native C++17 / Qt6 shell (`ui/`)**: Dynamic `obs.dll` `source_profiler_*` resolution, recursive `obs_sceneitem_group_enum_items` walking, Win32 Toolhelp/PSAPI process tree monitor, active-tab-only refresh, post-sort selection preservation, pure-`QPainter` `MeterBarDelegate` with inline sparklines, and OBS 33 `Yami`-aware `PlexusUi` tokens.
- **Zero extra runtime DLLs**: Links only against `obs.dll`, `obs-frontend-api.dll`, `Qt6Core`/`Gui`/`Widgets`, and stock Windows/MSVC runtimes — no `Qt6Svg.dll`, no debug CRT.

### Workspace Layout

```text
crates/
  resmon-core/        # Pure-Rust analyzer, diagnostics, sparklines, SVG compiler, config
  obs-resmon-ffi/     # Static C ABI bridge
include/              # C ABI header (resmon_ffi.h)
ui/                   # Native OBS 33 Qt6 collector, floating dock, Settings, PlexusUi
data/locale/          # OBS locale strings (en-US.ini)
installer/            # Inno Setup 6 Windows installer script
scripts/              # bootstrap-deps.ps1 and build.ps1
```

---

## Building & Packaging from Source

Requires Windows x64, Visual Studio 2022 Build Tools (C++ + CMake + Ninja), Rust (`x86_64-pc-windows-msvc`), and optionally [Inno Setup 6](https://jrsoftware.org/isinfo.php) for the `.exe` installer.

```powershell
# 1. Bootstrap OBS 33 headers/libs & Qt 6.11.1 into .deps\
.\scripts\bootstrap-deps.ps1

# 2. Lint, test & build obs-resmon.dll
cargo fmt --all -- --check
cargo clippy --workspace --all-targets -- -D warnings
.\scripts\build.ps1

# 3. Package portable ZIP + installer + SHA256SUMS.txt in dist\
.\package.ps1 -SkipBuild

# 4. Optional local install (close OBS first)
.\install.ps1 -SkipBuild
```

---

## Credits & Inspiration

- Native per-source profiling powered by OBS Studio's built-in `source_profiler_*` API ([obsproject/obs-studio](https://github.com/obsproject/obs-studio))
- Profiling workflow & column-persistence inspiration: [exeldro/obs-source-profiler](https://github.com/exeldro/obs-source-profiler)

---

## Stats & Star History

<div align="center">
<a href="https://star-history.com/#Marek-Codex/obs-resmon&Date">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/svg?repos=Marek-Codex/obs-resmon&type=Date&theme=dark" />
    <source media="(prefers-color-scheme: light)" srcset="https://api.star-history.com/svg?repos=Marek-Codex/obs-resmon&type=Date" />
    <img alt="OBS Resource Monitor Star History Chart" src="https://api.star-history.com/svg?repos=Marek-Codex/obs-resmon&type=Date" width="600" />
  </picture>
</a>

<br />

![Last Commit](https://img.shields.io/github/last-commit/Marek-Codex/obs-resmon?style=flat-square&color=3CA0FF&label=Last%20Commit)
![Repo Size](https://img.shields.io/github/repo-size/Marek-Codex/obs-resmon?style=flat-square&color=A03CFF&label=Repo%20Size)
![Commit Activity](https://img.shields.io/github/commit-activity/m/Marek-Codex/obs-resmon?style=flat-square&color=4ED6A7&label=Commits%2Fmo)

</div>

> The README badges and anime counter are external images served by Shields.io and Moe Counter; the counter tracks image loads, not unique installs.

---

## Community & Support

Built by **MarekCodex** under **Plexus Forge** for the **Codex Plexus** community (*Guardians of Codex*).

- **Twitch:** [twitch.tv/marekcodex](https://twitch.tv/marekcodex)
- **Hub:** [marekcodex.tv](https://marekcodex.tv)
- **Ko-fi:** [ko-fi.com/marekcodex](https://ko-fi.com/marekcodex)

Licensed under the [MIT License](LICENSE).
