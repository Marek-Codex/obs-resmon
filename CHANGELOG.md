# Changelog

All notable changes to **OBS Resource Monitor** are documented in this file.

## [1.0.2] — 2026-12-23

### Changed & Fixed
- **OBS Studio 33+ flattened packaging:** Switched ZIP/installer output to `obs-resmon\obs-resmon.dll` + `data\` (no `bin\64bit\`).
- **Safe upgrade cleanup:** `install.ps1` and the Inno Setup installer detect and safely remove obsolete legacy `bin\64bit\` DLL files after successful installation (with OBS closed).
- **Portable OBS documentation:** Updated `README.md` ZIP instructions for both standard (`C:\ProgramData\obs-studio\plugins\`) and portable (`<OBS root>\plugins\`) OBS installs.

## [1.0.1] — 2026-12-21

### Fixed
- **Profiler reset & stale stage cleanup:** Counter rollbacks now reset `peak_ms` and recompute a fresh average instead of carrying over stale `ema_ms`, and disappeared pipeline stages are pruned from `prev_pipe`.
- **Estimated VRAM labeling:** Renamed `VRAM` column headers to `Est. VRAM`, formatted values with `~`, and added explanatory tooltips clarifying these are texture + filter-pass estimates rather than driver-reported VRAM.
- **Poll re-entrancy guard:** Added a scoped guard in `on_poll_tick()` to prevent overlapping polling cycles.
- Added regression unit tests for profiler counter rollbacks and disappeared stage baseline pruning.

## [1.0.0] — 2026-12-21

### Added
- Initial public release of **OBS Resource Monitor** with Sources, Scenes, Filters, and Processes tabs, CPU/GPU profiler integration, and Plexus Forge Qt6 UI.
