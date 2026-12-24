# Codebase reference

This is a file-by-file reference of the VDO.Ninja Studio source code.
For the big picture, read [ARCHITECTURE.md](ARCHITECTURE.md) first.

All source files start with the same GPL-2.0-or-later header
(Copyright (C) 2025 Wednesday Solutions).

---

## `src/plugin-main.cpp` (217 lines)

The OBS module entry point. This file owns the three module-level objects
(`g_director_dock`, `g_vdo_bridge`, `g_room_state`) and connects them.

### Globals (anonymous namespace)

| Name | Type | Meaning |
| --- | --- | --- |
| `g_director_dock` | `DirectorDock*` | Dock widget added to OBS |
| `g_vdo_bridge` | `VdoBridge*` | Remote API bridge |
| `g_room_state` | `RoomStateManager*` | Shared room state |

### `onSceneChanged(event, param)`

OBS frontend event callback. Ignores all events except
`OBS_FRONTEND_EVENT_SCENE_CHANGED`.

On a scene change it:

1. Visits every live guest instance with
   `vdo_guest_source_manager.forEachInstance` and records
   `obs_source_showing(videoBrowser)` in a local vector.
2. For each recorded guest, reads the guest data and skips an unknown guest
   (empty stream ID).
3. Sets `tally` to `1` (shown) or `0` (not shown) and writes it back when it
   changed.

The visit happens first and the update happens outside it, so the manager lock
is never held while the manager is called again.

### `obs_module_load()`

Returns `false` when `obs-browser` is not loaded. Otherwise:

1. `qRegisterMetaType<std::string>()` and `qRegisterMetaType<GuestInfo>()`.
2. Creates `RoomStateManager` and registers its OBS save callback.
3. Creates `DirectorDock` and calls
   `obs_frontend_add_dock_by_id("vdoninja_director_dock", "VDO.Ninja Director", g_director_dock)`.
4. Creates `VdoBridge(g_room_state)`.
5. Calls `g_director_dock->setRoomStateManager(g_room_state)` and
   `setVdoBridge(g_vdo_bridge)`.
6. Connects dock signals with lambdas:
   - `guestJoined` -> `vdo_guest_source_manager.registerGuestSourceType`
   - `guestLeft` -> `vdo_guest_source_manager.removeGuestSourceData`
   - `tallyChanged` -> no action (`UNUSED_PARAMETER` for both arguments)
   - `micToggled` -> `g_vdo_bridge->sendMicCommand(streamId, mute ? "true" : "false")`
   - `blindToggled` -> `g_vdo_bridge->sendCameraCommand(streamId, blind)`
   - `guestKicked` -> `g_vdo_bridge->sendHangupCommand(streamId)`
   - `guestOnAirToggled` -> finds the dock child `QSpinBox` named
     `sceneSelectorSpin` and calls
     `g_vdo_bridge->sendAddSceneCommand(streamId, spin->value())`.
7. `vdoninja_guest_source_init(g_room_state, g_vdo_bridge)`.
8. `vdoninja_output_source_init(g_room_state, g_vdo_bridge)`.
9. `obs_frontend_add_event_callback(onSceneChanged, nullptr)`.
10. Returns `true`.

### `obs_module_unload()`

1. Removes the scene event callback.
2. `vdo_guest_source_manager.clearState()`.
3. Removes the dock. `obs_frontend_remove_dock("vdoninja_director_dock")`
   deletes the OBS dock wrapper and the `DirectorDock` widget inside it, so
   the plugin does not delete the widget again. If OBS did not accept the
   dock at load, the plugin deletes it directly. `~DirectorDock()` clears the
   room state callbacks, because the room state is deleted after the dock.
4. `g_vdo_bridge->stopDirector()`, then `delete g_vdo_bridge`.
5. `g_room_state->unregisterSaveCallback()`, then `delete g_room_state`.

---

## `src/core/RoomStateManager.hpp` / `.cpp` (178 + 354 lines)

The single source of truth for the current room and its guests.
It holds no OBS source pointers.

### `struct GuestInfo`

| Field | Type | Meaning |
| --- | --- | --- |
| `streamId` | `std::string` | VDO.Ninja stream ID |
| `label` | `std::string` | Human-readable label |
| `isConnected` | `bool` | Guest is connected |
| `isMuted` | `bool` | Audio is muted |
| `isBlinded` | `bool` | Camera is off |
| `isInProgram` | `bool` | Tally: in program (red) or not (green) |
| `slot` | `int` | VDO.Ninja layout slot (0 = no slot) |
| `isFeatured` | `bool` | Highlighted (solo video) for everyone |
| `bitrateKbps` | `int` | Current bitrate |
| `packetLossPct` | `float` | Packet loss percentage |
| `resolution` | `std::string` | Example `"1280x720"` |

### Constants (`RoomStateManager.cpp`)

- `MAX_GUESTS = 20`: a join for a new guest is rejected when 20 guests exist.
- `MAX_ROOM_NAME_LEN = 256`: room name and password are cut to this length.

### Public API

All reads take `std::shared_lock` on `mutex_`. All writes take
`std::unique_lock`. Write methods copy the changed `GuestInfo`, release the
lock, and then call the callback functions.

Read methods:

| Method | Returns |
| --- | --- |
| `getGuest(streamId)` | `std::optional<GuestInfo>` copy |
| `getAllGuests()` | Copy of the whole `unordered_map` |
| `hasGuest(streamId)` | `bool` |
| `getRoomName()` / `getPassword()` | `std::string` copies |

Write methods:

| Method | Effect | Callback |
| --- | --- | --- |
| `onGuestJoined(streamId, label)` | Adds a new guest (`isConnected = true`). Does nothing if the guest exists or the room is full. | `onGuestJoinedCallback`, then `onGuestStateChangedCallback` |
| `onGuestLeft(streamId)` | Erases the guest when present | `onGuestLeftCallback` |
| `onGuestMuteChanged(streamId, muted)` | Sets `isMuted` | `onGuestStateChangedCallback` |
| `onGuestVideoMuteChanged(streamId, blinded)` | Sets `isBlinded` | `onGuestStateChangedCallback` |
| `onGuestStatsUpdated(streamId, bitrate, loss, resolution)` | Sets stats. Bitrate is clamped to 0..50000, loss to 0..100. | `onGuestStateChangedCallback` |
| `onGuestProgramStateChanged(streamId, inProgram)` | Sets `isInProgram` | `onGuestStateChangedCallback` |
| `onGuestSlotChanged(streamId, slot)` | Sets `slot` | `onGuestStateChangedCallback` |
| `onGuestFeaturedChanged(streamId, featured)` | Sets `isFeatured` | `onGuestStateChangedCallback` |
| `setRoomName(name)` | Sets the room name (max 256 chars) | None |
| `setPassword(password)` | Sets the password (max 256 chars) | None |

The three callback members are public `std::function` values:

```cpp
std::function<void(const std::string& streamId, const std::string& label)> onGuestJoinedCallback;
std::function<void(const std::string& streamId)> onGuestLeftCallback;
std::function<void(const std::string& streamId, const GuestInfo&)> onGuestStateChangedCallback;
```

`invokeGuestJoined`, `invokeGuestLeft` and `invokeGuestStateChanged` wrap each
call in `try` / `catch` for `std::exception` and for any other exception. A
throwing callback is logged and does not stop the plugin.

### Persistence

- `registerSaveCallback()` calls
  `obs_frontend_add_save_callback(&RoomStateManager::saveCallback, this)`.
- `unregisterSaveCallback()` removes it.
- The destructor calls `unregisterSaveCallback()` again (the call is safe when
  it is already removed).
- `saveCallback(save_data, saving, private_data)`:
  - saving: takes a shared lock and calls `doSave`.
  - loading: takes a unique lock and calls `doLoad`.
- `doSave` writes an object `vdoninja_room` with `room_name` and
  `room_password`. Empty values are not written.
- `doLoad` reads the same keys, ignores empty values and cuts long values to
  256 characters.

---

## `src/core/VdoBridge.hpp` / `.cpp`

Controls a VDO.Ninja room through the remote API and the hidden director page.

### `struct DirectorConfig`

| Field | Default | Meaning |
| --- | --- | --- |
| `roomName` | empty | Room name (required) |
| `password` | empty | Room password (optional) |
| `customHostUrl` | `https://vdo.ninja` | VDO.Ninja host |
| `defaultBitrateKbps` | 4000 | Default bitrate for commands |

### Constants (anonymous namespace in `.cpp`)

- `kApiServer = "https://api.vdo.ninja"`
- `kPollIntervalMs = 2500`
- `shortBody(text)`: cuts a response body to 200 characters for logs.
- `jsonString(object, key, fallback)`, `jsonBool(object, key)`,
  `jsonInt(object, key)`: safe JSON reads; wrong type or missing key gives the
  fallback (empty / false / 0).

### `struct HttpState` (private, shared with HTTP threads)

| Field | Meaning |
| --- | --- |
| `lock` | `std::mutex` that guards `roomState`, `alive`, `warnedAboutTimeout` |
| `roomState` | Non-owning `RoomStateManager*` |
| `alive` | False after the bridge is destroyed |
| `warnedAboutTimeout` | Log "no state yet" only once in a row |
| `detailsInFlight` | Atomic flag: a `getDetails` request is open |
| `statsInFlight` | Atomic flag: a `getStats` request is open |

### Member variables

| Name | Meaning |
| --- | --- |
| `roomState_` | Non-owning room state pointer |
| `directorSource_` | Private `browser_source` for the hidden director page, or `nullptr` |
| `bridgeApiKey_` | 32-character random hex API key for this session |
| `currentConfig_` | Last `DirectorConfig` |
| `http_` | `std::shared_ptr<HttpState>` |
| `pollTimer_` | `QTimer` owned by this QObject, 2500 ms |

### Constructor / destructor

- Constructor: creates `http_` and `pollTimer_`. Connects the timer to a
  lambda that calls `pollDetails()` then `pollStats()`. Does not start the
  timer.
- Destructor: calls `stopDirector()`, then sets `http_->alive = false` and
  `http_->roomState = nullptr` under the lock.

### Lifecycle

`startDirector(config)`:

- Stops an active bridge first.
- Fails when `roomName` is empty.
- Saves the config, makes a new API key, resets the HTTP state flags.
- Builds the director URL with the API key (legacy 4-argument overload).
- Creates `browser_source` settings:
  `url`, `width` 1920, `height` 1080, `reroute_audio` true, `shutdown` false,
  `restart_when_active` true, `css` = `"body { display: none; }"`.
- Creates the private browser source named `vdoninja_director_bridge`.
  On failure it clears the key and returns `false`.
- Starts `pollTimer_` and returns `true`.

`stopDirector()`:

- Stops the timer, clears both in-flight flags.
- If there is no browser source, clears the key and returns.
- Sends `shutdown = true` to the browser, releases it, clears the key.

`isDirectorActive()` returns `directorSource_ != nullptr`.

`buildDirectorUrl(config, apiKey)` uses `config.customHostUrl` (default
`https://vdo.ninja`) and calls the 4-argument `vdoUrl::buildDirectorUrl`.

`generateApiKey()` returns 32 random hex characters (lowercase) from
`std::random_device` + `std::mt19937`.

`apiBaseUrl()` returns `https://api.vdo.ninja/<key>`, or an empty string when
the key is empty.

### Outbound commands

`sendApiCommand(action, target, value)`:

- Logs a warning and returns when the bridge is not active.
- Builds `<base>/<action>/<target>/<value>`, with each part percent-encoded
  by `encodeQueryValue`.
- Starts a detached thread that calls `vdoHttp::httpGet`.
- A failed request logs a warning with the reason.
- A body of `timeout` or `failed` logs that VDO.Ninja did not answer.
- Any other body is logged at debug level (cut to 200 characters).

Command wrappers:

| Method | Check | API call |
| --- | --- | --- |
| `sendMicCommand(target, value)` | target not empty; value is `true`, `false` or `toggle` | `mic/<target>/<value>` |
| `sendCameraCommand(target, blind)` | target not empty | `video/<target>/<true\|false>` |
| `sendHangupCommand(target)` | target not empty | `hangup/<target>/null` |
| `sendAddSceneCommand(target, scene)` | target not empty; scene 1..8 | `addScene/<target>/<scene>` |
| `sendSetSlotCommand(target, slot)` | target not empty; slot 0..99 | `setslot/<target>/<slot>` |
| `sendRenameCommand(target, label)` | target and label not empty | `label/<target>/<label>` (custom server action) |
| `sendHideCommand(target, hide)` | target not empty | `hide/<target>/<true\|false>` (custom server action) |
| `sendSoloVideoCommand(target)` | target not empty | `soloVideo/<target>/null` (toggle) |
| `sendLayoutCommand(layout)` | layout 0..8 | `layout/null/false` for 0, else `layout/null/<n>` |
| `sendBitrateCommand(target, kbps)` | kbps >= 0; target empty or `*` | `bitrate/null/<kbps>`, or `bitrate/null/true` when kbps is 0 |
| `sendGuestTallyCommand(target, tally)` | target not empty | iframe message `{action:"tallylight", target, value: onair\|standby\|off}` |
| `sendChatCommand(message)` | message not empty | `sendChat/null/<message>` |
| `sendDirectorChatCommand(target, message)` | target and message not empty | `sendDirectorChat/<target>/<message>` |

`sendBitrateCommand` rejects a named target with a warning. The API applies
bitrate to all incoming streams, so a single guest cannot be targeted.

### Inbound polling

`pollDetails()`:

- Returns when there is no director source or a request is already in flight
  (`detailsInFlight.exchange(true)`).
- Starts a detached thread that GETs `<base>/getDetails`.
- On a transport error: debug log, clear the flag.
- On a body that is not a JSON object, or is empty (for example `timeout` or
  `failed`), logs one warning per disconnected period and keeps the guest list
  as it is.
- On a good answer, under `http->lock` and only when `http->alive`, resets the
  warning flag and calls `applyDetails(details)`.

`applyDetails(details)`:

- Skips values that are not JSON objects.
- Skips the director's own entry (`localStream` is true) but records
  `sawSelf`.
- Skips entries without `streamID`.
- Uses `label` or `Guest` when the label is empty.
- Calls `onGuestJoined(streamId, label)` for every guest (the room state
  ignores an existing guest).
- Calls `onGuestMuteChanged` when `muted` differs from saved state.
- Calls `onGuestVideoMuteChanged` when `videoMuted` differs from saved state.
- Calls `onGuestSlotChanged` when `slot` differs from saved state.
- Calls `onGuestFeaturedChanged` when `featured` differs from saved state.
- When `sawSelf` is true, removes every saved guest that was not in the answer
  (`onGuestLeft`). Without the director entry, the answer is treated as
  partial and nothing is removed.

`pollStats()`:

- Same in-flight guard (`statsInFlight`) and thread pattern.
- GETs `<base>/getStats`, reads the `inbound` object.
- Calls `applyStats(inbound)` under the lock when alive.

`applyStats(inbound)`:

- For each stream ID key with an object value:
  - `bitrateKbps = videoBitrate_kbps + audioBitrate_kbps`
  - `resolution` string
  - packet loss = largest `packetLoss_in_percentage` over all child objects
    (per-track values)
  - calls `roomState_->onGuestStatsUpdated(...)` (unknown guests are ignored
    by the room state).

### Iframe wrapper and incoming events (1.0.27)

`prepareBrowserUrl(directorUrl)` stops the old `LocalBridgeServer` and event
 timer, starts a new server with `<directorUrl>&iframetarget=*`, starts
`eventTimer_`, and returns the loopback page URL. When the server cannot start,
the Director URL is returned and the bridge works as before (no incoming chat
or tally). It emits `directorPageReloaded()` because the wrapper page is new
and cached iframe state (tally) must be sent again. Called from
`startDirector()` and from `setReturnFeedEnabled()`, so a Return Feed reload
keeps the wrapper.

- `sendIframeCommand(json)` queues one command for the wrapper page.
- `hasIframeBridge()` is true while the loopback server runs.
- `eventTimer_` (150 ms) calls `pollServerEvents()`.
- `handleIframeEvent(event)` parses chat (`gotChat` object/string, `chat`, or an
  action with "chat") and hand events (action with "hand", `gotHand`). The
  sender is the guest label for `streamID`, else `label`/`name`/`from`, else
  `Guest`. Emits `chatReceived(sender, message)` or
  `handRaised(sender, raised)`. Outgoing `sendChat`/`sendDirectorChat` echoes are
  skipped.
- Signals: `directorStopping()`, `chatReceived(sender, message)`,
  `handRaised(sender, raised)` and `directorPageReloaded()`. The dock clears
  `guestTally_` and calls `refreshTallies()` on `directorPageReloaded()`.

## `src/core/GuestRecorder.hpp` / `.cpp`

Per-guest local ISO recording (1.0.28). OBS has no public "record one source"
output, so each recording uses the same pipeline as the Source Record plugin's
Custom ffmpeg output:

- `obs_view_create()` then `obs_view_add2(view, &ovi)` with the guest source's
  width/height (fallback: main canvas output size, even, capped 3840x2160) and
  the main output format. The OBS video thread renders the view every frame.
- `obs_view_set_source(view, 1, source)` puts the guest source in the view and
  holds a reference. `obs_source_inc_showing(source)` runs after start, and
  `obs_source_dec_showing` runs on stop.
- `audio_output_open()` creates a private stereo float audio stream at the OBS
  sample rate. `GuestRecorder::audioInputCallback` reads the guest source with
  `obs_source_get_audio_mix` and copies it (clamped) into the output mixes.
- `obs_output_create("ffmpeg_output", ...)` with `url` = `.mkv` path,
  `format_name` = `matroska`, `video_encoder` = `libx264`, `video_settings` =
  `preset=veryfast`, `video_bitrate` = 4000, `gop_size` = 120, `audio_encoder` =
  `aac`, `audio_bitrate` = 160. `obs_output_set_media(output, video, audio)`,
  `obs_output_set_mixers(output, 1)`, then `obs_output_start(output)`.
- Stop is non-blocking. `obs_output_stop` asks OBS to stop and returns at once.
  `closing` is set first so the audio callback goes silent. A UI timer calls
  `poll()` every 100 ms on the OBS UI thread. `poll()` finalizes each stopped
  recording in this order: `obs_output_release`, `audio_output_close`,
  `obs_source_dec_showing`, `obs_view_set_source(view, 1, nullptr)`,
  `obs_view_remove`, `obs_view_destroy`, release the weak source. If OBS has not
  stopped an output after 1 s, `poll()` calls `obs_output_force_stop` once and
  logs a warning after another 3 s. `shutdown()` is the only blocking stop and
  runs on unload; it waits up to 3 s in total, then releases what is left.

Manager methods:

- `start(streamId, label, source, outPath, error)`: validates the source, video
  and audio, makes a unique `iso_<label>_<yyyyMMdd-HHmmss>.mkv` path in
  `recordingDirectory()`, builds the pipeline. On failure it clears up, deletes
  a partial file and returns the reason in `error`.
- `stop(streamId)`: asks OBS to stop one guest's recording and returns at once.
  `isRecording()` is false at once. The file closes on the next `poll()`.
- `stopAll()`: asks OBS to stop every recording and returns at once.
- `poll()`: finalizes recordings that OBS has stopped. Call from a UI timer.
- `shutdown()`: stops everything and waits (bounded, about 3 s) for the files
  to close. Used by the destructor on unload.
- `isRecording(streamId)`, `activeCount()`: count only recordings that are not
  stopping yet.
- `recordingDirectory()`: OBS profile recording folder (`Output/Mode` Advanced ->
  `AdvOut/RecFilePath`, else `SimpleOutput/FilePath`; fallback `~/Videos`).
  Creates the folder with `QDir::mkpath`.

The `Recording` struct holds `streamId`, `label`, `path`, `weakSource`, `view`,
`video`, `audio`, `output`, `showingInc`, `closing`, and the stop state
(`stopRequested`, `stopRequestedNs`, `forceStopSent`, `forceStopSentNs`,
`slowLogged`).

## `src/core/LocalBridgeServer.hpp` / `.cpp`

Loopback HTTP server that wraps the Director page in an iframe.

- Binds `127.0.0.1` on a random port. Every request needs the random 32-char
  hex `token` from the page URL.
- `GET /bridge?token=...` returns the wrapper HTML: an iframe for the Director
  URL (`allow="camera; microphone; autoplay; display-capture; fullscreen; ..."`)
  and a script. The script listens to `message` events from the iframe only
  (same origin and source), filters for chat/hand events, POSTs them to
  `/event`, and polls `/poll` every 250 ms (one poll at a time) to
  `postMessage` queued commands to the iframe.
- `POST /event?token=...` stores a JSON object event (up to 100 events; oldest
  dropped).
- `GET /poll?token=...` returns and clears the queued commands as a JSON array
  (up to 200 commands; oldest dropped).
- Requests use 500 ms socket timeouts and a 100 ms accept select.
- `enqueueCommand(json)` adds a command (UI thread). `takeEvents()` drains the
  events (UI thread, from VdoBridge's `eventTimer_`).
- `stop()` closes the listen socket, calls `shutdown()` on the active client so
  a blocked `recv()` returns, joins the thread, clears the queues and clears
  the port, token and page. The server thread never touches Qt or libobs
  objects. Linking needs `ws2_32` (see `CMakeLists.txt`).

---

## `src/core/FeedbackDetector.hpp` / `.cpp`

Feedback guard for Return Feed (1.0.31). Watches the OBS program mix (mix
index 0, Track 1) with `obs_add_raw_audio_callback(...)` converted to mono
float at the OBS sample rate. The audio callback only copies samples into a
lock-free ring buffer (`writeIndex_` atomic, 16384 samples). `poll()` runs on
the OBS UI thread from `feedbackTimer_` (100 ms), fills 2048-sample frames and
runs an in-place radix-2 FFT with a Hann window.

A frame is a tone candidate when the strongest bin between 200 Hz and 5000 Hz
is at least `kMinStartDb` (-42 dBFS) and at least `kMinTonality` (6x) above the
average of the 30 surrounding bins (peak +-3 bins excluded). The candidate
keeps counting while the next frame stays within 4 % (minimum 50 Hz) of the
tone and records the peak level. It triggers when the candidate has at least
`kMinFrames` (6) frames, grew by at least `kMinRiseDb` (6 dB) since its first
frame, the current frame is at least `kTriggerDb` (-24 dBFS), and the level
did not fall more than 3 dB below the candidate peak.

All tuning constants are at the top of `FeedbackDetector.cpp`:

- `kMixIndex` (0), `kFrameSize` (2048), `kRingSize` (16384)
- `kBackgroundBins` (30), `kPeakGuardBins` (3)
- `kMinHz` (200), `kMaxHz` (5000)
- `kMinStartDb` (-42), `kTriggerDb` (-24), `kMinRiseDb` (6)
- `kMinFrames` (6), `kMinTonality` (6)
- `kFreqTolerancePct` (4), `kMinFreqToleranceHz` (50)

Methods:

- `start()`: connects the raw audio callback on mix 0. Returns false and logs
  a warning when `obs_get_audio()` is null. Resets the ring buffer and
  candidate state. Logs `[FeedbackDetector] watching OBS program audio at
  <rate> Hz` at debug level.
- `stop()`: disconnects the raw audio callback.
- `isRunning()`: true while connected.
- `poll(outHz, outPeakDb, outRiseDb)`: drains buffered samples, analyzes
  complete frames, returns true once on a trigger and fills the frequency,
  peak level and rise.

The audio callback never locks or allocates. If the UI thread stalls for more
than about 340 ms, the oldest samples are skipped.

---

## `src/core/VdoUrlBuilder.hpp` (221 lines, header only)

Namespace `vdoUrl`. Pure inline functions, no state.

| Function | Notes |
| --- | --- |
| `encodeQueryValue(value)` | Percent-encodes everything except `A-Z a-z 0-9 - _ . ~` |
| `sanitizeRoomName(name)` | Replaces every non-alphanumeric character with `_` |
| `normalizeHostUrl(hostUrl)` | Strips trailing `/`, adds `https://` when no `://` |
| `buildDirectorUrl(host, room, password, apiKey)` | Legacy 4-argument form. Adds `&cleanoutput`, optional `&api=`, then `&slotmode=1&layouts=<default layouts>` |
| `defaultLayouts()` / `defaultLayoutsJson()` | The eight default mixer layouts as `LayoutElement` lists / JSON text |
| `buildDirectorUrl(host, room, password, bitrate, codec, cleanOutput)` | 6-argument form used by the bridge. No `api` parameter |
| `buildSceneUrl(host, room, password, bitrate, codec, cleanOutput)` | `?scene=0&room=` for the output feeds |
| `buildGuestInviteUrl(host, room, password, name, pushId)` | `?room=` invite, optional `label` and `push` |
| `buildSoloViewUrl(host, streamId, label, room, password, bitrate, codec, includeAudio)` | `?view=&room=&solo...`; adds `&noaudio` when `includeAudio` is false; never adds `:s` |
| `maskUrlForLog(url)` | Replaces `password=` and `api=` values with `***` |

---

## `src/core/WinHttpGet.hpp` (180 lines, header only, `#ifdef _WIN32`)

A small HTTPS GET client on WinHTTP. OBS's Qt build has no TLS backend, so
`QNetworkAccessManager` fails in the plugin. WinHTTP uses the Windows TLS stack.

- `toWide(utf8)` / `toNarrow(utf16)`: UTF-8 <-> UTF-16 conversion.
- `class Handle`: owns one `HINTERNET` and closes it with
  `WinHttpCloseHandle` in the destructor. Not copyable. Converts to
  `HINTERNET` and has `valid()`.
- `httpGet(url, body, error, timeoutMs = 5000)`:
  1. Clears `body` and `error`.
  2. Splits the URL with `WinHttpCrackUrl`.
  3. Opens a session (user agent `vdoninja-studio/1.0`, default proxy),
     sets all four timeouts to `timeoutMs`.
  4. Connects and sends a GET. HTTPS uses `WINHTTP_FLAG_SECURE`.
  5. Reads the status. Anything outside 200..299 sets `error = "HTTP <code>"`
     and returns `false`.
  6. Reads the body in 4096-byte chunks and returns `true`.

`windows.h` / `winhttp.h` are included with `WIN32_LEAN_AND_MEAN` and
`NOMINMAX` so `std::min` / `std::max` keep working.

---

## `src/sources/VdoGuestSource.hpp` / `.cpp` (159 + 909 lines)

The guest video and audio sources.

### `struct VdoGuestSourceData`

Copyable guest state shared with the dock and bridge:

| Field | Default | Meaning |
| --- | --- | --- |
| `streamId` | empty | Stream ID |
| `label` | empty | Guest label |
| `mute` | false | Mic muted |
| `blind` | false | Camera off |
| `tally` | 0 | 0 = off, 1 = green, 2 = red |
| `bitrate` | 0.0f | kbps, 0 = no data |
| `packetLoss` | 0.0f | Percent |
| `resolution` | empty | Video resolution |

### `struct VdoGuestSourceInstance`

OBS-owned instance data for one guest source:

| Field | Meaning |
| --- | --- |
| `videoStreamId` | Stream ID for video |
| `audioStreamId` | Stream ID for audio |
| `source` | Parent `obs_source_t*` |
| `videoBrowser` | Owned private `browser_source` for video |
| `audioBrowser` | Owned private `browser_source` for audio, or `nullptr` |

### `struct VdoGuestSourceTypeEntry`

One registered dynamic source type:

| Field | Meaning |
| --- | --- |
| `typeId` | `vdoninja_guest_<sanitized label>` plus `_` if the id was used |
| `streamId` | Current stream ID of the guest |
| `label` | Guest label |
| `displayName` | `Guest Video Feed: <label>` |
| `info` | The `obs_source_info` given to `obs_register_source` |

Entries are kept for the life of the process because libobs keeps the
`type_data` pointer and has no unregister call.

### `class VdoGuestSourceManager`

Members:

- `mutable std::mutex mutex`
- `std::map<std::string, VdoGuestSourceData> guests`: cached guest data
- `std::vector<VdoGuestSourceInstance*> instances`: live instances
- `std::map<std::string, VdoGuestSourceTypeEntry*> guestTypesByLabel`
- `std::vector<std::string> usedGuestTypeIds`
- `roomState_`, `vdoBridge_`: non-owning dependency pointers

Global instance: `vdo_guest_source_manager`.

#### Free helpers (anonymous namespace in `.cpp`)

- `kAudioNone = "none"`: the audio setting value for "no audio".
- `isPlaceholderStreamId(streamId, source)`: true for empty, for an ID that
  starts with `VdoGuestSource.`, and for an ID equal to the source name.
- `firstRoomGuestId(roomState)`: first non-empty key in the room state's guest
  map, or empty.
- `buildSoloUrlForStream(...)`: reads `serverUrl` from `QSettings` and calls
  `vdoUrl::buildSoloViewUrl`.
- `guestText(key, fallback)`: reads `obs_module_text(key)` and returns
  `fallback` when the result is null, empty or equal to the key.
- `createPrivateBrowserSource(name, url, rerouteAudio)`: creates a private
  `browser_source` with `url`, `reroute_audio`, `is_local_file = false`,
  `shutdown = false`, `width` 1920, `height` 1080.

#### Manager methods

`init(roomState, vdoBridge)`: stores both pointers.

`createInstance(settings, source)`:

1. Reads `videoStreamId` and `audioStreamId`. `none` sets `audioDisabled`.
2. Drops placeholder video IDs. If the video ID is then empty, tries the legacy
   `streamId` setting (if it is not a placeholder).
3. If still empty, uses `firstRoomGuestId`. If that is empty too, logs a
   warning and returns `nullptr`.
4. Drops placeholder audio IDs and IDs that are not current room guests (when
   they differ from the video ID).
5. If audio is on and its ID is empty, audio uses the video ID.
6. Resolves labels from room state (default `Guest`); the `label` setting
   overrides the video label and, when audio uses the same stream, the audio
   label too. Reads `codec` (default `h264`) and `bitrate` (default 4000;
   values <= 0 are ignored).
7. Writes the resolved `videoStreamId` and `audioStreamId` (or `none`) back
   into the settings.
8. Builds the video URL with `includeAudio = false`, creates the video browser
   named `Guest Video Feed - <label>`, and mutes it.
9. When audio is on, builds the audio URL with `includeAudio = true` and
   creates the audio browser named `Guest Audio Feed - <label>`.
10. On a browser failure, releases what was created (audio failure releases
    the video browser) and returns `nullptr`.
11. Allocates the instance, adds both browsers as active children of `source`,
    adds the instance to `instances`, logs
    `created guest source video=... audio=... URL=...` (URL masked), and
    returns it.

`destroyInstance(instance)`:

1. Removes the instance from `instances`.
2. For the video browser and for a different audio browser: removes the active
   child link, sends `shutdown = true`, releases the OBS reference.
3. Logs `destroyed guest source video=... audio=...` and deletes the instance.

`updateInstance(instance, settings)`:

1. Reads the new video and audio IDs with the same placeholder and
   room-guest checks as create.
2. `none` disables audio and clears the audio ID.
3. Empty new video ID keeps the current video stream. Empty new audio ID, when
   audio was on, keeps the current audio stream; when audio was off, it uses
   the new video stream.
4. If nothing changed (IDs and audio-on state), writes the IDs back and returns
   `true` without recreating the browsers.
5. Otherwise: removes the instance from `instances`, shuts down and releases
   the old browsers, resolves labels/room/password/codec/bitrate, writes the
   resolved IDs to settings, and recreates the video browser (muted) and the
   audio browser (when audio is on).
6. If browser creation fails, logs a warning and returns `false`.
7. Sets the new fields on the instance, re-adds the active child links,
   puts the instance back in `instances`, logs
   `updated guest source video=... audio=...`, and returns `true`.

`clearState()`: locks, clears `guests`, logs a warning when instances are
still live.

`getGuestData(streamId)`: returns a copy, or a default `VdoGuestSourceData`
(empty `streamId`) when unknown.

`getAllGuestData()`: vector of all cached guest data.

`updateGuestData(data)`: updates the cached entry for `data.streamId`.
Unknown stream IDs are ignored; the entry is never inserted here.

Local OBS audio and tally helpers (1.0.27):

- `getGuestSource(streamId)`: non-owning parent OBS source whose `videoStreamId`
  or `audioStreamId` matches, or `nullptr`.
- `getGuestSourceAudioState(streamId)`: `found`, `volumePercent`
  (`obs_source_get_volume * 100`), `muted`, `monitorOnly` for the first match.
- `setGuestSourceVolumePercent(streamId, 0..100)`: `obs_source_set_volume` on
  every matching source (linear, 100 = 0 dB).
- `setGuestSourceMuted(streamId, muted)`: `obs_source_set_muted` (local mute).
- `setGuestSourceMonitorOnly(streamId, on)`: `obs_source_set_monitoring_type`
  `MONITOR_ONLY` or `NONE`.
- `clearOtherGuestMonitors(keepStreamId)`: turns `MONITOR_ONLY` off on every
  other guest source (matches video or audio stream ID).
- `anyGuestSourceMonitorOnly()`: true when any guest source has OBS monitoring
  set to `MONITOR_ONLY` (the Listen button or the OBS mixer).
- `isGuestSourceInScene(streamId, scene)`: `obs_scene_find_source_recursive`
  with the parent source name.

`forEachInstance(visit)`: locks the mutex and calls `visit(videoStreamId,
videoBrowser)` for each instance that has a video browser. Do not call back
into the manager from the visitor.

`buildGuestProperties(presetStreamId, presetLabel)`:

- Adds a text property `label` ("Name").
- Adds list properties `videoStreamId` ("Video Feed") and `audioStreamId`
  ("Audio Feed").
- Builds the guest list: current room guests (skipping empty IDs and IDs or
  labels that start with `VdoGuestSource.`), then cached guests not already
  listed, then the preset guest if given and not already listed.
- Adds each guest as `<label or streamId>` / value `<streamId>` to both lists.
- Adds `None` / `none` to the audio list.
- Adds a `codec` list (`h264`, `vp8`, `vp9`, `av1`) and an integer `bitrate`
  (500..20000, step 250).
- All labels use `guestText(...)` with English fallbacks.

`registerGuestSourceType(streamId, label)`:

- Returns when `streamId` is empty. Uses `streamId` as the label when the label
  is empty.
- If a type with the same label already exists, updates its `streamId` and
  adds the new guest to `guests` when it is not there yet.
- Otherwise allocates a `VdoGuestSourceTypeEntry`, sets `streamId`, `label`,
  `displayName = "Guest Video Feed: <label>"`, and a unique `typeId`.
- Fills `entry->info`:
  - `type = OBS_SOURCE_TYPE_INPUT`
  - `output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DO_NOT_DUPLICATE`
    (no `OBS_SOURCE_COMPOSITE`; libobs rejects that flag together with audio)
  - callbacks: `get_name`, `create`, `destroy`, `get_width`, `get_height`,
    `video_render`, `audio_render`, `enum_active_sources`, `get_properties2`,
    `get_defaults2`, `update`
  - `type_data = entry`
- Stores the entry in `guestTypesByLabel`, adds the guest to `guests` when
  missing, calls `obs_register_source(&entry->info)` and logs the
  registration.
- Must be called on the OBS UI thread.

`removeGuestSourceData(streamId)`: erases the guest from `guests`. The
registered source type stays.

#### OBS source callbacks (static functions)

| Callback | Behaviour |
| --- | --- |
| `guestSourceGetName` | `Guest Video Feed` (generic type) |
| `guestTypeGetName` | `entry->displayName` for a dynamic type |
| `guestSourceCreate` | Calls `createInstance` |
| `guestSourceDestroy` | Calls `destroyInstance` |
| `guestSourceGetWidth` / `GetHeight` | Size of `videoBrowser`, 0 when absent |
| `guestSourceVideoRender` | `obs_source_video_render(videoBrowser)` |
| `guestSourceAudioRender` | Copies the audio mix of `audioBrowser` (all requested mixers and channels) with `AUDIO_OUTPUT_FRAMES` frames; returns `false` when audio is pending or the timestamp is 0 |
| `guestSourceEnumActiveSources` | Reports the video browser and a different audio browser |
| `guestSourceUpdate` | Calls `updateInstance` |
| `guestSourceGetDefaults2` | `codec = h264`, `bitrate = 4000`; for a dynamic type also sets `videoStreamId`, `audioStreamId` and `label` from the entry |
| `guestSourceGetProperties2` | Calls `buildGuestProperties` with the entry's stream/label (or no preset for the generic type) |

`fillGuestSourceInfo()` sets up the generic `vdoninja_guest_source` info
struct. `vdoninja_guest_source_init(roomState, vdoBridge)` calls `init`, fills
and registers the generic type.

---

## `src/sources/VdoOutputSource.hpp` / `.cpp` (82 + 388 lines)

The room output feeds.

### `struct VdoOutputSourceInstance`

| Field | Meaning |
| --- | --- |
| `roomUrl` | Scene URL used by the browser |
| `browserName` | Private browser name |
| `source` | Parent source |
| `browser` | Owned private browser source |

### `class VdoOutputSourceManager`

Members: `roomState_` and `vdoBridge_` (non-owning). Global instance:
`vdo_output_source_manager`.

Methods:

- `init(roomState, vdoBridge)`.
- `buildDirectorUrl(settings)` (name is historical; it builds the scene URL):
  1. Reads `serverUrl` from `QSettings` (default `https://vdo.ninja`).
  2. Reads room and password from the source settings, falling back to the
     room state.
  3. Returns empty when the room is empty.
  4. Reads `codec` (default `h264`) and `bitrate` (default 4000; <= 0 ignored).
  5. Calls `vdoUrl::buildSceneUrl(server, room, password, bitrate, codec, true)`.
- `createInstance(settings, source)`: builds the URL (logs a warning and
  returns `nullptr` if empty), creates the private browser named
  `vdo_output_browser_<source name>` with `reroute_audio = true`, links it as
  an active child, stores the instance and logs the URL.
- `destroyInstance(instance)`: removes the child link, sends `shutdown = true`,
  releases the browser, logs `destroyed output source`, deletes the instance.
- `updateInstance(instance, settings)`: builds the new URL. When it is empty
  or the same as `roomUrl`, returns `true`. Otherwise shuts down and releases
  the old browser, creates a new one with the saved browser name, links it,
  updates `roomUrl` and logs `updated output source URL ...`.
- `createPrivateBrowserSource(name, url, rerouteAudio)`: private
  `browser_source` with `url`, `is_local_file = false`, `reroute_audio`,
  `shutdown = false`, `width` 1920, `height` 1080.

### Source callbacks

- `outputText(key, fallback)`: locale lookup with English fallback, like
  `guestText` in the guest source.
- `vdoninja_output_source_get_name`: `Room Output Feed`.
- `vdoninja_all_guests_source_get_name`: `All Guests Feed`.
- Create, destroy, width, height, video render, audio render, enum active
  sources and update are shared by both source types. Video renders the
  browser; audio copies the browser audio mix the same way as the guest
  source.
- Properties: `room` (text), `password` (text, password mode), `codec` (list),
  `bitrate` (int 500..20000, step 250).
- `fillOutputSourceInfo()` fills `vdoninja_output_source_info` with id
  `vdoninja_output_source`; `fillAllGuestsSourceInfo()` fills
  `vdoninja_all_guests_source_info` with id `vdoninja_all_guests_source`.
  Both use output flags
  `OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DO_NOT_DUPLICATE`.
- `vdoninja_output_source_init(roomState, vdoBridge)` calls `init`, fills both
  info structs and registers both types.

---

## `src/ui/DirectorDock.hpp` / `.cpp` (273 + 2142 lines)

A `QWidget` shown in the OBS dock. All UI text uses `QObject::tr(...)`.

The dock code is split across three `.cpp` files. The class is still declared in `DirectorDock.hpp`:

- `DirectorDock.cpp`: constructor, login panel, room bar, guest table, room management, and most slots.
- `DirectorDockShows.cpp`: rundown and preset save and load (`saveShow`, `loadShow`, `refreshShowCombos`, `onSaveRundown` and the other show and preset slots).
- `DirectorDockFeedback.cpp`: Return Feed feedback guard (`updateFeedbackDetector`, `onFeedbackTick`, `onFeedbackDetected`) and `collectPreflightIssues`.

`formatHealth` is an `inline` function in `DirectorDock.hpp`, so all three files can use it.

### Widgets

| Member | Type | Role |
| --- | --- | --- |
| `loginPanel` | `QWidget*` | Shown before connecting |
| `serverComboBox` | `QComboBox*` | `vdo.ninja (default)` with data `https://vdo.ninja`, or `Self-hosted...` with data `custom` |
| `customUrlEdit` | `QLineEdit*` | Custom server URL, shown when `custom` is selected |
| `connectButton` | `QPushButton*` | "Connect to vdo.ninja" |
| `fullUIContainer` | `QWidget*` | Shown after connecting |
| `roomNameEdit` | `QLineEdit*` | Room name |
| `roomPasswordEdit` | `QLineEdit*` | Password field (hidden until "Password protected" is checked), password echo mode |
| `roomBar_` | `QWidget*` | Room bar: four named zones (Room, Output, Share, Feed) and the overflow button |
| `startButton` | `QPushButton*` | Primary button: "Start Room" (blue), or "Stop Room" (red, asks first) while the room runs |
| `copyInviteButton` | `QToolButton*` | "Invite" with a drop-down menu |
| `overflowButton_` | `QToolButton*` | Ellipsis icon button (accessible name "More options") with `overflowMenu_` |
| `overflowMenu_` | `QMenu*` | Settings..., Room management ✓, ISO recording ▸, Preflight check, Details table ✓, Hide Director page ✓, Guest audio... |
| `layoutButton_` | `QToolButton*` | "Layout: <name>", opens the 3 x 3 preview grid; disabled until the room runs |
| `bitrateBar` | `QWidget*` | Room-wide bitrate controls inside the Output zone, disabled until the room runs |
| `roomBitrateSpin` | `QSpinBox*` | 0..20000, step 250, suffix ` kbps`, 0 shows "No limit" |
| `bitrateApplyButton` | `QPushButton*` | "Apply" |
| `sceneSelectorSpin` | `QSpinBox*` | Named `sceneSelectorSpin`, 1..8, "Program Scene" |
| `bottomStack` | `QStackedWidget*` | Page 0 = guest table, page 1 = room management |
| `guestTable` | `QTableWidget*` | 6 read-only columns (see below) |
| `roomManagementPanel` | `QWidget*` | "Room Management" page |
| `roomTable` | `QTableWidget*` | Columns Room, Status, Action |
| `roomStateManager_`, `vdoBridge_` | raw pointers | Non-owning |
| `guests` | `std::vector<VdoGuestSourceData>` | Cached dock guest list |
| `roomStarted` | `bool` | UI state (login panel or full UI) |
| `roomRunning_` | `bool` | Room runs (Start/Stop text, enabled/disabled room controls) |

### Guest table columns (header)

0 Name, 1 Tally, 2 Slot, 3 Bitrate, 4 Resolution, 5 Health.
The table is read-only (no buttons or editors). Header resizing is stretch,
rows are selectable. Its selection and the tile selection are one model,
stored in `selectedGuestIds_` (`std::set<std::string>`). `applySelection`,
`setTableSelection` and `updateSelectionActions` keep the table, the wall and
the selected-guest actions in sync. The tile overlay and the Guests menu hold
all guest actions.

### Signals

| Signal | When |
| --- | --- |
| `guestJoined(streamId, label)` | `onGuestJoined` |
| `guestLeft(streamId)` | `onGuestLeft` |
| `tallyChanged(streamId, tally)` | `onTallyChanged` |
| `micToggled(streamId, mute)` | `onMicToggled` |
| `blindToggled(streamId, blind)` | `onBlindToggled` |
| `guestKicked(streamId)` | `onGuestKicked` |
| `guestOnAirToggled(streamId, onAir)` | `onGuestOnAirToggled` |

Guest tile controls: the **Layout** button in the view row opens a popover with
a 3 x 3 grid of previews for the automatic layout and the eight mixer layouts.
Clicking one calls `VdoBridge::sendLayoutCommand(index)` (0 = automatic) and
closes the popover. The button and grid are disabled until the room starts. The
guest wall signals are wired to `sendSetSlotCommand`, `sendSoloVideoCommand` and
the clipboard.

### Constructor

Builds the login panel (title, subtitle, server row, custom URL edit, connect
button), then `fullUIContainer` with the room bar, bitrate bar, and
`bottomStack` (guest table page and room management page). Calls
`loadSettings()` and starts with the login panel (`setRoomStarted(false)`).

`setupRoomBar()` creates `roomBar_` with four named zone frames:
- **Room**: room name, "Password" toggle, password field, and the one primary
  `startButton` (Start Room / Stop Room). Stop asks for confirmation.
- **Output**: "Scene" label next to `sceneSelectorSpin`, `bitrateBar`, and the
  "Auto-add new guests" checkbox.
- **Share**: `copyInviteButton` ("Invite"; menu: Guest invite, Guest invite with
  a name..., Guest invite with a stream ID..., separator, Co-director link).
- **Feed**: "Return feed" checkbox (routes OBS program audio to all guests and
  adds `&noaudio` to the director URL) and the Talkback button.
The trailing `overflowButton_` opens `overflowMenu_`, filled in
`setupGuestPage` on `aboutToShow`.

`setupBitrateBar()` creates the short "Bitrate" label, spin box (suffix
" kbps", 0 = "No limit"), Apply button and tooltip. It lives in the Output zone
and is disabled until the room runs.

`setupGuestTable()` creates the guest table and sets headers.

`setupRoomManagement()` creates the room table and the "Back to Guests" button.
The page is opened from the overflow menu (`actRoomManagement_`).

### Slots and methods

| Method | Behaviour |
| --- | --- |
| `onConnect()` | Reads the server URL (custom field or combo data), saves `serverUrl` in `QSettings`, calls `setRoomStarted(true)`. |
| `onStartRoom()` | Sanitizes the room name with `sanitizeRoomName`, stores it in the field, saves settings, sets room name and password in `RoomStateManager`, builds a `DirectorConfig` with the saved server URL, calls `vdoBridge_->startDirector`. On success: sets `roomRunning_ = true`, calls `updateRoomControls()` (Stop Room, room fields off, bitrate and Layout on) and refreshes the room table. Returns early when the name is empty. |
| `onDisconnect()` | Sets `roomRunning_ = false`, calls `updateRoomControls()`, clears the wall and preview, calls `vdoBridge_->stopDirector`, calls `clearGuestSession()`, returns to the guest page, refreshes the room table, calls `setRoomStarted(false)` (shows the login panel). |
| `updateRoomControls()` | Sets the Start/Stop text, style and tooltip, and enables or disables the room fields, `bitrateBar`, `layoutBar_` and `layoutButton_` from `roomRunning_`. Called from `setRoomStarted`, `onStartRoom` success and `onDisconnect`. |
| `onApplyRoomBitrate()` | `vdoBridge_->sendBitrateCommand("*", roomBitrateSpin->value())`. |
| `onCopyInvite()` / `onCopyInviteWithName()` / `onCopyInviteWithId()` | Call `copyInviteLink` with no name, a typed name, or a sanitized stream ID used as both name and push ID. |
| `copyInviteLink(name, pushId)` | Warns when the room name is empty. Reads `serverUrl` from `QSettings`, uses the password only when the password field is visible, builds the invite with `buildGuestInviteUrl`, copies it to the clipboard and shows a "Guest link copied" tooltip. |
| `onCopyCoDirectorLink()` | Warns when the room name is empty. Builds a director URL with no API key using the 4-argument `buildDirectorUrl`, copies it and shows a tooltip. |
| `onOpenSettings()` | `QInputDialog` for the vdo.ninja URL, filled with the current URL. Saves it as `serverUrl` and updates the combo box / custom field. Opened from the overflow menu. |
| `onSceneSelectorChanged(scene)` | Saves `programScene` in `QSettings`. |
| `onToggleRoomManagement()` | Switches `bottomStack` between page 0 and 1 and keeps `actRoomManagement_` in step. |
| `onTerminateRoom()` | Asks for confirmation (default No). Stops the director if active, calls `clearGuestSession()`, resets the room UI to the disconnected state and shows the login panel. |
| `onGuestOnAirToggled(streamId, onAir)` | Emits `guestOnAirToggled`. |
| `loadSettings()` | Loads `serverUrl` (selects the matching combo entry or `custom` plus the URL field), `roomName`, `roomPassword`, `programScene` and `returnFeedEnabled`. |
| `saveSettings()` | Saves `roomName`, `roomPassword` and `serverUrl` (custom field text when `custom`). |
| `setRoomStarted(started)` | Shows the login panel or the full UI. |
| `setRoomStateManager(manager)` | Stores the pointer and installs the three callbacks. Each callback queues work to the GUI thread with `QMetaObject::invokeMethod(..., Qt::QueuedConnection)`. |
| `setVdoBridge(bridge)` | Stores the pointer. |
| `getGuestData()` | Returns the dock's cached `guests` vector. |

### Guest table helpers

`addGuestRow(data)`:

- Returns when a row already shows this `streamId` (stored in `Qt::UserRole`
  of column 0).
- Adds a row:
  - column 0: label, `UserRole` = stream ID
  - column 1: `Green` (tally 1), `Red` (tally 2) or `Off`
  - column 2: slot text (`Slot N` or `No slot`, from `RoomStateManager`).
  - column 3: bitrate text item (`formatBitrate`).
  - column 4: resolution text item (`formatResolution`).
  - column 5: Health text item (`formatHealth`: Good/Fair/Poor from bitrate and packet loss).
- Appends `data` to `guests`.

All cells are plain read-only items. The state callback keeps the slot, bitrate,
resolution and health text in sync with `RoomStateManager`.

`removeGuestRow(streamId)`: removes the matching table row and the matching
entry in `guests`, and drops the guest from `selectedGuestIds_`.

`refreshGuestTable()`: rebuilds the table from `guests`.

`refreshRoomTable()`: when the room is active, shows one row with the room
name (or "(unnamed)"), status "Active" and a Terminate button wired to
`onTerminateRoom`.

### Show bar helpers (1.0.22)

The guest page has a second row (`showRow`) above the layout row:

- `rundownCombo_` / `presetCombo_` (editable). `saveShow(group, combo)`
  stores guests by label (slot, muted, blinded, onAir) plus scene and layout
  under `QSettings` groups `rundowns` and `presets`. `loadShow` matches guests
  by label (stream IDs change on reconnect), applies slots always, and applies
  mute/blind/output only for rundowns (`full = true`).
- `actAutoLayout_`: checkable `QAction` in the Show menu. When on,
  `applyLayoutForCount()` picks layout by guest count (1->1, 2->5, 3-4->7,
  5+->8, else 0) on join and leave.
- `talkbackButton_` (hold): pressed saves the Return Feed state and forces it on;
  released restores it. The API has no per-guest talkback, so this goes to all guests.
- Selected actions use `selectedGuestIds()` (the shared tile/table selection in
  `selectedGuestIds_`): `onAddSelected`, `onRemoveSelected`, `onMuteSelected`
  (toggle), `onMuteAll`. The checkboxes and hidden buttons became persistent
  `QAction` members (`actAddSelected_`, `actRemoveSelected_`, `actMuteSelected_`,
  `actAddAll_`, `actRemoveAll_`, `actMuteAll_`, `actActiveSpeaker_`,
  `actAutoLayout_`, `actUndoRemove_`, `actDetailsTable_`, `actHidePage_`,
  `actGuestAudio_`, `actPreflight_`, `actSaveShow_`, `actSavePreset_`); menus and
  shortcuts trigger them.
- `onUndoRemove()`: re-adds `lastRemovedId_` for 10 seconds (`undoTimer_`).
  The tile **More** menu "Kick from room" and "Take all off air" ask for confirm.
- Hotkeys are set on the actions: Ctrl+Shift+A/R/M for on air/off air/mute
  selected, Ctrl+Z for undo. The menus show them.
- `onAirIds_` mirrors the wall on-air state for leave/kick handling and undo.
- `leftAtMs_` stores leave times by label. A join with the same label within
  60 seconds shows a reconnect banner.
- `showBanner(text)` and `refreshBanner()`: one banner area (`bannerLabel_` in
  the show row). A transient message (undo, reconnect, auto-add, chat, ISO)
  lasts 6 seconds (`bannerTimer_`). After it, `poorText_` from
  `updateLiveAlerts()` shows in orange.
- `setGuestOnAir(streamId, onAir)` updates `onAirIds_` and calls
  `refreshTallies()`.

### Hide Director page, chat, and live show tools (1.0.27)

- `actHidePage_` ("Hide Director page", QSettings key `hideDirectorPage`, default
  true): in `updatePreview()` the Director page view is skipped while it is checked.
  Controls still work; the Director page keeps its hidden CSS.
- Chat: `chatEdit_`, `chatToGuestCheck_`, `onSendChat()`, and
  `sendChatText(text, fromQuickButton)`. It calls `VdoBridge::sendChatCommand`
  (all guests) or `VdoBridge::sendDirectorChatCommand` (first selected guest).
  The **Quick** menu sends "You are live", "Please mute", "30 seconds" or
  "Wrap up" through the same path. `chatLog_` is a read-only `QPlainTextEdit`
  (64 px high) that shows sent lines and the `VdoBridge::chatReceived` /
  `handRaised` signals. Room, scene and toggles persist in QSettings; there is
  no settings file.
- ISO recording: `recorder_` is a `GuestRecorder`. The **ISO** `QToolButton`
  menu is rebuilt in `aboutToShow`: **Stop all ISO recordings**, then one
  checkable **Record ISO: <name>** / **Stop ISO: <name>** action per guest.
  `toggleIsoForGuest(streamId)` starts or stops one guest with
  `GuestRecorder::start/stop`, needs `getGuestSource(streamId)`, and writes the
  result or error to the banner. Started recordings also add a chat-log line
  with the file path. `stopAllIso()` runs on Disconnect and Terminate;
  `onGuestLeft()` stops that guest's recording. Both return at once;
  `isoTimer_` (100 ms) calls `recorder_->poll()` to close stopped files. The
  destructor stops `isoTimer_` and calls `recorder_->shutdown()`.
- `onOpenGuestAudio()` opens a modal dialog with one row per room guest:
  **Volume** (slider 0-100 %, calls `VdoGuestSourceManager::setGuestSourceVolumePercent`),
  **Local mute** (`setGuestSourceMuted`) and **Listen**
  (`clearOtherGuestMonitors` then `setGuestSourceMonitorOnly`). Listen is
  guarded to one guest at a time: turning it on for one row clears Monitor Only
  on the others, but their buttons keep the state from when the dialog opened.
  All three controls are disabled when the guest has no OBS guest source.
  Values come from `getGuestSourceAudioState`.
- Active speaker: `actActiveSpeaker_` (QSettings `activeSpeaker`, default
  false) and `speakerTimer_` (300 ms, `onSpeakerTick()`). A volmeter
  (`obs_volmeter_create(OBS_FADER_LOG)`, callback `speakerMeterCallback`) is
  attached to each guest's OBS source (`getGuestSource`). The loudest guest
  above -40 dB becomes `highlightedSpeaker_`; the old speaker is un-highlighted
  and the new one highlighted with `VdoBridge::sendSoloVideoCommand` (toggle),
  only when the room state's `isFeatured` differs and not more than once per
  3 seconds (`speakerToggledAt_`). `clearSpeakerMeters()` detaches and destroys
  all meters on toggle off, disconnect, terminate and in the destructor.
- Feedback guard: `feedbackDetector_` and `feedbackTimer_` (100 ms,
  `onFeedbackTick()`). `updateFeedbackDetector()` runs the detector while
  Return Feed is on (checkbox or held talkback) and the room is active.
  `onFeedbackDetected()` logs `[FeedbackDetector] feedback detected ... Return
  Feed turned off`, clears `talkbackActive_`, unchecks Return Feed (or calls
  `setReturnFeedEnabled(false)` for talkback only), stops the detector and
  shows the banner `Feedback detected (<hz> Hz): Return Feed turned off`. It is
  called from the Return Feed checkbox, talkback, `onStartRoom()`,
  `onDisconnect()`, `onTerminateRoom()` and the destructor stops the detector.
- Preflight: `collectPreflightIssues()` returns room not running, muted or
  blinded guests, guests not in `onAirIds_`, guests with health `Poor`,
  password missing (password field empty or hidden), Return Feed on, Return Feed
  on while `anyGuestSourceMonitorOnly()` is true (a local feedback path), and
  OBS not streaming or recording. **Preflight check** in the overflow menu shows the list in a
  `QMessageBox`.
- Live alerts: `updateLiveAlerts()` sets `poorText_` to "Poor connection:
  <names>" and calls `refreshBanner()`. The state callback compares the new
  health with `lastHealth_` and shows a banner once when a guest turns `Poor`.
  Both use the same banner area as the transient notices.
- Tally: `refreshTallies()` (public) compares each guest against the current
  OBS program scene (`obs_frontend_get_current_scene`) and preview scene
  (`obs_frontend_get_current_preview_scene`) with
  `VdoGuestSourceManager::isGuestSourceInScene`, plus `onAirIds_`. Tally is 2
  (red, `onair`) when in the output or program scene, 1 (green, `standby`) when
  only in the preview scene, else 0 (`off`). A change is sent with
  `VdoBridge::sendGuestTallyCommand` and updates the table Tally column.
  `plugin-main.cpp` calls `refreshTallies()` on program and preview scene
  changes.

### State display helpers

- `formatBitrate(kbps)`: `—` when <= 0, otherwise `<n> kbps`.
- `formatResolution(resolution)`: `—` when empty.

### Room state event handlers (called on the GUI thread via queued calls)

- `onGuestJoined(streamId, label)`: builds a default `VdoGuestSourceData`,
  adds the row and emits `guestJoined`. When the **Auto-add to output** 
  setting is enabled in the dock room bar, the guest is also added to the 
  output scene (using the currently selected scene number 1-8).
- `onGuestLeft(streamId)`: takes the guest out of the output first (if on air),
  records the leave time for the reconnect check, removes the row and emits
  `guestLeft`. Runs auto layout. A banner names the guest.
- `onTallyChanged(streamId, tally)`: updates the tally text and emits
  `tallyChanged`.
- `onMicToggled(streamId, mute)`: updates the mute button text and emits
  `micToggled`.
- `onBlindToggled(streamId, blind)`: updates the blind button text and emits
  `blindToggled`.
- `onGuestKicked(streamId)`: removes the row and emits `guestKicked`.

### State callback installed in `setRoomStateManager`

The `onGuestStateChangedCallback` lambda updates the row for the stream ID. It
also tracks health in `lastHealth_`, shows a banner when a guest turns `Poor`,
and calls `updateLiveAlerts()`:

- Tally text: from `guestTally_` (2 `Red`, 1 `Green`, else `Off`).
- Mute button: `Unmute` when `isMuted`, otherwise `Mute`.
- Blind button: `Unblind` when `isBlinded`, otherwise `Blind`.
- Column 4 button text: `Slot <n>` when `slot > 0`, otherwise `No slot`.
- Column 5 item text: `formatBitrate(bitrateKbps)`.
- Column 6 item text: `formatResolution(resolution)`.
- Column 7 item text: `formatHealth(bitrateKbps, packetLossPct)`.

---

## `src/ui/GuestWall.hpp` / `.cpp`

The wall of live guest tiles for the dock.

- `struct GuestTileState`: `streamId`, `label`, `muted`, `blinded`, `onAir`,
  `slot` (0 = no slot), `featured` (highlight), `bitrateKbps`, `packetLossPct`,
  `resolution`.
- One OBS display draws all tiles. Each tile has a private low-bitrate
  `browser_source` (solo view, no audio) painted with a QPainter overlay.
- Overlay contents: slot badge (colored like the mixer), name chip, state
  badges (`ON AIR`, `HIGHLIGHT`, `HIDDEN`, `MUTED`, `CAM OFF`), stats chip and
  a single-row toolbar with three buttons: **Mute/Unmute**, **On air/Off air**
  and **More**, each with a line icon (mic/mic-off, on-air/off-air, ellipsis).
  **More** opens a `QMenu` with Camera off/on, Hide from room/Show in room,
  Highlight, Copy stream ID, Copy solo link, Rename… and **Kick from room**
  (red icon and text, asks first) (`Action*` enum, `openMoreMenu`,
  `runTileAction`).
- Selection: a selected tile has a blue inner border. Click the tile body to
  select only that tile; Ctrl+click toggles it. `selectionChanged(ids)` is
  emitted after a body click, and `setSelectedIds` mirrors the dock's shared
  selection onto the tiles.
- Signals: `muteRequested`, `blindRequested`, `onAirRequested`, `kickRequested`,
  `slotChangeRequested`, `swapSlotsRequested`, `highlightRequested`,
  `soloLinkRequested`, `hideRequested`, `renameRequested`, `countChanged`,
  `selectionChanged`.
- Mouse handling: click a button to send its request; click the slot badge to
  open the slot menu (No slot, Slot 1-10); press the tile body and drag onto
  another tile to swap slots; click the tile body without a drag to select it.

## `src/ui/DockIcons.hpp` / `.cpp` and `src/ui/icons`

The 25 line icons from `docs/ui-review/icons` live in `src/ui/icons` and are
built into the plugin by `src/ui/icons.qrc` (prefix `/vdoninja`). The SVGs use
`currentColor`, which Qt does not resolve, so `DockIcons::icon(name, size,
color)` and `DockIcons::pixmap(name, size, color)` replace it with a real
colour and render with `QSvgRenderer` at the screen pixel density. The default
colour is the theme text colour. White is used on the blue/red buttons and red
`#ff6b6b` for Kick. Icons are 16 px in the dock, buttons, menus and the tile
overlay (the overlay scales its own to the tile). The tile overlay draws the
pixmaps in `GuestWall::paintOverlay`; the dock sets `QIcon` on its buttons and
`QAction`s. The plugin links `Qt6::Svg`.

## `src/ui/DirectorPreview.hpp` / `.cpp`

Shows the hidden Director browser source inside a Qt widget. It draws through
an OBS display and forwards mouse and wheel input to the page, so the full
Director page can be used inside the dock (the "Director page" view).

## Data and build files

### `data/vdoninja-studio.json`

Plugin metadata read by OBS: name `vdoninja-studio`, version, author,
homepage, license, binary `vdoninja-studio.dll`, data folder `vdoninja-studio`.

### `data/locale/en-US.ini`

Flat `Key="Value"` lines (no INI section header). OBS's text lookup does not
support sections, and in the test OBS still returned raw keys, so the code has
built-in English fallbacks for every key:

- `VdoGuestSource.Name` = "Guest Video Feed"
- `VdoGuestSource.VideoStream` = "Video Feed"
- `VdoGuestSource.AudioStream` = "Audio Feed"
- `VdoGuestSource.Text` = "Name"
- `VdoGuestSource.None` = "None"
- `VdoGuestSource.Codec` = "Codec"
- `VdoGuestSource.Bitrate` = "Bitrate (kbps)"
- `VdoAllGuestsSource.Name` = "All Guests Feed"
- `VdoOutputSource.Name` = "Room Output Feed"
- `VdoOutputSource.Room` = "Room"
- `VdoOutputSource.Password` = "Password"
- `VdoOutputSource.Codec` = "Codec"
- `VdoOutputSource.Bitrate` = "Bitrate (kbps)"
- `DirectorDock.Title` = "VDO.Ninja Director"

### `buildspec.json`

Pins dependency versions and hashes:

- OBS Studio 31.1.1 source
- prebuilt obs-deps `2025-07-11`
- Qt6 `2025-07-11`
- plugin version, name, author, website

### `CMakeLists.txt`

- Includes the template bootstrap and Windows build helpers.
- Finds libobs, obs-frontend-api, obs-browser (quiet), Qt6
  Widgets/Core/Gui/Network.
- Locates `nlohmann/json.hpp` inside `.deps/obs-deps-*`.
- Builds the MODULE target `vdoninja-studio` from the six `.cpp` files with
  C++20.
- Links libobs, obs-frontend-api, Qt6 Widgets/Core/Gui and `winhttp`;
  links obs-browser when found.
- Turns on AUTOMOC, AUTOUIC and AUTORCC.
- Calls `set_target_properties_plugin` to generate the JSON and copy
  resources.

### `CMakePresets.json`

- `windows-msvc`: Visual Studio 17 2022, x64, build folder `build`,
  `CMAKE_BUILD_TYPE=RelWithDebInfo`, frontend API and Qt enabled.
- `windows-msvc-release`: builds configuration `RelWithDebInfo`.

### `cmake/`

The OBS plugin template helpers:

- `cmake/common/bootstrap.cmake`: version and build-number setup.
- `cmake/common/buildspec_common.cmake`: downloads dependencies to `.deps/`,
  builds and installs `obs-frontend-api`.
- `cmake/windows/buildspec.cmake`: Windows dependency file names and
  destinations.
- `cmake/windows/*`, `cmake/common/compiler_common.cmake`,
  `helpers_common.cmake`, `osconfig.cmake`, `buildnumber.cmake`:
  compiler flags, helper functions, install rules.
- `cmake/windows/resources/resource.rc.in`: DLL version resource template.
- `cmake/.CMakeBuildNumber`: build number.

### `vdoninja-studio-installer.iss`

Inno Setup script. Installs the DLL, JSON and locale to the paths listed in
the README. `InstallDelete` and `UninstallDelete` remove legacy paths and
leftover files so an uninstall leaves no load error in OBS.

### `.github/workflows/build.yml`

CI: configure with `windows-msvc`, build with `windows-msvc-release`, upload
`vdoninja-studio.dll` and `vdoninja-studio.json` as artifacts.

### Other files

- `spec.md`: original technical specification for the plugin.
- `Improve.md`: old code review notes (some points are already fixed; for
  example the plugin no longer injects JavaScript and uses the remote API).
- `docs/Vdo - API reference - Ninja Docs.md`: VDO.Ninja remote API reference.
- `.planning/`: phase plans, summaries and verification notes from earlier
  work.
