# PROJECT.md — VDO.Ninja Studio

## Project Overview

**VDO.Ninja Studio** is a native C++ OBS Studio plugin that fully encapsulates VDO.Ninja inside OBS, eliminating the need for external browsers, manual URL parameter construction, or standalone browser sources.

**Goal:** Provide a native Qt6 Director Dock for room management/guest control AND a custom OBS source (`vdoninja_guest_source`) that outputs isolated video/audio tracks for specific guests with automated Tally Lights and Mix-Minus return feed.

## Tech Stack

- **Language:** C++17
- **Build System:** CMake 3.22+
- **UI Framework:** Qt6 (Widgets/Core/Gui)
- **Target:** OBS Studio 30.0+ (libobs, obs-frontend-api, obs-browser headers)
- **Platforms:** Windows (MSVC), macOS (Clang/Universal), Linux (GCC/Clang)

## Key Components

### 1. RoomStateManager (Singleton)
- Thread-safe guest registry (`GuestInfo` with streamId, label, connection state, mute, blind, tally, bitrate, packetLoss, resolution)
- Persistence via `obs_frontend_add_save_callback` to scene-collection JSON
- Event dispatcher for GuestJoined, GuestLeft, TallyChanged

### 2. VdoBridge (CEF + VDO.Ninja IFrame API)
- Loads VDO.Ninja Director URL in QCefWidget
- JS injection for `window.addEventListener("message", ...)` to parse inbound events
- Executes `postMessage` for outbound commands: mic toggle, blind toggle, kick, bitrate, tally

### 3. VdoGuestSource (Custom OBS Source)
- Registered as `OBS_SOURCE_TYPE_INPUT` with VIDEO | AUDIO | CUSTOM_DRAW | DO_NOT_DUPLICATE
- Properties: guest_stream_id (dynamic list), video_quality, custom_bitrate, buffer_delay_ms
- Wraps private `browser_source` with `reroute_audio = true`
- Constructs solo-view URL per guest: `?view=<streamId>&room=<room>&password=<pass>&solo&cleanoutput&bitrate=<bitrate>&codec=h264`
- Tally light via OBS_FRONTEND_EVENT_SCENE_CHANGED

### 4. DirectorDock (Qt6 QDockWidget)
- Room bar: QLineEdit for name/password, Start/Disconnect button, Copy Invite button, Settings gear
- Return Feed toggle: sends OBS Program to guests (virtual camera or hidden browser source)
- Guest list with GuestControlWidget rows (name, tally dot, telemetry, mute/blind buttons, bitrate slider, kick)

## Dependencies

- OBS Studio SDK (libobs, obs-frontend-api)
- obs-browser plugin headers (QCef)
- Qt6 (Widgets, Core, Gui)
- CMake 3.22+

## Implementation Milestones

1. **Scaffold & Build:** Initialize CMake project, verify compilation, register empty DirectorDock and vdoninja_guest_source
2. **CEF Bridge & Room State:** Implement RoomStateManager and VdoBridge, load Director URL, parse guest events
3. **Custom Guest Source:** Implement VdoGuestSource wrapping private browser_source, dynamic dropdown, video rendering, isolated audio routing
4. **Director Dock UI & Controls:** Build DirectorDock and GuestControlWidget, wire Mute/Blind/Bitrate/Kick/Copy Invite
5. **Tally & Return Feed:** Hook SCENE_CHANGED for tally lights, implement mix-minus return feed toggle

## Architecture Decision: Managed CEF + IFrame API

Rather than implementing custom WebRTC stack, plugin uses OBS's built-in Chromium Embedded Framework:

- **Signaling/Control Plane:** Hidden or docked QCefWidget running VDO.Ninja Director URL
- **Control Bridge:** Two-way communication via VDO.Ninja IFrame API (`postMessage`)
- **Media Plane:** Each guest source wraps internal managed `browser_source` instance, dynamically constructs solo-view URL, proxies video textures and audio buffers

This avoids rewriting WebRTC codecs in C++ while delivering native OBS user experience.

## Edge Cases

1. Guest reconnects with same label → match by label fallback if saved streamId is offline
2. OBS shutdown → release all private browser_source instances, destroy QCefWidget cleanly
3. Missing obs-browser plugin → check on startup, show error banner if disabled
