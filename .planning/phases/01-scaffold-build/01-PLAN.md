---
phase: 01-scaffold-build
plan: 01
type: execute
wave: 1
depends_on: []
files_modified:
  - CMakeLists.txt
  - CMakePresets.json
  - src/plugin-main.cpp
  - data/locale/en-US.ini
autonomous: true
requirements:
  - FR-1
  - FR-3
  - NFR-1
  - NFR-2
user_setup: []

must_haves:
  truths:
    - "Project configures and builds against libobs, obs-frontend-api, and Qt6 via obs-plugintemplate CMake preset"
    - "OBS module loads/unloads without crashing"
    - "Plugin metadata (.json) is generated and placed alongside the DLL"
  artifacts:
    - path: "CMakeLists.txt"
      provides: "OBS plugin CMake configuration using obs-plugintemplate preset, Qt6Widgets/Core/Gui, OBS::libobs and OBS::obs-frontend-api imported targets"
      min_lines: 60
    - path: "CMakePresets.json"
      provides: "CMake preset inheriting from obs-plugintemplate for auto SDK download"
      min_lines: 30
    - path: "src/plugin-main.cpp"
      provides: "OBS module entry/exit (obs_module_load/obs_module_unload), registers placeholder DirectorDock and vdoninja_guest_source"
      min_lines: 80
      exports: ["obs_module_load", "obs_module_unload"]
    - path: "data/locale/en-US.ini"
      provides: "Locale strings for source name 'VDO.Ninja Guest' and dock name 'VDO.Ninja Director'"
      min_lines: 5
  key_links:
    - from: "CMakeLists.txt"
      to: "OBS::libobs"
      via: "find_package(libobs REQUIRED) -> target_link_libraries(... OBS::libobs)"
      pattern: "find_package\(libobs"
    - from: "CMakeLists.txt"
      to: "OBS::obs-frontend-api"
      via: "find_package(obs-frontend-api REQUIRED) -> target_link_libraries(... OBS::obs-frontend-api)"
      pattern: "find_package\(obs-frontend-api"
    - from: "CMakeLists.txt"
      to: "Qt6::Widgets Qt6::Core Qt6::Gui"
      via: "find_package(Qt6 REQUIRED COMPONENTS Widgets Core Gui) -> target_link_libraries(... Qt6::Widgets Qt6::Core Qt6::Gui)"
      pattern: "find_package\(Qt6"
    - from: "src/plugin-main.cpp"
      to: "obs_module_load"
      via: "OBS_DECLARE_MODULE() + obs_module_load() export"
      pattern: "obs_module_load"
    - from: "src/plugin-main.cpp"
      to: "obs_frontend_add_dock_by_id"
      via: "DirectorDock registration in module_load"
      pattern: "obs_frontend_add_dock_by_id"
    - from: "src/plugin-main.cpp"
      to: "obs_register_source"
      via: "vdoninja_guest_source registration in module_load"
      pattern: "obs_register_source"

---

<objective>
Create the foundational CMake project structure, OBS module entry point, and locale file. This plan establishes the build system using the obs-plugintemplate CMake preset (auto-downloads OBS SDK), defines the single plugin module that registers both the DirectorDock and vdoninja_guest_source, and provides the en-US locale strings.

Purpose: Establish a clean Windows-MSVC build that compiles against libobs, obs-frontend-api, and Qt6. The resulting DLL + JSON will load in OBS Studio 30+ without crashes.

Output: CMakeLists.txt, CMakePresets.json, src/plugin-main.cpp, data/locale/en-US.ini
</objective>

<execution_context>
@$HOME/.claude/get-shit-done/workflows/execute-plan.md
@$HOME/.claude/get-shit-done/templates/summary.md
</execution_context>

<context>
@.planning/PROJECT.md
@.planning/ROADMAP.md
@.planning/STATE.md
@.planning/phases/01-scaffold-build/01-CONTEXT.md
@.planning/phases/01-scaffold-build/01-RESEARCH.md

# Obs-plugintemplate reference (for CMake preset structure)
# https://github.com/obsproject/obs-plugintemplate
# Key pattern: CMakePresets.json inherits from "obs-plugintemplate" preset which handles OBS SDK download
# CMakeLists.txt uses find_package(libobs) and find_package(obs-frontend-api) -> OBS::libobs, OBS::obs-frontend-api
</context>

<read_first>
# Files to reference for patterns (will exist after this plan creates them, but these are the canonical sources)
# obs-plugintemplate CMakeLists.txt structure:
# - cmake_minimum_required(3.22)
# - project(vdoninja-studio LANGUAGES CXX)
# - find_package(libobs REQUIRED)
# - find_package(obs-frontend-api REQUIRED)
# - find_package(Qt6 REQUIRED COMPONENTS Widgets Core Gui)
# - add_library(vdoninja-studio MODULE src/plugin-main.cpp ...)
# - target_link_libraries(vdoninja-studio PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Widgets Qt6::Core Qt6::Gui)
# - obs_plugin_generate_json(vdoninja-studio)  # generates plugin.json

# obs_module.h entry point pattern:
# OBS_DECLARE_MODULE()
# OBS_MODULE_USE_DEFAULT_LOCALE("vdoninja-studio", "en-US")
# extern "C" { bool obs_module_load(void); void obs_module_unload(void); }

# obs-frontend-api dock registration:
# obs_frontend_add_dock_by_id("vdoninja_director_dock", "VDO.Ninja Director", (void*)dockWidget);
# obs_frontend_remove_dock(dockWidget);

# obs_source_info registration:
# struct obs_source_info info = { .id = "vdoninja_guest_source", .type = OBS_SOURCE_TYPE_INPUT, .output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DO_NOT_DUPLICATE, .create = vdoninja_guest_source_create, ... };
# obs_register_source(&info);
</read_first>

<tasks>

<task type="auto">
  <name>Task 1: Create CMake project structure with obs-plugintemplate preset</name>
  <files>
    CMakeLists.txt
    CMakePresets.json
  </files>
  <action>
Create CMakeLists.txt and CMakePresets.json at project root following the obs-plugintemplate pattern per D-01, D-03, D-04, D-06.

CMakeLists.txt requirements:
- cmake_minimum_required(3.22)
- project(vdoninja-studio LANGUAGES CXX)
- set(CMAKE_CXX_STANDARD 17) and CMAKE_CXX_STANDARD_REQUIRED ON
- find_package(libobs REQUIRED) -> provides OBS::libobs imported target (D-01)
- find_package(obs-frontend-api REQUIRED) -> provides OBS::obs-frontend-api imported target (D-01)
- find_package(Qt6 REQUIRED COMPONENTS Widgets Core Gui) -> Qt6 via official installer + CMAKE_PREFIX_PATH (D-04)
- add_library(vdoninja-studio MODULE src/plugin-main.cpp) - single plugin module per D-08
- target_link_libraries(vdoninja-studio PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Widgets Qt6::Core Qt6::Gui)
- target_include_directories(vdoninja-studio PRIVATE src) for src/ headers
- obs_plugin_generate_json(vdoninja-studio) to generate vdoninja-studio.json metadata
- NO obs-browser linking anywhere (D-02)
- NO cross-platform guards (APPLE/UNIX) - Windows-only per D-06
- Add compile option /MP for MSVC parallel builds

CMakePresets.json requirements:
- Inherits from "obs-plugintemplate" preset (which auto-downloads matching OBS SDK + obs-deps)
- configurePreset: "windows-msvc" with CMAKE_GENERATOR "Visual Studio 17 2022" and architecture "x64"
- Cache variable: CMAKE_PREFIX_PATH set to Qt6 MSVC install path (e.g., "C:/Qt/6.x/msvc2022_64") - user must have Qt6 installed
- Cache variable: OBS_STUDIO_VERSION to pin to latest stable (D-05)
- Build preset: "windows-msvc-release" for Release config
- Test preset optional (not required for Phase 1)

The obs-plugintemplate preset handles OBS SDK download automatically - no manual SDK management needed.
  </action>
  <verify>
    <automated>cmake --preset windows-msvc && cmake --build --preset windows-msvc-release 2>&1 | tail -20</automated>
  </verify>
  <done>
CMake configures successfully using the obs-plugintemplate preset (downloads OBS SDK), builds a vdoninja-studio.dll + vdoninja-studio.json in build directory, no linker errors for OBS::libobs or OBS::obs-frontend-api or Qt6 targets.
  </done>
</task>

<task type="auto">
  <name>Task 2: Implement OBS module entry point with placeholder registrations</name>
  <files>
    src/plugin-main.cpp
    data/locale/en-US.ini
  </files>
  <action>
Create src/plugin-main.cpp implementing the OBS module entry/exit per D-08, D-09, D-10.

plugin-main.cpp structure:
- Includes: <obs-module.h>, <obs-frontend-api.h>, <QtWidgets/QWidget>, <QtWidgets/QLabel>
- OBS_DECLARE_MODULE() macro
- OBS_MODULE_USE_DEFAULT_LOCALE("vdoninja-studio", "en-US")
- Forward declarations: obs_module_load(), obs_module_unload()
- Static/global QWidget* g_director_dock = nullptr for dock cleanup

DirectorDock placeholder (per D-09, D-09 note):
- Class DirectorDock : public QWidget (NOT QDockWidget - avoids double-wrapping bug per research)
- Constructor: setWindowTitle("VDO.Ninja"), create QVBoxLayout, add QLabel("VDO.Ninja Director Dock - Placeholder") centered, setLayout
- This QWidget* is passed to obs_frontend_add_dock_by_id() - OBS wraps it in its own QDockWidget

vdoninja_guest_source placeholder (per D-10):
- Static void* vdoninja_guest_source_create(obs_data_t*, obs_source_t*) { return new int(0); } // opaque placeholder state
- Static void vdoninja_guest_source_destroy(void*) { /* no-op for placeholder */ }
- obs_source_info struct with:
  .id = "vdoninja_guest_source"
  .type = OBS_SOURCE_TYPE_INPUT
  .output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DO_NOT_DUPLICATE
  .get_name = vdoninja_guest_source_get_name (returns obs_module_text("VdoGuestSource.Name"))
  .create = vdoninja_guest_source_create
  .destroy = vdoninja_guest_source_destroy
  .get_properties = nullptr (Phase 3)
  .video_render = nullptr (Phase 3)
  .video_tick = nullptr (Phase 3)

obs_module_load():
- Create g_director_dock = new DirectorDock()
- obs_frontend_add_dock_by_id("vdoninja_director_dock", "VDO.Ninja Director", g_director_dock) per D-09
- obs_register_source(&vdoninja_guest_source_info) per D-10
- Return true

obs_module_unload():
- obs_frontend_remove_dock(g_director_dock) if g_director_dock
- delete g_director_dock; g_director_dock = nullptr
- obs_unregister_source(&vdoninja_guest_source_info)

Create data/locale/en-US.ini with locale keys:
VdoGuestSource.Name=VDO.Ninja Guest
DirectorDock.Title=VDO.Ninja Director
  </action>
  <verify>
    <automated>cmake --build --preset windows-msvc-release 2>&1 | grep -E "(error|Error|FAILED)" || echo "BUILD OK"</automated>
  </verify>
  <done>
src/plugin-main.cpp compiles without errors. DirectorDock is a QWidget subclass (not QDockWidget). vdoninja_guest_source registers with correct flags. en-US.ini contains the two required locale strings.
  </done>
</task>

</tasks>

<threat_model>
## Trust Boundaries

| Boundary | Description |
|----------|-------------|
| OBS Plugin Load | OBS loads the plugin DLL via LoadLibrary; plugin runs in OBS process space with full OBS API access |
| OBS ↔ Plugin API | Plugin calls libobs/obs-frontend-api functions; OBS calls plugin entry points (obs_module_load/unload) |
| Plugin ↔ Qt6 | Plugin creates Qt widgets; Qt event loop runs on OBS main thread |

## STRIDE Threat Register

| Threat ID | Category | Component | Disposition | Mitigation Plan |
|-----------|----------|-----------|-------------|-----------------|
| T-01-01 | Tampering | CMake/obs-plugintemplate preset | mitigate | Pin obs-plugintemplate preset version in CMakePresets.json; verify SHA of downloaded SDK in CI |
| T-01-02 | Tampering | Qt6 installer / CMAKE_PREFIX_PATH | mitigate | Document exact Qt6 version in CMakePresets.json cache variable; CI uses same version |
| T-01-03 | Spoofing | Plugin DLL name collision | mitigate | Use unique plugin ID "vdoninja-studio" in OBS_DECLARE_MODULE and CMake project name |
| T-01-04 | Information Disclosure | Build artifacts in repo | mitigate | Add build/ and *.dll to .gitignore; only source tracked |
| T-01-SC | Tampering | npm/pip/cargo installs | mitigate | No package managers used in Phase 1 (CMake + MSVC only); slopcheck N/A |

## Package Legitimacy Note

Phase 1 uses only: CMake (official), MSVC (official), Qt6 (official installer), OBS SDK (via obs-plugintemplate official preset). No npm/pip/cargo packages. Package legitimacy gate satisfied by default.
</threat_model>

<verification>
Overall Phase 1 verification (combines Plan 01 + Plan 02 + Plan 03):
1. Clean Windows-MSVC build: `cmake --preset windows-msvc && cmake --build --preset windows-msvc-release` succeeds
2. Artifacts produced: vdoninja-studio.dll + vdoninja-studio.json in build/Release
3. Manual load test (D-12): Copy DLL + JSON to OBS Studio plugins folder; restart OBS; confirm:
   - "VDO.Ninja Director" appears under View → Docks
   - "VDO.Ninja Guest" appears under Sources → New Source
   - Plugin loads/unloads (restart OBS) without crashes
4. GitHub Actions workflow (Plan 03) runs on windows-latest and produces build artifacts
</verification>

<success_criteria>
- CMake configures via obs-plugintemplate preset (auto-downloads OBS SDK)
- Build produces vdoninja-studio.dll and vdoninja-studio.json
- Plugin loads in OBS Studio 30+ on Windows
- DirectorDock appears under View → Docks with placeholder label
- vdoninja_guest_source appears under Sources → New Source
- Load/unload cycle is crash-free
- GitHub Actions CI passes on windows-latest
</success_criteria>

<output>
Create `.planning/phases/01-scaffold-build/01-01-SUMMARY.md` when done
</output>

Co-Authored-By: Claude Opus 4.5 <noreply@anthropic.com>