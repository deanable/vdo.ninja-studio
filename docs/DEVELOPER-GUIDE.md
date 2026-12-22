# Developer Guide: VDO.Ninja Studio Plugin

## Overview

This guide explains the plugin's approach, data flow, and how to extend it safely. The plugin is an OBS Studio dock that directs VDO.Ninja rooms, with guest management, ISO recording, feedback detection, and preflight checks.

## Architecture Layers

| Layer | Responsibility | Key Files |
|-------|---------------|-----------|
| Module start/stop | Create/destroy objects, register source types | `src/plugin-main.cpp` |
| State | Room name, password, guest list; save/load | `src/core/RoomStateManager.*` |
| Remote control | API calls via WinHTTP, director page | `src/core/VdoBridge.*`, `src/core/WinHttpGet.hpp` |
| Links | URL building (director, guest, output, solo) | `src/core/VdoUrlBuilder.hpp` |
| Video/audio per guest | OBS source type, private browsers | `src/sources/VdoGuestSource.*` |
| Room output | "Room Output Feed", "All Guests Feed" | `src/sources/VdoOutputSource.*` |
| UI | Dock widget: login, room bar, guest table | `src/ui/DirectorDock.*` |
| UI (shows) | Rundown and preset save and load | `src/ui/DirectorDockShows.cpp` |
| UI (feedback) | Return Feed feedback guard and preflight | `src/ui/DirectorDockFeedback.cpp` |
| Feedback guard | Return Feed acoustic feedback detection | `src/core/FeedbackDetector.*` |
| ISO recording per guest | Local .mkv files via ffmpeg pipeline | `src/core/GuestRecorder.*` |
| Loopback bridge | Iframe wrapper for incoming chat/tally | `src/core/LocalBridgeServer.*` |

## Plugin Start (`obs_module_load`)

1. Verify `obs-browser` is loaded (required for browser sources).
2. Register Qt meta types `std::string` and `GuestInfo` — needed for queued signals.
3. Create `RoomStateManager`, register its OBS save callback.
4. Create `DirectorDock`, add it as OBS dock with id `vdoninja_director_dock`.
5. Create `VdoBridge`, give it the room state.
6. Connect dock signals to plugin actions:
   - `guestJoined(streamId, label)` → `registerGuestSourceType(streamId, label)`
   - `guestLeft(streamId)` → `removeGuestSourceData(streamId)`
   - `micToggled(streamId, mute)` → `VdoBridge::sendMicCommand`
   - `blindToggled(streamId, blind)` → `VdoBridge::sendCameraCommand`
   - `guestKicked(streamId)` → `VdoBridge::sendHangupCommand`
   - `guestOnAirToggled(streamId, onAir)` → `VdoBridge::sendAddSceneCommand` (scene from `sceneSelectorSpin`)
7. Call `vdoninja_guest_source_init` (registers generic guest source type).
8. Call `vdoninja_output_source_init` (registers output source types).
9. Add OBS frontend event callback `onSceneChanged`.

## State Flow

1. `VdoBridge::pollDetails()` runs every 2500 ms on a worker thread, GETs `/getDetails`, then `applyDetails(json)`.
2. `applyDetails` records new guests, syncs mute/videoMuted/slot/featured, and removes guests that disappeared from the API answer (when the director entry was seen).
3. Room state callbacks are queued to the dock GUI thread via `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`.
4. Dock signals update guest table rows and source properties.
5. `VdoBridge::pollStats()` does the same for bitrate and packet loss.

## Guest Source Type Registration

Each guest gets a dynamic OBS source type:

1. Type id: `vdoninja_guest_<label with non-alphanumeric replaced by _>` (unique per guest).
2. Display name: `Guest Video Feed: <label>`.
3. Entry stored in `VdoGuestSourceTypeEntry` (lives for the process; libobs keeps the `type_data` pointer).
4. If a guest rejoins with a new stream id, the existing type updates its stream id.
5. Registration runs on the OBS UI thread only.

Two source types exist:
- **Generic** `vdoninja_guest_source` — display name `Guest Video Feed`, used for saved sources.
- **Dynamic** per-guest type — created on first join, destroyed on leave.

Each instance owns private `browser_source` objects for video and audio (`reroute_audio=true`), so audio never loops back to the microphone.

## Extending the Plugin

### Adding a New UI Feature

1. Add widgets in `DirectorDock::setup*` functions (constructor helpers now extracted into `setupLoginPanel` and `setupGuestPage`).
2. Connect signals/slots in the same helpers.
3. Persist settings via `QSettings("VDO.Ninja", "Studio")` — keys live in the registry.
4. Rebuild after changes: `cmake --preset windows-msvc` then `cmake --build --preset windows-msvc-release`.

### Adding a New OBS Command

1. Add a method to `VdoBridge` (follow the pattern: build URL like `send/<action>/<target>/<value>`, start a detached `WinHTTP` GET thread).
2. Connect the dock signal to the new method, or add a new dock button.
3. The bridge always checks `isDirectorActive()` and logs warnings on failure.

### Tuning Feedback Detection

All constants live at the top of `src/core/FeedbackDetector.cpp`, including `kFeedbackCoolDownFrames` (ignore new triggers for about 500 ms after a detection).

Change a constant and rebuild. No source edits needed for simple frequency/level tweaks.

### Adding a New Preflight Warning

1. Add a check to `DirectorDock::collectPreflightIssues()`. It returns a `QStringList`.
2. The "Preflight" button shows those issues in a `QMessageBox`. Nothing else needs to change.

## Build Pipeline

1. `cmake --preset windows-msvc` — configure CMake. The plugin version comes from `buildspec.json`.
2. `cmake --build --preset windows-msvc-release` — build the DLL.
3. DLL version: `powershell.exe -NoProfile -Command "(Get-Item 'build/RelWithDebInfo/vdoninja-studio.dll').VersionInfo.FileVersion"`.
4. Installer: `ISCC.exe vdoninja-studio-installer.iss` — writes `Output/vdoninja-studio-setup.exe`. Set `AppVersion=` in the `.iss` file by hand.

## Conventions

- All UI text uses `QObject::tr(...)` for localization.
- GPL-2.0-or-later header on every source file (Copyright 2025 Wednesday Solutions).
- Audio callbacks never lock or allocate; if the UI thread stalls >340 ms, oldest samples are skipped.
- QSettings org `"VDO.Ninja"`, app `"Studio"` — keys: `hideDirectorPage`, `returnFeedEnabled`, `autoAddToOutput`, `autoLayout`, `showVideo`, `programScene`, `serverUrl`, `roomName`, `roomPassword`, `activeSpeaker`.
- Build is Windows-only (`ws2_32`, `winhttp`, `bcrypt` linked).

## Known Limitations (for context)

- Feedback detector cannot identify the guest or device; sustained tones/music may false-trigger.
- Monitor-only detection cannot distinguish speakers from headphones.
- Incoming chat/hands use loopback iframe wrapper (`LocalBridgeServer`); fallback to direct page load.
- ISO recording stop is non-blocking; force stop after 1 s, warn after 3 s.