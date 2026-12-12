# Phase 1: Scaffold & Build - Discussion Log

> **Audit trail.** This document records the gray-area discussion for Phase 1: each area, the options presented, the user's choice, and any free-text notes. Decisions are locked in `01-CONTEXT.md`; this log explains *how* they were reached.

**Date:** 2026-12-12
**Phase:** 1 - Scaffold & Build
**Areas discussed:** OBS SDK acquisition, Platform scope, Shell scope, Verification

---

## OBS SDK acquisition

### How should CMake obtain libobs, obs-frontend-api, and obs-browser headers/libs?

| Option | Description | Selected |
|--------|-------------|----------|
| Point at SDK dir | Set CMake prefix vars to an existing OBS SDK install location | |
| FetchContent from source | Clone and build obs-deps + libobs from source in-tree | |
| Vendor prebuilt SDK | Commit/track prebuilt SDK archives in the repo | |
| Template preset auto-download (user free-text) | Link `libobs` + `obs-frontend-api` via `find_package` → `OBS::libobs`, `OBS::obs-frontend-api`; **never link obs-browser** (no public headers — interact via `obs_source_create("browser_source", ...)` + obs_data_t); SDK archives auto-downloaded by obs-plugintemplate's preset flow | ✓ |

**User's choice:** Free-text answer. Link directly against libobs (`#include <obs-module.h>`, target `OBS::libobs`) and obs-frontend-api (`#include <obs-frontend-api.h>`, target `OBS::obs-frontend-api`); obs-browser is an isolated runtime module (obs-browser.dll) that exports no C/C++ headers — instantiate browser sources through standard libobs calls only. Easiest SDK acquisition: obsproject/obs-plugintemplate's `cmake --preset` flow, which auto-downloads the prebuilt obs-deps and libobs SDK archives matching the target OBS version.

**Notes:** User offered to provide exact CMake preset configuration or `obs_source_create` boilerplate; declined as unnecessary since the spec already fixes the platform (Windows MSVC) and version floor (OBS 30.0).

### Adopt obs-plugintemplate's CMake preset structure or write CMake from scratch?

| Option | Description | Selected |
|--------|-------------|----------|
| Adopt template presets | Use CMakePresets.json + CMakeLists.txt from obs-plugintemplate; handles SDK download and OBS:: target setup | ✓ |
| Roll our own CMake | Write CMake from scratch with manual find_package paths | |
| Template, trimmed | Adopt but strip unused template machinery | |

**User's choice:** "Adopt template presets (Recommended)"

### How do you want Qt6 (Widgets/Core/Gui) provided to the build?

| Option | Description | Selected |
|--------|-------------|----------|
| Qt installer + prefix path | Official Qt installer; build finds Qt via CMAKE_PREFIX_PATH or a cache var | ✓ |
| vcpkg toolchain | Build Qt through vcpkg | |

**User's choice:** "Qt installer + prefix path (Recommended)"

### Which OBS version should the preset target initially?

| Option | Description | Selected |
|--------|-------------|----------|
| Latest stable, verify floor later | Target the template default (latest stable); compile once against OBS 30.x to verify the floor | ✓ |
| Pin to OBS 30.0 | Build exclusively against the 30.0 floor | |

**User's choice:** "Latest stable, verify floor later (Recommended)"

---

## Platform scope

### Windows-MSVC-only now, or cross-platform CMake guards in Phase 1?

| Option | Description | Selected |
|--------|-------------|----------|
| Windows-only now, guards later | Windows MSVC only in Phase 1; cross-platform guards + non-Windows SDK download deferred | ✓ |
| Cross-platform guards now | Add APPLE/UNIX CMake guards and multi-platform SDK handling in Phase 1 | |

**User's choice:** "Windows-only now, guards later (Recommended)"

### What does "cross-platform compile verification" mean concretely for Phase 1 validation?

| Option | Description | Selected |
|--------|-------------|----------|
| Compile-check = Windows build | Phase 1's validation is a clean Windows MSVC build; cross-platform compile is a manual, non-gate note | ✓ |
| Attempt Linux configure in CI | Add a Linux configure/compile step to CI this phase | |

**User's choice:** "Compile-check = Windows build (Recommended)"

---

## Shell scope

### What exactly should the empty DirectorDock shell contain in Phase 1?

| Option | Description | Selected |
|--------|-------------|----------|
| Visible placeholder dock | Real QDockWidget subclass, title "VDO.Ninja", visible placeholder label/frame; appears in View → Docks; no controls/CEF yet | ✓ |
| Minimal registered dock | Register a bare QDockWidget with no visible placeholder content | |
| Defer dock to Phase 4 | Don't register the dock at all in Phase 1 | |

**User's choice:** "Visible placeholder dock (Recommended)"

### What should vdoninja_guest_source contain in Phase 1?

| Option | Description | Selected |
|--------|-------------|----------|
| Type registered, placeholder create | Full obs_source_info (OBS_SOURCE_TYPE_INPUT, VIDEO\|AUDIO\|CUSTOM_DRAW\|DO_NOT_DUPLICATE, name/locale strings) + trivial create returning an opaque placeholder; appears in Sources → New Source | ✓ |
| Metadata-only stub | Register name/strings only, no create callback | |
| Pull forward browser wrap | Build the Phase 3 browser_source wrapper now | |

**User's choice:** "Type registered, placeholder create (Recommended)"

### What is the exact graceful-failure behavior when obs-browser is absent?

| Option | Description | Selected |
|--------|-------------|----------|
| Detect + warn, keep loading | Probe for browser_source at load; if missing, log a clear warning + one-time status message, continue loading the rest of the plugin | ✓ |
| Refuse source registration | Skip registering the guest source type if obs-browser is absent | |
| Lazy per-instance error | Register the type; error only when a source instance is created | |

**User's choice:** "Detect + warn, keep loading (Recommended)"

### One plugin module or separate modules for source vs dock?

| Option | Description | Selected |
|--------|-------------|----------|
| Single module | One .dll + one .json; source type and dock registered from the same module_load | ✓ |
| Split modules | Separate plugin modules for source and dock | |

**User's choice:** "Single module (Recommended)"

---

## Verification

### How should Phase 1's "plugin loads in OBS 30+, dock and source appear in UI, no crash on load/unload" be verified?

| Option | Description | Selected |
|--------|-------------|----------|
| Manual load into local OBS | Copy built .dll + .json into a local OBS install's plugins folder; confirm load, dock in View → Docks, source in New Source, no crash | ✓ |
| Automated test host | Build a harness that loads the plugin headlessly | |
| Compile-only gate | Rely on the clean compile only | |

**User's choice:** Free text: "Let's go with manual load during development, but eventually I want this to run with an installer obviously that places it in the default location." → selected the manual load test; installer noted as a deferred idea for a later distribution phase.

### Should Phase 1 include a CI compile check, or defer CI?

| Option | Description | Selected |
|--------|-------------|----------|
| CI compile check in Phase 1 | GitHub Actions on windows-latest: configure + build via the template preset's SDK download on every commit | ✓ |
| No CI yet | Defer CI to a later phase | |

**User's choice:** "CI compile check in Phase 1 (Recommended)"

---

## Claude's Discretion

- Exact CMake preset naming, `src/` file layout, and the wording of the obs-browser-missing warning — at Claude's discretion within the locked decisions.
- The placeholder `create` callback's opaque state shape — safe to create/destroy, clean hook for Phase 3.
- Areas deliberately not opened: VdoBridge message contract + RoomStateManager persistence (Phase 2), tally/return-feed and mix-minus audio routing (Phase 5).

## Deferred Ideas

- **Installer/distribution:** ship the plugin via an installer that places it into the default OBS plugins location (user request; not a Phase 1 deliverable — record for a later distribution/install phase).
- Cross-platform CMake guards + non-Windows SDK handling (deferred from Platform scope).
- VdoBridge contract + RoomStateManager persistence schema (Phase 2).
- Tally & return-feed (mix-minus) audio routing (Phase 5).
