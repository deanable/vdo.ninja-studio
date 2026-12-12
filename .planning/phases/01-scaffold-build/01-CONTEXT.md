# Phase 1: Scaffold & Build - Context

**Gathered:** 2026-12-12
**Status:** Ready for planning

## Phase Boundary

A working OBS Studio plugin skeleton that compiles against libobs, obs-frontend-api, and Qt6 on Windows (MSVC). It registers a single plugin module that, on load, exposes a visible placeholder DirectorDock (via `obs_frontend_add_dock_by_id`) and a `vdoninja_guest_source` source type (via a trivial placeholder create callback). The plugin detects a missing obs-browser module and degrades gracefully (warn, keep loading) rather than crash. Phase 1's validation is a clean Windows build plus a manual load test confirming the dock and source type appear in the OBS UI and load/unload is crash-free.

## Implementation Decisions

### OBS SDK acquisition
- **D-01:** Link `libobs` and `obs-frontend-api` through CMake `OBS::` imported targets (`find_package(libobs REQUIRED)`, `find_package(obs-frontend-api REQUIRED)` → `OBS::libobs`, `OBS::obs-frontend-api`).
- **D-02:** Do NOT link `obs-browser`. It is an isolated runtime module with no public headers/libs. Interact with it only through standard libobs calls — `obs_source_create("browser_source", ...)` with settings passed via `obs_data_t`.
- **D-03:** Obtain the matching prebuilt obs-deps + libobs SDK via the obs-plugintemplate CMake-preset flow (auto-download, no source build).
- **D-04:** Supply Qt6 (Widgets/Core/Gui) via the official Qt installer + `CMAKE_PREFIX_PATH` (or an equivalent CMake cache var). No vcpkg toolchain.
- **D-05:** Target the latest stable OBS by default; verify the OBS 30.0 floor separately by compiling once against 30.x.

### Platform scope
- **D-06:** Phase 1 is Windows-MSVC-only. Cross-platform CMake guards (APPLE/UNIX branches, Linux .so / macOS .dylib, per-platform SDK download) are deferred to a later phase.
- **D-07:** The spec's "cross-platform compile verification" line is interpreted as: Phase 1 delivers a clean Windows build; verifying Linux/macOS compilation becomes a manual, non-gate note in the plan, not a CI requirement this phase.

### Shell scope
- **D-08:** Single plugin module (one `.dll` + one `.json`) that registers BOTH the source type and the dock from the same `module_load`. No split modules.
- **D-09:** DirectorDock: a real `QDockWidget` subclass with title "VDO.Ninja", a visible placeholder label/frame inside it, registered via `obs_frontend_add_dock_by_id` so it appears under View → Docks. No controls or CEF yet (that is Phase 4).
- **D-10:** `vdoninja_guest_source`: register the source type with full `obs_source_info` (flags `OBS_SOURCE_TYPE_INPUT` and VIDEO | AUDIO | CUSTOM_DRAW | DO_NOT_DUPLICATE, plus name/locale strings) and a trivial `create` callback returning an opaque placeholder. Appears in Sources → New Source; instances are non-functional until Phase 3.
- **D-11:** obs-browser missing: detect at load (probe for the `browser_source` type). If absent, log a clear warning and surface a one-time status message that VDO.Ninja requires obs-browser, then continue loading the rest of the plugin (degrade, don't crash — matches NFR robustness).

### Verification
- **D-12:** Phase 1 validation is a manual load test: copy the built `.dll` + `.json` into a local OBS Studio install's plugins folder; confirm the plugin loads, the dock appears under View → Docks, the source appears under Sources → New Source, and load/unload is crash-free.
- **D-13:** Add a GitHub Actions workflow in Phase 1 (windows-latest) that configures + builds using the template preset's SDK download, so every commit gets a clean-compile signal. The manual OBS-load test stays manual (not a CI gate).

### Claude's Discretion
- Exact CMake preset naming, source file layout under `src/`, and the wording of the obs-browser-missing warning are at Claude's discretion, within the decisions above.
- The placeholder `create` callback's opaque state shape is at Claude's discretion so long as it is safe to create/destroy and leaves a clean hook for Phase 3.

## Canonical References

**Downstream agents MUST read these before planning or implementing.**

### Project spec
- `spec.md` — the canonical project document: architecture (managed CEF + IFrame API, no custom WebRTC), the four components, the director/solo-view URL query-string contracts, and per-phase deliverables.
- `.planning/REQUIREMENTS.md` — FR-1..FR-7 and NFR-1..NFR-3; Phase 1 anchors to the "no crashes / robust edge cases" NFRs.
- `.planning/ROADMAP.md` — the Phase 1 section (goal, deliverables, validation) is the authoritative scope list for this phase.

### External reference
- obs-plugintemplate (https://github.com/obsproject/obs-plugintemplate) — the CMake preset + `OBS::` target pattern to adopt for SDK acquisition and the `browser_source` wrapper approach.

## Existing Code Insights

Greenfield project — no source files, CMakeLists, or codebase maps exist yet. This phase creates the skeleton; there are no reusable assets or established patterns to conform to. Integration points are entirely against the OBS SDK surface named in the decisions above.

## Specific Ideas

- The plugin ships as a single module whose load path is also the obs-browser probe point (D-08 + D-11 overlap): the same `module_load` that registers the dock/source is where the missing-browser warning fires.

## Deferred Ideas

- **Installer/shipping:** the user wants the plugin to eventually be delivered via an installer that places it into the default OBS plugins location. Not a Phase 1 deliverable — record for a later distribution/install phase.
- **Cross-platform CMake guards** (D-06) — revisit in a later phase once the Windows skeleton is proven.
- **VdoBridge message contract + RoomStateManager persistence schema** — Phase 2.
- **Tally & return-feed (mix-minus) audio routing** — Phase 5.

---

*Phase: 1-Scaffold & Build*
*Context gathered: 2026-12-12*
