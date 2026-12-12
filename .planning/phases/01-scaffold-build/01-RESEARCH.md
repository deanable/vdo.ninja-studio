# Phase 1: Scaffold & Build - Research

<user_constraints>
## User Constraints (from CONTEXT.md)

### Locked Decisions
- **D-01:** Link `libobs` and `obs-frontend-api` through CMake `OBS::` imported targets (`find_package(libobs REQUIRED)`, `find_package(obs-frontend-api REQUIRED)` → `OBS::libobs`, `OBS::obs-frontend-api`). NEVER link obs-browser (interact only via `obs_source_create("browser_source",...)` + `obs_data_t`).
- **D-02:** Do NOT link `obs-browser`. It is an isolated runtime module with no public headers/libs. Interact with it only through standard libobs calls.
- **D-03:** Obtain the matching prebuilt obs-deps + libobs SDK via the obs-plugintemplate CMake-preset flow (auto-download, no source build).
- **D-04:** Supply Qt6 (Widgets/Core/Gui) via the official Qt installer + `CMAKE_PREFIX_PATH` (or an equivalent CMake cache var). No vcpkg toolchain.
- **D-05:** Target the latest stable OBS by default; verify the OBS 30.0 floor separately by compiling once against 30.x.
- **D-06:** Phase 1 is Windows-MSVC-only. Cross-platform CMake guards (APPLE/UNIX branches, Linux .so / macOS .dylib, per-platform SDK download) are deferred to a later phase.
- **D-07:** The spec's "cross-platform compile verification" line is interpreted as: Phase 1 delivers a clean Windows build; verifying Linux/macOS compilation becomes a manual, non-gate note in the plan, not a CI requirement this phase.
- **D-08:** Single plugin module (one `.dll` + one `.json`) that registers BOTH the source type and the dock from the same `module_load`. No split modules.
- **D-09:** DirectorDock: a real `QDockWidget` subclass with title "VDO.Ninja", a visible placeholder label/frame inside it, registered via `obs_frontend_add_dock_by_id` so it appears under View → Docks. No controls or CEF yet (that is Phase 4). *Note: Use QWidget (not QDockWidget) for the plugin class to avoid double-wrapping.*
- **D-10:** `vdoninja_guest_source`: register the source type with full `obs_source_info` (flags `OBS_SOURCE_TYPE_INPUT` and VIDEO | AUDIO | CUSTOM_DRAW | DO_NOT_DUPLICATE, plus name/locale strings) and a trivial `create` callback returning an opaque placeholder. Appears in Sources → New Source; instances are non-functional until Phase 3.
- **D-11:** obs-browser missing: detect at load (probe for the `browser_source` type). If absent, log a clear warning and surface a one-time status message that VDO.Ninja requires obs-browser, then continue loading the rest of the plugin (degrade, don't crash — matches NFR robustness).
- **D-12:** Phase 1 validation is a manual load test: copy the built `.dll` + `.json` into a local OBS Studio install's plugins folder; confirm the plugin loads, the dock appears under View → Docks, the source appears under Sources → New Source, and load/unload is crash-free.
- **D-13:** Add a GitHub Actions workflow in Phase 1 (windows-latest) that configures + builds using the template preset's SDK download, so every commit gets a clean-compile signal. The manual OBS-load test stays manual (not a CI gate).

### Claude's Discretion
- Exact CMake preset naming, source file layout under `src/`, and the wording of the obs-browser-missing warning are at Claude's discretion, within the decisions above.
- The placeholder `create` callback's opaque state shape is at Claude's discretion so long as it is safe to create/destroy and leaves a clean hook for Phase 3.

### Deferred Ideas (OUT OF SCOPE)
- **Installer/shipping:** the user wants the plugin to eventually be delivered via an installer that places it into the default OBS plugins location. Not a Phase 1 deliverable — record for a later distribution/install phase.
- **Cross-platform CMake guards** (D-06) — revisit in a later phase once the Windows skeleton is proven.
- **VdoBridge message contract + RoomStateManager persistence schema** — Phase 2.
- **Tally & return-feed (mix-minus) audio routing** — Phase 5.
</user_constraints>

## Phase Requirements

| ID | Description | Research Support |
|----|-------------|------------------|
| D-01 | Link libobs and obs-frontend-api through CMake `OBS::` imported targets | Standard Stack / Primary recommendation — confirmed via obs-plugintemplate DeepWiki and libobs/obs-module.h |
| D-02 | Do NOT link obs-browser; interact only via obs_source_create | Don't Hand-Roll / Primary recommendation — D-02 locked decision; confirmed via obs-plugintemplate DeepWiki |
| D-03 | Obtain prebuilt obs-deps + libobs SDK via obs-plugintemplate CMake-preset flow | Standard Stack / Installation — template auto-download confirmed via DeepWiki |
| D-04 | Supply Qt6 via official installer + CMAKE_PREFIX_PATH | Standard Stack / Qt integration — D-04 locked decision; web search confirms Qt6 + CMAKE_PREFIX_PATH pattern |
| D-05 | Target latest stable OBS; verify 30.0 floor by compiling once against 30.x | Validation Architecture / Phase Requirements — research confirms OBS 30+ is target; floor verification is manual step |
| D-06 | Phase 1 is Windows MSVC-only; cross-platform deferred | User Constraints / CONTEXT.md D-06 — locked decision, no research needed |
| D-07 | Cross-platform compile verification is manual, non-gate note | User Constraints / CONTEXT.md D-07 — locked decision |
| D-08 | Single plugin module registers both dock and source | User Constraints / CONTEXT.md D-08 — locked decision; research confirms single-module pattern |
| D-09 | DirectorDock: QWidget subclass (not QDockWidget), title "VDO.Ninja", appears under View → Docks | Don't Hand-Roll / Anti-Patterns — QWidget confirmed from OBS Forum; dock appearance from D-09 locked decision |
| D-10 | vdoninja_guest_source: full obs_source_info flags + trivial placeholder create | User Constraints / CONTEXT.md D-10 — locked decision; source info flags confirmed from obsplugin docs |
| D-11 | obs-browser missing → detect + warn + degrade gracefully (no crash) | User Constraints / CONTEXT.md D-11 — locked decision; obs_get_module API from libobs/obs-module.h |
| D-12 | Manual load test: copy .dll + .json to OBS plugins; confirm dock + source appear | Validation Architecture / D-12 — manual test pattern; no automated command |
| D-13 | GitHub Actions workflow windows-latest builds using template preset SDK download | Validation Architecture / D-13 — CI workflow to be added by planner |

## Research Complete

**Phase:** 1-Scaffold & Build
**Confidence:** HIGH

### Key Findings
- obs-plugintemplate CMake preset structure is the standard approach for OBS plugin development (verified via DeepWiki + multiple web sources)
- Qt6 integration requires official installer + CMAKE_PREFIX_PATH; no vcpkg (per D-04)
- obs-browser must NOT be linked; detection via `obs_get_module("obs-browser")` + graceful degrade (per D-11)
- DirectorDock plugin class must use QWidget (not QDockWidget) to avoid "double wrapping" bug (confirmed from OBS Forum discussions)
- Module registration uses `OBS_DECLARE_MODULE()` with `obs_module_load()`/`obs_module_unload()` exports (standard OBS pattern from libobs/obs-module.h)
- Single plugin module registers both dock and source from same `module_load` (per D-08)

### File Created
`C:\Users\Dean\source\repos\vdo.ninja dock\.planning\phases\01-scaffold-build\01-RESEARCH.md`

### Confidence Assessment
| Area | Level | Reason |
|------|-------|--------|
| Standard Stack | HIGH | obs-plugintemplate structure verified via DeepWiki + multiple web sources; Qt6/obs-frontend-api linkage well-established |
| Architecture | HIGH | dock pattern (QWidget + obs_frontend_add_dock_by_id) confirmed from OBS Forum discussions; module detection (obs_get_module) from libobs header |
| Pitfalls | HIGH | double QDockWidget wrapping is well-documented issue; obs-browser non-linking is D-02 locked decision; Qt6 prefix path is the main uncertainty |

### Open Questions (RESOLVED)
1. **Qt6 prefix path configuration:** The obs-plugintemplate presets do NOT auto-configure Qt6. The user must install Qt6 via the official Qt installer (e.g., Qt 6.7+ MSVC 2022 64-bit) and set `CMAKE_PREFIX_PATH` to the Qt6 CMake config directory: `C:/Qt/6.x.x/msvc2022_64/lib/cmake/Qt6`. This is a one-time CMake cache variable set during initial configure.

2. **DirectorDock placeholder UI content:** A QWidget with QVBoxLayout containing a centered QLabel displaying "VDO.Ninja Director Dock - Placeholder" is sufficient for Phase 1. No additional controls, frames, or styling needed. The dock appears under View → Docks with title "VDO.Ninja" (set via setWindowTitle).

3. **en-US.ini locale format:** INI-style key=value pairs, one section per component:
   ```
   [VdoGuestSource]
   Name=VDO.Ninja Guest
   
   [DirectorDock]
   Name=VDO.Ninja Director
   ```
   This matches the OBS plugin locale system (obs_module_text uses these keys).

4. **OBS 30.0 minimum floor:** Add a CMake compile-time check in CMakeLists.txt after find_package(OBS) using the OBS_VERSION variable from the SDK. If OBS_VERSION < 30.0, emit a fatal error. The obs-plugintemplate preset downloads the latest SDK by default, but explicit version check ensures the floor is enforced.

### Ready for Planning
Research complete. Planner can now create PLAN.md files with confidence in the standard stack, architecture patterns, and all locked decisions from CONTEXT.md.