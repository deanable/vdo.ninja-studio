---
phase: 02-cef-bridge-room-state
plan: 02
subsystem: vdo-bridge
tags: [cef, bridge, browser-source, postmessage, vdo.ninja, director]
dependency_graph:
  requires: [02-01]
  provides: [VdoBridge, DirectorConfig, iframe-event-handling]
  affects: [plugin-main.cpp, CMakeLists.txt]
tech_stack:
  added:
    - nlohmann/json.hpp (via obs-deps)
  patterns:
    - obs_source_create_private for hidden browser_source
    - proc_handler_call execute_js for postMessage injection
    - Singleton VdoBridge with RoomStateManager dependency
key_files:
  created:
    - src/core/VdoBridge.hpp (133 lines)
    - src/core/VdoBridge.cpp (434 lines)
  modified:
    - CMakeLists.txt (added nlohmann/json include path)
    - src/plugin-main.cpp (wire VdoBridge lifecycle)
decisions:
  - Use obs_source_create_private with CSS display:none for hidden Director bridge
  - postMessage listener validates e.source === iframe.contentWindow AND e.origin === iframe.origin
  - 32-char random hex API key per session, masked in logs
  - All params lowercase in Director URL (director, password, cleanoutput, api)
  - control_level=0 for security (no OBS API access from CEF)
  - Blog logging (OBS native) instead of spdlog for consistency
metrics:
  duration: "~45 minutes"
  completed_date: "2026-12-13"
  files_changed: 4
  lines_added: 527
  lines_removed: 332
---

# Phase 02 Plan 02: VdoBridge CEF Integration Summary

**One-liner:** VdoBridge CEF integration with private browser_source for VDO.Ninja Director page, postMessage iframe bridge with origin validation, and RoomStateManager event dispatch.

## Implementation Overview

This plan implemented the core VdoBridge class that creates a private `browser_source` to load the VDO.Ninja Director page and communicates with it via postMessage through obs-browser's `execute_js` proc handler.

## Key Deliverables

### VdoBridge.hpp (133 lines)
- `DirectorConfig` struct with `roomName`, `password`, `customHostUrl` (default "https://vdo.ninja"), `defaultBitrateKbps` (default 4000)
- `VdoBridge` class with constructor taking `RoomStateManager*` (non-owning)
- Public API: `startDirector()`, `stopDirector()`, `isDirectorActive()`
- Outbound commands: `sendMicCommand()`, `sendCameraCommand()`, `sendHangupCommand()`, `sendBitrateCommand()`, `sendSceneStateCommand()`
- Inbound handlers: `onIframeEvent()`, `onIframeReady()`
- Private helpers: `buildDirectorUrl()`, `generateApiKey()`, `injectPostMessageListener()`, `sendCommandToIframe()`, `parseAndDispatchEvent()`

### VdoBridge.cpp (434 lines)
- Private browser_source creation with `obs_source_create_private("browser_source", "vdoninja_director_bridge", settings)`
- Director URL construction: `https://vdo.ninja/?director={room}&password={pass}&cleanoutput&api={key}` (all lowercase params)
- 32-char random hex API key generation per session using `std::random_device` + `uniform_int_distribution`
- PostMessage listener injection via `proc_handler_call(ph, "execute_js", &params)` with origin validation
- Inbound event parsing for all verified VDO.Ninja events:
  - `guest-connected` → `roomState->onGuestJoined()`
  - `director-connected` → log
  - `joining-room` → log
  - `iframe-loaded`/`iframe-ready` → `onIframeReady()` → requests guest list
  - `remote-mute-state` → `roomState->onGuestMuteChanged()`
  - `remote-video-mute-state` → `roomState->onGuestVideoMuteChanged()`
  - `remoteStats`/`stats` → `roomState->onGuestStatsUpdated()`
  - `guestList` array → iterate `onGuestJoined()` for each
  - `guest-left`/`guest-disconnected` → `roomState->onGuestLeft()`
- Outbound commands via `postMessage` to iframe with target validation (non-empty check)
- Blog logging (OBS native) at appropriate levels (info, debug, warning, error)

### CMakeLists.txt
- Added `find_path(NLOHMANN_JSON_INCLUDE_DIR nlohmann/json.hpp ...)` for obs-deps bundled nlohmann/json
- Added `${NLOHMANN_JSON_INCLUDE_DIR}` to target include directories

### plugin-main.cpp
- `VdoBridge` instantiated with `RoomStateManager*` in `obs_module_load()`
- RoomStateManager callbacks wired to DirectorDock slots via `QMetaObject::invokeMethod` for thread-safe UI updates
- `VdoBridge` cleaned up in `obs_module_unload()` with `stopDirector()` then delete

## Security Mitigations (Threat Model)

| Threat | Mitigation |
|--------|------------|
| T-02-04 Spoofing | JS listener validates `e.source === iframe.contentWindow && e.origin === iframe.origin` |
| T-02-05 Tampering | nlohmann/json parse with try/catch; validate required fields; reject unknown events |
| T-02-06 Info Disclosure | 32-char random API key per session; never log full URL with key; mask in debug logs |
| T-02-07 Spoofing | Outbound commands validate non-empty target; log all outbound commands |
| T-02-08 Elevation | `control_level=0` (NONE) for Director bridge; no OBS API access from CEF |

## Verification

- **Build:** `cmake --build build --config Release --target vdoninja-studio` ✅
- **Output:** `build/Release/vdoninja-studio.dll` (89,600 bytes)
- **Artifacts meet minimums:** VdoBridge.hpp (133 ≥ 80), VdoBridge.cpp (434 ≥ 200)

## Deviations from Plan

None - plan executed exactly as written.

## Auth Gates

None encountered.

## Known Stubs

None - all required functionality implemented.

## Threat Flags

None - all security-relevant surfaces are documented in the plan's threat model.