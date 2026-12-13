# ROADMAP.md — VDO.Ninja Studio

## Phase 1: Scaffold & Build
**Goal:** Working plugin skeleton that compiles against libobs, obs-frontend-api, and Qt6.

**Deliverables:**
- CMakeLists.txt (obs-plugintemplate structure, Qt6 enabled)
- `src/plugin-main.cpp` — OBS module entry/exit, registers empty DirectorDock and `vdoninja_guest_source`
- `data/locale/en-US.ini` — source and dock names
- `src/ui/DirectorDock.hpp/.cpp` — empty QWidget shell (not QDockWidget)
- `src/sources/VdoGuestSource.hpp/.cpp` — empty source with basic obs_source_info registration
- obs-browser module detection with graceful failure
- Cross-platform compile verification (Windows MSVC primary)

**Validation:** Plugin loads in OBS Studio 30+, dock and source type appear in UI, no crashes on load/unload.

**Plans:** 3 plans

Plans:
- [x] 01-01-PLAN.md — CMake project structure with obs-plugintemplate preset, plugin-main.cpp with inline registrations, locale file
- [x] 01-02-PLAN.md — Refactor DirectorDock to src/ui/, VdoGuestSource to src/sources/, update plugin-main.cpp
- [x] 01-03-PLAN.md — Add obs-browser detection with graceful degradation, GitHub Actions CI workflow

---

## Phase 2: CEF Bridge & Room State
**Goal:** Embedded Director page talks to C++; guest join/leave events populate a thread-safe registry.

**Deliverables:**
- `src/core/RoomStateManager.hpp/.cpp` — GuestInfo struct, mutex-guarded registry, persistence via frontend save callback, event dispatcher
- `src/core/VdoBridge.hpp/.cpp` — Private browser_source setup, Director URL construction, postMessage listener injection, JSON event parsing (guest-connected, director-connected, joining-room, remote-mute-state, remote-video-mute-state, remoteStats, guestList), outbound command senders (mic, camera, hangup, bitrate, sceneState)

**Validation:** With room started, real guests joining/leaving appear/disappear in the C++ registry; persistence round-trips across OBS restart.

**Plans:** 3 plans

Plans:
- [ ] 02-01-PLAN.md — RoomStateManager: GuestInfo struct, thread-safe registry, persistence via obs_frontend_save_callback, event dispatch
- [ ] 02-02-PLAN.md — VdoBridge: Private browser_source for Director page, postMessage listener injection, iframe event parsing, outbound command senders
- [ ] 02-03-PLAN.md — Integration: Wire DirectorDock to RoomStateManager/VdoBridge, verify persistence round-trip, clean shutdown

---

## Phase 3: Custom Guest Source
**Goal:** Each vdoninja_guest_source shows one isolated guest's video and audio in OBS.

**Deliverables:**
- VdoGuestSource implementation: private browser_source management, reroute_audio, solo-view URL construction
- Dynamic guest dropdown property + Refresh List button
- video_quality / custom_bitrate / buffer_delay_ms properties
- video_render proxying internal browser source
- Audio capture callback → obs_source_output_audio routing to OBS Audio Mixer
- Label-fallback matching for reconnecting guests

**Validation:** Adding two guest sources shows two different guests in isolation with separate audio tracks in the mixer; sources survive OBS restart.

---

## Phase 4: Director Dock UI & Controls
**Goal:** Fully interactive native dock controlling the room and its guests.

**Deliverables:**
- Room bar: room name/password, Start Room / Disconnect, Copy Guest Invite, Settings gear modal (custom server URL, default guest settings)
- GuestControlWidget rows: name, tally dot, telemetry label, Mute Mic, Blind Video, bitrate slider, Kick
- Wiring all buttons to VdoBridge commands
- Dynamic add/remove of rows on GuestJoined/GuestLeft events

**Validation:** Director can start/stop a room from the dock, copy an invite that a guest can join from, mute/blind/kick a guest from the dock and see the effect.

---

## Phase 5: Tally & Return Feed
**Goal:** Automated tally light signaling and mix-minus return feed.

**Deliverables:**
- SCENE_CHANGED / PREVIEW_SCENE_CHANGED subscription; obs_source_showing check; setTally on transitions
- Return Feed toggle: OBS Virtual Camera start or hidden publisher browser_source with `&push=OBS_Director&noaudio`
- Clean shutdown: release all private sources, destroy QCefWidget, no CEF subprocess hangs

**Validation:** Guest sees red/green tally update within ~1s of scene switch; return feed toggle delivers program to guests without echo; OBS exits cleanly with active room.