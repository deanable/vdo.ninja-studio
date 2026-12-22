# Architecture

This document explains how VDO.Ninja Studio works inside OBS Studio.
It covers the parts, the data flow, the threads, the URL rules, the saved
settings and the build pipeline.

## 1. Big picture

The plugin has four layers:

```text
+---------------------------------------------------------------+
| OBS Studio                                                    |
|                                                               |
|  +--------------------+        +---------------------------+  |
|  | DirectorDock (Qt6) |<------>| RoomStateManager          |  |
|  | dock widget        | events | guests, room, password    |  |
|  +---------+----------+        +-------------+-------------+  |
|            | signals                        ^                |
|            v                                | getDetails     |
|  +--------------------+        +-------------+-------------+  |
|  | VdoBridge          |------->| VdoBridge HTTP workers    |  |
|  | hidden browser     |  API   | WinHTTP GET on threads    |  |
|  | (director page)    |        +---------------------------+  |
|  +--------------------+                                       |
|                                                               |
|  +---------------------------+    +------------------------+  |
|  | VdoGuestSourceManager     |    | VdoOutputSourceManager |  |
|  | guest source instances    |    | Room Output Feed       |  |
|  | private browser sources   |    | All Guests Feed        |  |
|  +---------------------------+    +------------------------+  |
+---------------------------------------------------------------+
```

| Layer | Files | Job |
| --- | --- | --- |
| Module start/stop | `src/plugin-main.cpp` | Create objects, connect signals, register source types |
| State | `src/core/RoomStateManager.*` | Hold the room name, password and guest list. Save and load room data. Send change callbacks. |
| Remote control | `src/core/VdoBridge.*`, `src/core/WinHttpGet.hpp` | Open a hidden director page in a browser source. Poll the VDO.Ninja remote API. Send control commands. |
| Links | `src/core/VdoUrlBuilder.hpp` | Build every VDO.Ninja URL in one place. |
| Video and audio | `src/sources/VdoGuestSource.*` | One OBS source type per guest. Each instance owns hidden browser sources for video and audio. |
| Room mix | `src/sources/VdoOutputSource.*` | "Room Output Feed" and "All Guests Feed". Each owns one hidden browser source on a room scene link. |
| UI | `src/ui/DirectorDock.*` | The dock: login panel, room bar, guest table, room management panel. |
| UI (shows) | `src/ui/DirectorDockShows.cpp` | Rundown and preset save and load. |
| UI (feedback) | `src/ui/DirectorDockFeedback.cpp` | Return Feed feedback guard and the preflight checks. |

## 2. Plugin start and stop

### Start (`obs_module_load` in `src/plugin-main.cpp`)

1. Check that `obs-browser` is loaded. Return `false` (fail) if it is missing.
2. Register Qt meta types `std::string` and `GuestInfo`.
   The dock uses queued calls, and queued calls must know these types.
3. Create `RoomStateManager`. Register its OBS save callback.
4. Create `DirectorDock` and add it as an OBS dock with id
   `vdoninja_director_dock` and title `VDO.Ninja Director`.
5. Create `VdoBridge` and give it the room state.
6. Give the dock the room state and the bridge.
   `DirectorDock::setRoomStateManager` connects room state callbacks to the
   dock through `QMetaObject::invokeMethod` with `Qt::QueuedConnection`.
   This keeps all widget work on the GUI thread.
7. Connect dock signals to plugin actions:

   | Dock signal | Action |
   | --- | --- |
   | `guestJoined(streamId, label)` | `registerGuestSourceType(streamId, label)` |
   | `guestLeft(streamId)` | `removeGuestSourceData(streamId)` |
   | `micToggled(streamId, mute)` | `VdoBridge::sendMicCommand` |
   | `blindToggled(streamId, blind)` | `VdoBridge::sendCameraCommand` |
   | `guestKicked(streamId)` | `VdoBridge::sendHangupCommand` |
   | `guestOnAirToggled(streamId, onAir)` | `VdoBridge::sendAddSceneCommand` with the scene number from the dock's `sceneSelectorSpin` (signal is declared but unused; scene membership now uses `sendSceneMembershipCommand`) |
   | `tallyChanged` | No action (empty handler). |

8. Call `vdoninja_guest_source_init`. It sets the manager dependencies and
   registers the generic `vdoninja_guest_source` type.
9. Call `vdoninja_output_source_init`. It sets the output manager dependencies
   and registers `vdoninja_output_source` and `vdoninja_all_guests_source`.
10. Add the OBS frontend event callback `onSceneChanged`.

### Stop (`obs_module_unload`)

1. Remove the scene event callback.
2. `vdo_guest_source_manager.clearState()` drops cached guest data.
   OBS already destroyed every source before this point.
3. Stop the bridge, then delete it.
4. Unregister the save callback on the room state, then delete it.
5. Remove the dock from OBS, then delete it.

The process keeps the dynamic guest source type entries and their `obs_source_info`
structs. libobs has no function to remove a source type.

## 3. Guest detection flow

```text
VdoBridge poll timer (every 2500 ms)
  -> pollDetails(): GET https://api.vdo.ninja/<key>/getDetails on a thread
  -> applyDetails(json)
       - skips the director's own entry (localStream = true)
       - roomState_->onGuestJoined(streamId, label)
       - compares muted / videoMuted with saved state
       - calls onGuestMuteChanged / onGuestVideoMuteChanged on change
       - if the answer had the director entry (sawSelf), removes guests
         that are no longer in the answer
  -> RoomStateManager callbacks (outside the lock)
       - onGuestJoinedCallback -> queued to DirectorDock::onGuestJoined
            -> adds a guest row
            -> emits DirectorDock::guestJoined
                 -> VdoGuestSourceManager::registerGuestSourceType
                      -> registers one OBS source type for the guest
  -> pollStats(): GET https://api.vdo.ninja/<key>/getStats on a thread
  -> applyStats(inbound)
       - bitrate = videoBitrate_kbps + audioBitrate_kbps
       - packet loss = worst value over the tracks
       - roomState_->onGuestStatsUpdated(...)
```

`onGuestJoined` in the room state only notifies when the guest is new.
The guest list is capped at 20 (`MAX_GUESTS`).

The director page itself runs in a hidden private `browser_source`
(`vdoninja_director_bridge`) with `reroute_audio=true` and
`css = "body { display: none; }"`. It is created by `VdoBridge::startDirector`
with `&api=<key>` in its URL, so the page connects to the API server over its
own websocket. The plugin never injects JavaScript into the page.

## 4. Guest source types

### One type per guest

`VdoGuestSourceManager::registerGuestSourceType(streamId, label)` creates an
OBS source type for each guest:

- Type id: `vdoninja_guest_<label with non-alphanumeric characters replaced by _>`
  (uses `sanitizeRoomName`). If the id is already used, an underscore is added
  until it is unique.
- Display name: `Guest Video Feed: <label>`.
- `&info` is stored in a `VdoGuestSourceTypeEntry` that lives for the whole
  process. libobs keeps the `type_data` pointer.
- If a guest with the same label rejoins with a new stream ID, the existing
  type points at the new stream ID.

Registration must run on the OBS UI thread. The call path is:
room state callback -> queued call to dock -> dock signal -> lambda in
`plugin-main.cpp`. All of these run on the UI thread.

### Generic type

`vdoninja_guest_source` with display name `Guest Video Feed` is always
registered. It is used for saved sources that do not match a dynamic guest type.

### Instance and properties

Each created guest source (`VdoGuestSourceInstance`) owns:

- `videoBrowser`: a private `browser_source` for the solo view link of the
  video stream, with `&noaudio` in the URL, `reroute_audio=true`, and the
  source muted with `obs_source_set_muted`.
- `audioBrowser`: a private `browser_source` for the solo view link of the
  audio stream, with `reroute_audio=true`. There is no audio browser when the
  audio setting is `none`.

Both browsers are added with `obs_source_add_active_child(source, browser)`.
This makes libobs load the page only while the parent source is active.

Video comes from `obs_source_video_render(instance->videoBrowser)`.
Audio comes from `instance->audioBrowser` through
`obs_source_get_audio_mix` in `guestSourceAudioRender`.
`enum_active_sources` reports both browsers to libobs.

Why two browsers: the video page has no audio, so the guest is never heard
twice. Why `reroute_audio=true` on every private browser: the audio goes to
OBS only. It never plays through the computer speakers, so it cannot loop
back through the microphone.

### Stream ID checks

`isPlaceholderStreamId` rejects:

- an empty stream ID,
- a stream ID that starts with `VdoGuestSource.` (an old locale key bug),
- a stream ID equal to the OBS source name.

`createInstance` and `updateInstance` also:

- read the old `streamId` setting if `videoStreamId` is empty or a placeholder,
- use the first guest in the room when `videoStreamId` is still empty,
- drop an audio stream ID that is not a guest in the room,
- use the video stream for audio when audio is empty,
- write the resolved IDs back into the source settings
  (`videoStreamId`, `audioStreamId`, where `audioStreamId = "none"` means off).

The property lists in `buildGuestProperties` only show real guests: current
room state first, then cached guest data, plus the preset guest of the type.
The `None` entry has the value `none`.

### Locale text

`obs_module_text` returns the key itself when the locale file is not loaded.
`guestText()` and `outputText()` check for this and use built-in English
strings. The locale file `data/locale/en-US.ini` uses flat
`Key="Value"` lines, with no section header.

## 5. Output feeds

`VdoOutputSourceManager` creates one instance per output source:

- `vdoninja_output_source`: display name **Room Output Feed**.
- `vdoninja_all_guests_source`: display name **All Guests Feed**.

Both call `vdoUrl::buildSceneUrl(...)` with the server URL from `QSettings`
(`VDO.Ninja` / `Studio`), the room and password from the source settings or
from `RoomStateManager`, the codec (first choice `h264`) and the bitrate
(first choice 4000).

The link is:

```text
<server>/?scene=0&room=<room>[&password=<pass>]&cleanoutput&bitrate=<kbps>&codec=<codec>
```

`scene=0` tells VDO.Ninja to add every guest in the room automatically.
The **director** link (`?director=<room>`) opens the control room, so only
`VdoBridge` uses it (for the hidden control page and for "Copy Co-director link").

Each output instance owns one private `browser_source` with `reroute_audio=true`,
linked with `obs_source_add_active_child`. Its settings are named after the
source (`vdo_output_browser_<source name>`) so two output sources do not share
one browser name.

## 6. URL builders (`src/core/VdoUrlBuilder.hpp`)

All URL building is in the `vdoUrl` namespace.

Helpers:

- `encodeQueryValue`: percent-encodes a query value.
  Letters, digits, `-`, `_`, `.` and `~` stay as they are.
- `sanitizeRoomName`: keeps letters and digits. Any other character becomes `_`.
  VDO.Ninja does the same to room names and stream IDs.
- `normalizeHostUrl`: removes trailing `/` and adds `https://` when no scheme
  is present.
- `maskUrlForLog`: replaces the values of `password=` and `api=` with `***`.

Builders:

| Function | Link |
| --- | --- |
| `buildDirectorUrl(host, room, password, apiKey)` | `/?director=<room>[&password=..]&cleanoutput[&api=<key>]&slotmode=1&layouts=<8 default layouts>` |
| `buildDirectorUrl(host, room, password, bitrate, codec, cleanOutput)` | Same, plus `&bitrate=` and `&codec=` |
| `defaultLayouts()` / `defaultLayoutsJson()` | The eight default mixer layouts as data / as JSON for the `&layouts=` parameter |
| `buildSceneUrl(host, room, password, bitrate, codec, cleanOutput)` | `/?scene=0&room=<room>[&password=..][&cleanoutput]&bitrate=<kbps>&codec=<codec>` |
| `buildGuestInviteUrl(host, room, password, name, pushId)` | `/?room=<room>[&password=..][&label=<name>][&push=<id>]` |
| `buildSoloViewUrl(host, streamId, label, room, password, bitrate, codec, includeAudio)` | `/?view=<id>&room=<room>[&password=..]&solo[&label=<label>]&cleanoutput&bitrate=<kbps>&codec=<codec>[&noaudio]` |

Important rule: never add `:s` to a solo view stream ID.
`:s` means "screen share only" in VDO.Ninja, and the camera video then fails
to show. The code comment in `buildSoloViewUrl` records this.

`buildSoloViewUrl` adds `&noaudio` when `includeAudio` is false. Guest video
browsers use `includeAudio = false`.

## 7. Threading model

| Thread | What runs there |
| --- | --- |
| OBS UI / Qt GUI thread | Dock widgets, `DirectorDock` slots, source registration, source callbacks (create, update, destroy, render), `VdoBridge::pollDetails` / `pollStats` start and timer. |
| OBS video thread | `guestSourceVideoRender`, `guestSourceAudioRender`, `vdoninja_output_source_*` render callbacks. These only read instance pointers. |
| Short-lived HTTP threads | `VdoBridge::sendApiCommand` (one per command), `pollDetails`, `pollStats`. They use WinHTTP and never touch Qt widgets. |

Thread safety:

- `RoomStateManager` uses `std::shared_mutex` for reads and `std::unique_lock`
  for writes. Callbacks run after the lock is released. Callback exceptions are
  caught and logged.
- `VdoGuestSourceManager` uses one `std::mutex` for guest data, the instance
  list and the type list.
  `forEachInstance` runs its visitor while holding the lock. The visitor must
  not call back into the manager.
- The HTTP workers share `VdoBridge::HttpState` through a `std::shared_ptr`:
  a mutex, the room state pointer, an `alive` flag, a one-time warning flag,
  and `detailsInFlight` / `statsInFlight` atomic flags.
  `VdoBridge::~VdoBridge` and `stopDirector` set `alive` to false. A worker
  checks `alive` under the lock before it calls `applyDetails` or `applyStats`.
  The destructor takes the same lock, so it waits for a running apply to finish.
- `pollDetails` and `pollStats` skip a new request while one is in flight.

## 8. Saved settings

### QSettings (Windows registry)

Group `VDO.Ninja` / `Studio` (`QSettings("VDO.Ninja", "Studio")`):

| Key | Written by | Read by |
| --- | --- | --- |
| `serverUrl` | Dock on connect, Save, Settings; default `https://vdo.ninja` | Dock, `VdoGuestSource`, `VdoOutputSource` |
| `roomName` | Dock `saveSettings` on Start Room; loaded on startup | Dock room name field |
| `roomPassword` | Dock `saveSettings` | Dock password field |
| `programScene` | Dock scene selector change | Dock on startup |

### OBS save data

`RoomStateManager::saveCallback` writes a `vdoninja_room` object into the OBS
save data when OBS saves a scene collection, and reads it back on load:

- `room_name` (only saved when not empty)
- `room_password` (only saved when not empty)

Lengths are limited to 256 characters on set and on load.

### Source settings (`obs_data_t`)

Guest source:

| Key | Meaning |
| --- | --- |
| `videoStreamId` | VDO.Ninja stream ID for video |
| `audioStreamId` | Stream ID for audio, or `none` |
| `label` | Guest label shown in the view URL |
| `codec` | Video codec |
| `bitrate` | Bitrate in kbps |
| `streamId` | Legacy key, read only as a fallback |

Output source:

| Key | Meaning |
| --- | --- |
| `room` | Room name (empty = room from room state) |
| `password` | Room password (empty = room from room state) |
| `codec` | Video codec |
| `bitrate` | Bitrate in kbps |

Browser sources use `url`, `is_local_file` = false, `reroute_audio` = true,
`shutdown`, `width` = 1920, `height` = 1080.
The director browser also uses `restart_when_active` = true and a `css` rule.

## 9. VDO.Ninja remote API

Base: `https://api.vdo.ninja/<32 hex chars key>`.
The key is random per session (`generateApiKey`).

| Call | URL | Purpose |
| --- | --- | --- |
| get details | `<base>/getDetails` | Guest list, labels, mute and video mute state |
| get stats | `<base>/getStats` | Bitrate, resolution, packet loss per guest |
| mute | `<base>/mic/<streamId>/<true\|false\|toggle>` | Mute or unmute a guest |
| camera | `<base>/video/<streamId>/<true\|false>` | Turn a guest camera off or on |
| hang up | `<base>/hangup/<streamId>/null` | Kick a guest |
| add scene | `<base>/addScene/<streamId>/<1-8>` | Add or remove a guest in a director scene |
| set slot | `<base>/setslot/<streamId>/<0-99>` | Put a guest in a layout slot, or clear it with 0 |
| highlight | `<base>/soloVideo/<streamId>/null` | Toggle the highlight (solo video) of a guest |
| layout | `<base>/layout/null/<false\|1-8>` | Clear the layout (false) or switch to a default mixer layout |
| bitrate | `<base>/bitrate/null/<kbps\|true>` | Set or reset the room-wide bitrate limit |
| rename | `<base>/label/<streamId>/<label>` | Change the guest label (custom action, see 9.1) |
| hide | `<base>/hide/<streamId>/<true\|false>` | Hide or unhide the guest in the room video (custom action, see 9.1) |

`sendBitrateCommand` refuses a per-guest target, because the API applies
bitrate to the whole room. Value `0` sends `true`, which resets the limit.

The remote API has no tally command. For tally and incoming chat the Director
page runs inside a loopback iframe wrapper (1.0.27):

- `LocalBridgeServer` binds `127.0.0.1` on a random port with a random token.
- `GET /bridge` serves a page that embeds the Director URL with
  `&iframetarget=*`; it forwards iframe chat/hand events to `POST /event` and
  polls `GET /poll` for queued commands.
- `VdoBridge` drains events on `eventTimer_` (150 ms) and emits `chatReceived`
  and `handRaised`. It queues tally commands as iframe actions (`tallylight`
  with `onair`/`standby`/`off`). A Return Feed change rebuilds the wrapper page
  and emits `directorPageReloaded`, so the dock sends every tally again.
- `LocalBridgeServer::stop()` cuts the active request, so stopping the bridge or
  reloading the page does not wait on the server thread.
- If the server cannot start, the Director URL loads directly and incoming chat
  and tally are off.

The guest details parse skips objects without a `streamID`. A missing `label`
becomes `Guest`. Only a full answer (one that includes the director entry)
removes guests.

## 9.1 Server-side API additions

Upstream VDO.Ninja has no remote API action for rename or hide. The self-hosted
page at `https://atheists.co.za/guest/room/` was extended instead (see
`docs/SERVER-API-EXTENSIONS.md`). Two new actions run in `targetGuest` in
`lib.js`:

- `label` (also `rename`, `setLabel`, action 29): finds the guest RPC by stream
  ID, sets its label, updates the label element and sends the `changeLabel`
  request to the guest.
- `hide` (also `hideGuest`, action 30): finds the `hide-guest` control of the
  guest and calls the page's own `remoteHideVideo` when the state differs.
  Value `true`/`false` sets the state; other values toggle.

The plugin calls these actions through the normal remote API. The Director page
loads in the loopback iframe wrapper (`&slotmode=1&layouts=...&api=...&iframetarget=*`),
or directly when the wrapper cannot start. If the plugin is pointed at an
unpatched VDO.Ninja host, rename and hide fail and are only logged.

## 9.2 Per-guest ISO recording (1.0.28)

`GuestRecorder` records one OBS guest source per file, outside the main OBS
mix. Each recording owns a private `obs_view_t` with a `video_t`
(`obs_view_add2`), a private `audio_t` (`audio_output_open`) whose callback
copies the guest source audio (`obs_source_get_audio_mix`), and an
`ffmpeg_output` output that encodes libx264 video and AAC audio into an `.mkv`
file (`obs_output_set_media`, `obs_output_set_mixers`). Files go to the OBS
recording folder. The dock stops a guest's recording when the guest leaves, and
stops all on disconnect and terminate. Stop calls do not wait on the OBS UI
thread: they only call `obs_output_stop`. A 100 ms UI timer calls `poll()` to
release each output and close its file after OBS reports that it has stopped.
`shutdown()` is the only blocking stop and runs on unload.

## 9.3 Return Feed feedback guard (1.0.31)

While Return Feed is on (or talkback is held) and the room runs, the dock runs
`FeedbackDetector` on the OBS program mix (mix index 0, Track 1). It taps the
mix with `obs_add_raw_audio_callback` (mono float), buffers samples in a
lock-free ring buffer and runs a 2048-point FFT every 100 ms on the UI thread.
A trigger is a narrow-band tone between 200 Hz and 5000 Hz that holds its
frequency for 6 frames (about 0.25 s), is at least 6 dB louder than its first
frame and reaches -24 dBFS. On a trigger the dock logs `[FeedbackDetector]`,
turns Return Feed off (checkbox and bridge, and cancels a held talkback) and
shows a banner. The tuning constants are at the top of
`src/core/FeedbackDetector.cpp`.

## 10. Logging

All logs use `blog(...)` and go to the normal OBS log file.
Common prefixes:

- `[RoomStateManager]`
- `[VdoBridge]`
- `[FeedbackDetector]`
- `VdoGuestSource:`
- `VdoOutputSource:`

Passwords and API keys are hidden in URLs with `maskUrlForLog`.
The password value is also never logged directly.

## 11. Build pipeline

- `buildspec.json` pins OBS Studio 31.1.1 source, prebuilt OBS dependencies and
  Qt6 (all for `windows-x64` with SHA-256 hashes).
- `cmake/common/buildspec_common.cmake` downloads and unpacks them to `.deps/`,
  configures OBS with plugins off, and builds/installs `obs-frontend-api`.
- `CMakeLists.txt` finds libobs, obs-frontend-api, obs-browser (optional),
  Qt6 Widgets/Core/Gui and `nlohmann/json` from the obs-deps folder.
  It links `winhttp`.
  C++20 is required (MSVC needs it for the designated initializers used in
  `VdoGuestSource.cpp`).
- The plugin is a MODULE target named `vdoninja-studio`.
  Qt MOC, UIC and RCC are on.
- `set_target_properties_plugin` generates `vdoninja-studio.json` in the rundir
  and copies resources (JSON and locale) to
  `build/rundir/RelWithDebInfo/vdoninja-studio/`.
- `.github/workflows/build.yml` runs configure and release build on
  `windows-2022` and uploads the DLL and JSON as an artifact.
