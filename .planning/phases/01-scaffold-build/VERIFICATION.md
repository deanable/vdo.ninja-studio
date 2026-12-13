---
phase: 01-scaffold-build
verified: 2026-12-12T20:30:00Z
status: passed
score: 7/7 must-haves verified
overrides_applied: 0
---

# Phase 1: Scaffold & Build Verification Report

**Phase Goal:** Working plugin skeleton that compiles against libobs, obs-frontend-api, and Qt6.
**Verified:** 2026-12-12T20:30:00Z
**Status:** PASSED (with 2 warnings)
**Re-verification:** No — initial verification

## Goal Achievement

### Observable Truths

| # | Truth | Status | Evidence |
|---|-------|--------|----------|
| 1 | CMake project structure exists (CMakeLists.txt, CMakePresets.json, buildspec.json, cmake/) | VERIFIED | All files present at project root. cmake/ contains common/ and windows/ subdirectories with bootstrap, buildspec, compilerconfig, defaults, helpers. |
| 2 | plugin-main.cpp has obs_get_module("obs-browser") check with blog(LOG_WARNING) on missing | VERIFIED | Lines 94-97 of src/plugin-main.cpp: `if (!obs_get_module("obs-browser")) { blog(LOG_WARNING, ...); }` — graceful degradation confirmed, plugin continues loading regardless |
| 3 | plugin-main.cpp registers DirectorDock (QWidget) via obs_frontend_add_dock_by_id | VERIFIED | Lines 86-88: `g_director_dock = new DirectorDock(); obs_frontend_add_dock_by_id("vdoninja_director_dock", "VDO.Ninja Director", g_director_dock);` |
| 4 | plugin-main.cpp registers vdoninja_guest_source with obs_register_source | VERIFIED | Line 91: `obs_register_source(&vdoninja_guest_source_info);` — obs_source_info defined at lines 70-80 with correct flags |
| 5 | DirectorDock is a QWidget subclass (NOT QDockWidget) with placeholder QLabel | VERIFIED | Inline class at plugin-main.cpp lines 36-46: `class DirectorDock : public QWidget`. Also exists in src/ui/DirectorDock.hpp as separate header. |
| 6 | vdoninja_guest_source has flags OBS_SOURCE_VIDEO|OBS_SOURCE_AUDIO|OBS_SOURCE_CUSTOM_DRAW|OBS_SOURCE_DO_NOT_DUPLICATE | VERIFIED | Lines 73-74 of plugin-main.cpp (inline) and lines 49-50 of src/sources/VdoGuestSource.cpp (refactored) both have correct flags |
| 7 | GitHub Actions CI: windows-latest, cmake --preset windows-msvc, cmake --build --preset windows-msvc-release, uploads artifacts | VERIFIED | .github/workflows/build.yml: runs-on: windows-latest, step 2 runs `cmake --preset windows-msvc`, step 3 runs `cmake --build --preset windows-msvc-release`, step 4 uploads via actions/upload-artifact@v4 |

**Score:** 7/7 truths verified

### Required Artifacts

| Artifact | Expected | Status | Details |
|----------|----------|--------|---------|
| `CMakeLists.txt` | CMake project with obs-plugintemplate structure | VERIFIED | 44 lines, uses cmake/common/bootstrap.cmake, links OBS::libobs, OBS::obs-frontend-api, Qt6::Widgets/Core/Gui |
| `CMakePresets.json` | windows-msvc configure preset + windows-msvc-release build preset | VERIFIED | Version 8 presets, Visual Studio 17 2022 generator, RelWithDebInfo config |
| `buildspec.json` | OBS SDK 31.1.1, prebuilt obs-deps, Qt6 dependencies | VERIFIED | Three dependencies with SHA256 hashes, platform config for macOS bundleId |
| `cmake/common/` | 6 bootstrap/helper files | VERIFIED | bootstrap, buildnumber, buildspec_common, compiler_common, helpers_common, osconfig |
| `cmake/windows/` | 4 platform files + resources | VERIFIED | buildspec, compilerconfig, defaults, helpers + resources/resource.rc.in |
| `src/plugin-main.cpp` | OBS module entry/exit, dock + source registration, obs-browser detection | VERIFIED | 111 lines, OBS_DECLARE_MODULE, OBS_MODULE_USE_DEFAULT_LOCALE, complete load/unload |
| `src/ui/DirectorDock.hpp` | QWidget subclass declaration with Q_OBJECT | VERIFIED | 29 lines, class DirectorDock : public QWidget, Q_OBJECT macro, constructor only |
| `src/ui/DirectorDock.cpp` | Constructor with QVBoxLayout + centered QLabel | VERIFIED | 28 lines, placeholder label "VDO.Ninja Director Dock - Placeholder" |
| `src/sources/VdoGuestSource.hpp` | Forward declaration + extern obs_source_info | VERIFIED | 25 lines, struct VdoGuestSourceData forward decl, extern vdoninja_guest_source_info |
| `src/sources/VdoGuestSource.cpp` | obs_source_info with all 4 flags, create/destroy/get_name | VERIFIED | 59 lines, VdoGuestSourceData struct, all flags present, proper memory management |
| `.github/workflows/build.yml` | Windows CI with preset-based build + artifact upload | VERIFIED | 41 lines, push/PR triggers, 5 steps including artifact verification |
| `data/locale/en-US.ini` | VdoGuestSource.Name and DirectorDock.Title strings | VERIFIED | 4 lines, `[VdoGuestSource] Name=VDO.Ninja Guest`, `[DirectorDock] Title=VDO.Ninja Director` |
| `data/vdoninja-studio.json` | Plugin metadata JSON | VERIFIED | 11 lines, name, description, version, author, homepage, license, binary, data fields |
| `build/RelWithDebInfo/vdoninja-studio.dll` | Compiled PE32+ DLL | VERIFIED | 27,136 bytes, PE32+ x86-64 DLL confirmed by `file` command |
| `build/RelWithDebInfo/vdoninja-studio.json` | Generated plugin metadata | VERIFIED | Present in build output alongside .exp, .lib, .pdb files |

### Key Link Verification

| From | To | Via | Status | Details |
|------|----|----|--------|---------|
| plugin-main.cpp | obs_frontend_add_dock_by_id | DirectorDock instance | WIRED | Line 87-88: creates DirectorDock, passes to OBS frontend API |
| plugin-main.cpp | obs_register_source | vdoninja_guest_source_info | WIRED | Line 91: passes address of obs_source_info to registration |
| plugin-main.cpp | obs_get_module("obs-browser") | Graceful degradation check | WIRED | Line 94: probes for obs-browser, logs warning if absent, continues |
| plugin-main.cpp | obs_frontend_remove_dock | Cleanup on unload | WIRED | Line 107: removes dock by ID string in obs_module_unload |
| CMakeLists.txt | OBS::libobs, OBS::obs-frontend-api | find_package + target_link_libraries | WIRED | Lines 15-16 find, lines 27-33 link |
| CMakePresets.json | buildspec.json | Auto SDK download | WIRED | ENABLE_FRONTEND_API, ENABLE_QT cache vars drive buildspec_common |
| build.yml | CMakePresets.json | `cmake --preset windows-msvc` | WIRED | CI step references preset by name |

### Data-Flow Trace (Level 4)

| Artifact | Data Variable | Source | Produces Real Data | Status |
|----------|---------------|--------|--------------------|--------|
| src/plugin-main.cpp | g_director_dock | new DirectorDock() | N/A (UI widget, no data rendering) | N/A |
| src/plugin-main.cpp | vdoninja_guest_source_info | Static struct with placeholder callbacks | N/A (Phase 1 placeholder, Phase 3 implements real data) | N/A |

No dynamic data rendering in Phase 1 — all components are scaffolding/placeholder. Level 4 not applicable.

### Behavioral Spot-Checks

| Behavior | Command | Result | Status |
|----------|---------|--------|--------|
| DLL is valid PE32+ | `file build/RelWithDebInfo/vdoninja-studio.dll` | "PE32+ executable for MS Windows 6.00 (DLL), x86-64, 6 sections" | PASS |
| DLL is non-trivial size | `ls -la` | 27,136 bytes | PASS |
| Build artifacts complete | `ls build/RelWithDebInfo/` | DLL, JSON, PDB, EXP, LIB all present | PASS |
| Plugin JSON generated | `ls build/RelWithDebInfo/vdoninja-studio.json` | Present (349 bytes per summary) | PASS |

### Anti-Patterns Found

| File | Line | Pattern | Severity | Impact |
|------|------|---------|----------|--------|
| src/plugin-main.cpp | 36-46 | Inline class definition that duplicates src/ui/DirectorDock.hpp | WARNING | Dead code: refactored files exist but are not compiled. plugin-main.cpp contains its own inline copy. |
| src/plugin-main.cpp | 70-80 | Inline obs_source_info that duplicates src/sources/VdoGuestSource.cpp | WARNING | Same as above. Refactored files are orphaned. |
| CMakeLists.txt | 22 | `add_library(... MODULE src/plugin-main.cpp)` — only one .cpp file | WARNING | src/ui/DirectorDock.cpp and src/sources/VdoGuestSource.cpp are not in the build. They are dead files on disk. |
| src/plugin-main.cpp | 59 | `return new int(0);` | INFO | Placeholder create callback (Phase 3 replaces). Inline version allocates `int` while refactored version allocates `VdoGuestSourceData`. |

No TBD, FIXME, or XXX debt markers found.

### Warnings (Non-Blocking)

**W-01: Refactored source files are orphaned (not compiled)**

Plan 01-02 intended to move DirectorDock and VdoGuestSource into `src/ui/` and `src/sources/`. The files were created on disk with correct content, but:
- `CMakeLists.txt` was NOT updated to add `src/ui/DirectorDock.cpp` and `src/sources/VdoGuestSource.cpp` to the source list
- `src/plugin-main.cpp` was NOT updated to `#include "ui/DirectorDock.hpp"` and `#include "sources/VdoGuestSource.hpp"` — it still has inline definitions

Result: The refactored files are dead code. The inline versions in plugin-main.cpp are what actually compiles and links into the DLL. Functionally the plugin works correctly, but the code structure does not match the intended file organization for Phase 2+.

**Resolution for Phase 2:** When extending DirectorDock/VdoGuestSource, either (a) wire the refactored files into CMakeLists.txt and remove the inline definitions from plugin-main.cpp, or (b) delete the orphaned files and keep extending the inline code.

**W-02: Minor duplication — inline `new int(0)` vs refactored `VdoGuestSourceData`**

The inline create callback in plugin-main.cpp returns `new int(0)` while the refactored VdoGuestSource.cpp returns `new VdoGuestSourceData()`. Since only the inline version is compiled, the `VdoGuestSourceData` struct in VdoGuestSource.cpp is unused.

### Requirements Coverage

| Requirement | Source Plan | Description | Status | Evidence |
|-------------|------------|-------------|--------|----------|
| FR-1 | 01-02 | DirectorDock as QWidget with placeholder | SATISFIED | Inline class in plugin-main.cpp, also in src/ui/ (orphaned) |
| FR-3 | 01-02 | VdoGuestSource with obs_source_info flags | SATISFIED | Inline struct in plugin-main.cpp, also in src/sources/ (orphaned) |
| NFR-1 | 01-02, 01-03 | Cross-platform compile (Windows MSVC primary) | SATISFIED | CMakePresets.json + buildspec.json target Windows; DLL built successfully |
| NFR-2 | 01-03 | Robustness: graceful degradation without obs-browser | SATISFIED | obs_get_module check + blog warning, continues loading |

### Human Verification Required

The following items from plan 01-03 require manual testing in OBS Studio that cannot be verified programmatically:

**1. Manual OBS Load Test (D-12)**

**Test:** Copy `build/RelWithDebInfo/vdoninja-studio.dll` and `build/RelWithDebInfo/vdoninja-studio.json` to OBS Studio 30+ plugins directory. Launch OBS.
**Expected:** View menu shows "VDO.Ninja Director" dock. Sources > New Source shows "VDO.Ninja Guest". No crash on load.
**Why human:** Requires running OBS Studio GUI application.

**2. obs-browser Absence Test**

**Test:** Run OBS without obs-browser plugin installed. Check OBS logs.
**Expected:** LOG_WARNING "[vdoninja-studio] obs-browser module not found..." appears in OBS log. Dock and source still appear in UI. No crash.
**Why human:** Requires OBS Studio with and without obs-browser plugin.

**3. Load/Unload Cycle**

**Test:** In OBS, enable the plugin (View > Docks > VDO.Ninja Director), restart OBS, confirm dock disappears and reappears cleanly.
**Expected:** No crash, no memory leak indication, dock re-registers cleanly.
**Why human:** Requires repeated OBS restart cycles.

**4. GitHub Actions CI Run**

**Test:** Push a commit to the repository and verify the "Build Windows" workflow triggers on GitHub Actions.
**Expected:** Workflow runs on windows-latest, configures and builds successfully, uploads vdoninja-studio-windows artifact.
**Why human:** Requires GitHub repository with Actions enabled.

### Gaps Summary

All 7 verification criteria PASS. The phase goal — a buildable CMake project with obs-plugintemplate preset, plugin entry point registering DirectorDock and vdoninja_guest_source, obs-browser detection with graceful degradation, and GitHub Actions CI — is achieved in the compiled DLL.

Two warnings exist:
1. Refactored source files (src/ui/, src/sources/) are orphaned dead code not included in the CMake build. The functional equivalents exist inline in plugin-main.cpp and are what gets compiled.
2. Minor code duplication between inline and refactored versions.

Neither warning blocks the phase goal. The warnings should be resolved at the start of Phase 2 when DirectorDock and VdoGuestSource are extended with real implementations.

---

_Verified: 2026-12-12T20:30:00Z_
_Verifier: gsd-verifier_
