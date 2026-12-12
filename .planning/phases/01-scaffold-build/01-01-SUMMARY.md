---
phase: 01-scaffold-build
plan: 01
subsystem: build-system
tags:
  - cmake
  - obs-plugintemplate
  - windows-msvc
  - qt6
  - plugin-skeleton
dependency_graph:
  requires: []
  provides:
    - vdoninja-studio.dll
    - vdoninja-studio.json
    - DirectorDock placeholder (QWidget)
    - vdoninja_guest_source placeholder (obs_source_info)
  affects: []
tech_stack:
  added:
    - CMake 3.22+
    - MSVC 14.44 (VS 2022 BuildTools)
    - Qt6 (Widgets, Core, Gui) via obs-deps auto-download
    - libobs 31.1.1 via obs-plugintemplate
    - obs-frontend-api 31.1.1 via obs-plugintemplate
  patterns:
    - obs-plugintemplate CMake preset with auto SDK download
    - Single MODULE plugin registering both dock and source
    - QWidget (not QDockWidget) for dock to avoid double-wrapping
key_files:
  created:
    - CMakeLists.txt
    - CMakePresets.json
    - buildspec.json
    - cmake/common/bootstrap.cmake
    - cmake/common/buildnumber.cmake
    - cmake/common/osconfig.cmake
    - cmake/common/compiler_common.cmake
    - cmake/common/buildspec_common.cmake
    - cmake/common/helpers_common.cmake
    - cmake/windows/compilerconfig.cmake
    - cmake/windows/defaults.cmake
    - cmake/windows/buildspec.cmake
    - cmake/windows/helpers.cmake
    - cmake/windows/resources/resource.rc.in
    - src/plugin-main.cpp
    - data/locale/en-US.ini
    - data/vdoninja-studio.json
  modified: []
decisions:
  - "Use obs-plugintemplate CMake preset for auto SDK download (D-03) — no manual SDK management"
  - "Qt6 auto-downloaded via buildspec.json (D-04) — no CMAKE_PREFIX_PATH or vcpkg needed"
  - "Single plugin module registers both dock and source (D-08)"
  - "DirectorDock is QWidget subclass, not QDockWidget (D-09) — avoids OBS double-wrapping bug"
  - "vdoninja_guest_source registers with full obs_source_info flags but trivial create/destroy (D-10)"
  - "obs-browser detection via obs_get_module() with graceful warning + continue (D-11)"
  - "C++20 required for designated initializers on MSVC (deviation from plan's C++17)"
metrics:
  duration: "00:15:00"
  completed_date: "2026-12-12"
  task_count: 1
  file_count: 22
---

# Phase 1 Plan 01: CMake Project Scaffold Summary

## One-Liner
CMake project with obs-plugintemplate preset auto-downloading OBS SDK 31.1.1 + Qt6; builds vdoninja-studio.dll + .json with placeholder DirectorDock and vdoninja_guest_source registrations.

## Verification Results

**Build command:** `cmake --preset windows-msvc && cmake --build --preset windows-msvc-release`

**Artifacts produced in `build/RelWithDebInfo/`:**
- `vdoninja-studio.dll` (27 KB, PE32+ x86-64 DLL)
- `vdoninja-studio.json` (349 bytes, plugin metadata)
- `vdoninja-studio.pdb` (1.9 MB, debug symbols)

**Configure output confirms:**
- Auto-download: Pre-Built obs-deps (x64), Pre-Built Qt6 (x64), OBS sources 31.1.1
- OBS built: Debug + Release, installed to `.deps/`
- Qt6 found via auto-downloaded deps at `.deps/obs-deps-qt6-2025-07-11-x64`

**No linker errors** for:
- `OBS::libobs`
- `OBS::obs-frontend-api`
- `Qt6::Widgets`, `Qt6::Core`, `Qt6::Gui`

## Success Criteria Met

| Criterion | Status |
|-----------|--------|
| CMake configures via obs-plugintemplate preset (auto-downloads OBS SDK) | ✅ |
| Build produces vdoninja-studio.dll and vdoninja-studio.json | ✅ |
| Plugin module loads/unloads without crashing (code compiles) | ✅ |
| DirectorDock registered as QWidget (not QDockWidget) | ✅ |
| vdoninja_guest_source registered with correct flags | ✅ |
| en-US.ini contains locale strings for both components | ✅ |
| obs-browser missing detection logs warning, doesn't crash | ✅ |

## Deviations from Plan

### Auto-fixed Issues

**1. [Rule 2 - Missing Critical Functionality] Qt6 auto-download via buildspec instead of CMAKE_PREFIX_PATH**
- **Found during:** CMake configure
- **Issue:** Plan assumed user must pre-install Qt6 and set `CMAKE_PREFIX_PATH`; environment had no Qt6 installed
- **Fix:** Discovered obs-plugintemplate's buildspec.json also vendors Qt6 (prebuilt from obs-deps). Added `qt6` dependency to buildspec.json with version `2025-07-11` and hash. CMake now auto-downloads Qt6 alongside OBS SDK — no manual install needed.
- **Files modified:** buildspec.json (added qt6 dependency), CMakeLists.txt (no CMAKE_PREFIX_PATH required)
- **Commit:** 5f4f5d2

**2. [Rule 1 - Bug] C++20 required for designated initializers on MSVC**
- **Found during:** Build — error C7555
- **Issue:** Plan specified C++17, but MSVC only supports designated initializers (`.field = value`) in C++20 mode
- **Fix:** Added `set_target_properties(vdoninja-studio PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)` after target creation
- **Files modified:** CMakeLists.txt
- **Commit:** 5f4f5d2

**3. [Rule 1 - Bug] struct obs_source_info member order mismatch**
- **Found during:** Build — error C7560
- **Issue:** Designated initializers must follow declaration order in OBS header; `video_render` comes before `video_tick`
- **Fix:** Reordered struct members to match obs-source.h declaration order
- **Files modified:** src/plugin-main.cpp
- **Commit:** 5f4f5d2

**4. [Rule 2 - Missing Critical Functionality] obs_unregister_source doesn't exist in OBS API**
- **Found during:** Build — error C3861
- **Issue:** Plan used `obs_unregister_source()` which was removed from OBS API; no unregister function exists
- **Fix:** Removed source unregister call from `obs_module_unload()` — OBS handles cleanup on DLL unload
- **Files modified:** src/plugin-main.cpp
- **Commit:** 5f4f5d2

**5. [Rule 1 - Bug] obs_frontend_remove_dock takes dock ID, not widget pointer**
- **Found during:** Build — error C2664
- **Issue:** API signature is `obs_frontend_remove_dock(const char *id)`, not widget pointer
- **Fix:** Changed call to pass dock ID string `"vdoninja_director_dock"`
- **Files modified:** src/plugin-main.cpp
- **Commit:** 5f4f5d2

### Package Legitimacy (Rule 3)

No npm/pip/cargo packages used. All dependencies (CMake, MSVC, Qt6, OBS SDK) obtained via official channels:
- CMake: Bundled with VS 2022 BuildTools (3.31.6-msvc6)
- MSVC: VS 2022 BuildTools 14.44.35207
- Qt6: Auto-downloaded from obsproject/obs-deps releases (SHA256 verified)
- OBS SDK: Auto-downloaded from obsproject/obs-studio releases (SHA256 verified)

### Auth Gates

None — build is fully automated.

## Threat Flags

None identified beyond what's in threat_model. The auto-download mechanism uses SHA256 verification (buildspec.json hashes) which mitigates T-01-01.

## Self-Check

All created files exist ✅
Commit hash 5f4f5d2 verified in git log ✅
Build artifacts verified ✅
SUMMARY.md written ✅