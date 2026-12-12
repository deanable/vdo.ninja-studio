# REQUIREMENTS.md — VDO.Ninja Studio

## Functional Requirements

### FR-1: Director Dock (Native Qt6 UI)
- Register `vdoninja_director_dock` via `obs_frontend_add_dock_by_id`
- Room bar: room name input, password input (masked with toggle), Start Room / Disconnect button
- Copy Guest Invite button → clipboard: `https://<host>/?room=<room>&password=<pass>`
- Settings gear → modal for custom server URL + default guest video settings
- Guest list (QScrollArea) with dynamic GuestControlWidget rows

### FR-2: Guest Control Strips
Per-guest row shows:
- Guest name
- Live tally indicator dot (Red = Live, Green = Connected)
- Telemetry label (`1080p60 | 4.1 Mbps`)
- Mute Mic button
- Blind Video button
- Bitrate slider popover
- Kick button

### FR-3: Custom OBS Source (`vdoninja_guest_source`)
- Register as `OBS_SOURCE_TYPE_INPUT` with VIDEO | AUDIO | CUSTOM_DRAW | DO_NOT_DUPLICATE
- Properties:
  - `guest_stream_id` — dynamic dropdown from RoomStateManager, plus Refresh List button
  - `video_quality` — 1080p60 / 1080p30 / 720p60 / Audio Only
  - `custom_bitrate` — 500–10000 kbps slider, default 4000
  - `buffer_delay_ms` — 0–1000 ms jitter buffer, default 0
- Internally creates private `browser_source` with `reroute_audio = true`
- Constructs solo-view URL per guest
- `video_render` proxies internal browser source video
- Audio captured via `obs_source_add_audio_capture_callback` → `obs_source_output_audio`

### FR-4: RoomStateManager (Central State)
- `GuestInfo` struct: streamId, label, isConnected, isMuted, isBlinded, isInProgram, bitrateKbps, packetLossPct, resolution
- Mutex-guarded guest map (CEF callbacks on UI thread, OBS ticks on video/audio threads)
- Persistence via `obs_frontend_add_save_callback`: room_name, room_password, custom_host_url, default_bitrate
- Event dispatcher: GuestJoined, GuestLeft, TallyChanged

### FR-5: VdoBridge (CEF Communication)
- Loads `https://<host>/?director=<room>&password=<pass>&cleanoutput&api` in QCefWidget
- Inbound: parses `push-connection`, `view-connection`, `director-state`, `stats`, `track-muted`, `video-blinded`
- Outbound commands: `mic` (toggle), `blind` (toggle), `kick`, `bitrate`, `tally`

### FR-6: Tally Lights (Automated)
- Subscribe to `OBS_FRONTEND_EVENT_SCENE_CHANGED` and `OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED`
- Check `obs_source_showing(source)` — when Program state changes, call `VdoBridge::setTally(streamId, isShowing)`

### FR-7: Return Feed (Mix-Minus)
- Toggle: "Send OBS Program to Guests"
- When enabled, starts OBS Virtual Camera OR routes hidden publisher `browser_source` pointing to `&room=<room>&push=OBS_Director&device=OBS Virtual Camera&noaudio`

## Non-Functional Requirements

### NFR-1: Compatibility
- OBS Studio 30.0+
- Windows (MSVC), macOS (Clang/Universal), Linux (GCC/Clang)

### NFR-2: Robustness / Edge Cases
- Label fallback: guest reconnects with new streamId but same label → match by label if saved streamId offline
- Clean shutdown: release all private browser_sources, destroy QCefWidget in `obs_module_unload()`
- Missing obs-browser: check `obs_get_module("obs-browser")` on startup, show error banner in DirectorDock, don't crash

### NFR-3: Thread Safety
- All guest map access mutex-guarded

## Out of Scope

- Custom WebRTC implementation (libwebrtc / libdatachannel)
- Rewriting VDO.Ninja signaling protocol in C++
- Multi-room management (single active room per instance)
