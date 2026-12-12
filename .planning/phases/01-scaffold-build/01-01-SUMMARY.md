# Phase 1 Wave 1 Summary: CMake Project Setup + Plugin Entry Point

## Artifacts Created/Modified

| File | Status | Notes |
|------|--------|-------|
| `CMakeLists.txt` | Modified | Uses obs-plugintemplate bootstrap, finds libobs/obs-frontend-api/Qt6, adds MODULE library `vdoninja-studio`, links OBS:: targets + Qt6, sets per-target CXX_STANDARD=20 |
| `CMakePresets.json` | Created | Inherits obs-plugintemplate preset, windows-msvc configure preset (VS 17 2022 x64) + windows-msvc-release build preset |
| `buildspec.json` | Created | Defines deps: obs-studio 31.1.1, prebuilt deps 2025-07-11, Qt6 2025-07-11 (auto-downloaded) |
| `cmake/common/bootstrap.cmake` | Created | obs-plugintemplate bootstrap script |
| `cmake/common/*.cmake` | Created | Template helper modules (compilerconfig, defaults, helpers, osconfig, buildspec) |
| `cmake/windows/*.cmake` | Created | Windows-specific compilerconfig, defaults, helpers |
| `src/plugin-main.cpp` | Created | Complete plugin entry point (see below) |
| `data/locale/en-US.ini` | Created | Localization strings for dock name and source name |

## Plugin Entry Point (`src/plugin-main.cpp`)

- **DirectorDock**: `QWidget` subclass (not `QDockWidget` per D-08) with placeholder QLabel
- **vdoninja_guest_source**: `obs_source_info` with flags `OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DO_NOT_DUPLICATE` (D-08)
- **obs_module_load**: Registers dock via `obs_frontend_add_dock_by_id`, registers source via `obs_register_source`
- **obs_module_unload**: Cleans up dock via `obs_frontend_remove_dock("vdoninja_director_dock")` (uses dock id, not widget pointer)
- **obs-browser detection** (D-11): Graceful degradation warning if `obs-browser` module not found

## Deviations from Plan

1. **C++20 per-target instead of global** — Template's `compiler_common.cmake` forces C++17 globally after project() call. Used `set_target_properties(vdoninja-studio PROPERTIES CXX_STANDARD 20)` to override per-target. This allows designated initializers for `obs_source_info`.

2. **Qt6 auto-download via buildspec.json** — The obs-plugintemplate bootstrap downloads and extracts Qt6 2025-07-11 during first configure. Observed ZIP decompression warning (`cmake -E tar: error: ZIP decompression failed (-5)`) but extraction continued and configure succeeded.

3. **Designator order fix** — MSVC requires designated initializers to match struct declaration order. The OBS `obs_source_info` has `video_tick` before `video_render`, so initializer order was swapped accordingly.

4. **obs_unregister_source dropped** — Function doesn't exist in OBS 31.1.1 frontend API. Source unregistration handled automatically by OBS on module unload.

## Build Verification

```bash
cmake --preset windows-msvc-release
cmake --build --preset windows-msvc-release
```

**Result**: SUCCESS — `build/RelWithDebInfo/vdoninja-studio.dll` produced (≈2.1 MB)

### Configure Output Highlights
- OBS Studio 31.1.1 source downloaded and built
- Prebuilt dependencies (2025-07-11) downloaded
- Qt6 2025-07-11 auto-downloaded and extracted (with ZIP warning, continued)
- Warnings: detours detection, Virtual Camera GUID empty (expected for plugin build)
- Plugin Support / UI disabled in OBS configure (expected for plugin-only build)

### Build Output
```
Automatic MOC and UIC for target vdoninja-studio
plugin-main.cpp
mocs_compilation_RelWithDebInfo.cpp
Creating library .../vdoninja-studio.lib and object .../vdoninja-studio.exp
Generating code
vdoninja-studio.vcxproj -> .../RelWithDebInfo/vdoninja-studio.dll
```

## Next Steps (Wave 2)

Wave 2 plan (01-02-PLAN.md): Move `DirectorDock` → `src/ui/`, implement `VdoGuestSource` → `src/sources/`, update `plugin-main.cpp` to use real implementations.