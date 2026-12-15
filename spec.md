# Technical Specification: VDO.Ninja Studio (OBS Studio Plugin)



## 1. Overview & Objective

**VDO.Ninja Studio** is a native C++ OBS Studio plugin that fully encapsulates VDO.Ninja inside OBS. It eliminates the need for external browsers, manual URL parameter construction, or standalone browser sources by providing:

1. A native **Qt6 Director Dock** for room management, guest invites, telemetry, and remote guest control.

2. A custom **OBS Source (`vdoninja_guest_source`)** that binds to specific guests by name/ID and outputs isolated video and audio tracks directly into OBS scenes and the OBS Audio Mixer.

3. Automated **OBS-to-VDO.Ninja synchronization**, including live Tally Lights and a Mix-Minus return feed.



---



## 2. Architecture & Design Decisions



### 2.1 Media & Signaling Strategy (Managed CEF + IFrame API)

Rather than implementing a custom C++ WebRTC stack (`libwebrtc`/`libdatachannel`) and maintaining VDO.Ninja's proprietary signaling protocol, this plugin leverages OBS's built-in **Chromium Embedded Framework (`obs-browser` / `QCef`)**:

* **Signaling & Control Plane:** Hosted inside a hidden or docked `QCefWidget` running the VDO.Ninja Director URL (`https://vdo.ninja...` or a user-configured self-hosted instance).

* **Control Bridge:** Two-way communication with the embedded VDO.Ninja instance via the **VDO.Ninja remote API** (`https://api.vdo.ninja/<apiKey>/...`): HTTP commands out, `getDetails` polling in. No JavaScript injection is used, because a browser source is a top-level page and VDO.Ninja only handles `postMessage` commands inside an iframe.

* **Media Plane:** Each `vdoninja_guest_source` wraps an internal, managed `browser_source` instance (`obs_source_create_private("browser_source", ...)`). The plugin dynamically constructs and updates the internal solo-view URL (`&view=<streamID>&solo&cleanoutput...`) and proxies the resulting video textures and audio buffers directly out of the custom OBS source.



### 2.2 High-Level Component Diagram

```text

+-------------------------------------------------------------------+



|                           OBS Studio                              |

|                                                                   |

|  +-----------------------------+   +---------------------------+  |

|  |   Director Dock (Qt6 UI)    |   |  Custom OBS Source        |  |

|  |  - Room Name / Password     |   |  (vdoninja_guest_source)  |  |

|  |  - Copy Invite Link         |   |  - Property: Guest Select |  |

|  |  - Guest Control Strips     |   |  - Output: Video + Audio  |  |

|  |  - Return Feed Toggle       |   |  - Tally Light Listener   |  |

|  +--------------+--------------+   +-------------+-------------+  |

|                 |                                |                |

|                 v                                v                |

|  +-------------------------------------------------------------+  |

|  |                 RoomStateManager (Singleton)                |  |

|  |  - Active Room Config & Signaling Server URL                |  |

|  |  - Thread-safe Guest Registry (StreamID, Label, Stats)      |  |

|  |  - Event Dispatcher (GuestJoined, GuestLeft, TallyChanged)  |  |

|  +--------------+----------------------------------------------+  |

|                 | (JS Injection & postMessage Bridge)             |

|                 v                                                 |

|  +-------------------------------------------------------------+  |

|  |        Headless / Embedded Director QCefWidget              |  |

|  +-------------------------------------------------------------+  |

+-------------------------------------------------------------------+

```



---



## 3. Target Environment & Dependencies

* **OBS Studio Target:** OBS Studio 30.0+ (`libobs`, `obs-frontend-api`, `obs-browser` headers)

* **Language Standard:** C++20

* **Build System:** CMake 3.22+ (using standard `obs-plugintemplate` structure)

* **UI Framework:** Qt 6 (`Qt6::Widgets`, `Qt6::Core`, `Qt6::Gui`)

* **Platforms:** Windows (MSVC), macOS (Clang/Universal), Linux (GCC/Clang)



---



## 4. Core Modules & File Structure



```text

vdoninja-studio/

├── CMakeLists.txt

├── data/

│   └── locale/

│       └── en-US.ini

└── src/

&#x20;   ├── plugin-main.cpp              # OBS module entry/exit, source & dock registration

&#x20;   ├── core/

&#x20;   │   ├── RoomStateManager.hpp/.cpp # Central state, guest registry, persistence (obs_data_t)

&#x20;   │   └── VdoBridge.hpp/.cpp       # JS injection & postMessage JSON parser for VDO.Ninja API

&#x20;   ├── sources/

&#x20;   │   └── VdoGuestSource.hpp/.cpp  # Custom OBS source wrapping private browser_source

&#x20;   └── ui/

&#x20;       └── DirectorDock.hpp/.cpp    # Main Qt6 QDockWidget


```



---



## 5. Detailed Functional Specifications



### 5.1 `RoomStateManager` (Central State & Persistence)

* **Data Structures:**

&#x20; ```cpp

&#x20; struct GuestInfo {

&#x20;     std::string streamId;

&#x20;     std::string label;

&#x20;     bool isConnected = false;

&#x20;     bool isMuted = false;

&#x20;     bool isBlinded = false;

&#x20;     bool isInProgram = false;

&#x20;     int bitrateKbps = 0;

&#x20;     int packetLossPct = 0;

&#x20;     std::string resolution; // e.g., "1920x1080@60"

&#x20; };

&#x20; ```

* **Persistence:** Uses `obs_frontend_add_save_callback` to save and load room settings (`room_name`, `room_password`, `custom_host_url`, `default_bitrate`) into OBS's global or scene-collection JSON config.

* **Thread Safety:** All guest map reads/writes must be guarded by a `std::mutex` because CEF callbacks execute on the browser/UI thread while OBS source ticks execute on the video/audio threads.



### 5.2 `VdoBridge` (VDO.Ninja remote API)

Verified against the VDO.Ninja source (`lib.js::targetGuest`, `lib.js::oscClient`, `main.js`) on 2026-12-14.

* **Initialization:** Loads `https://<host>/?director=<room>&password=<pass>&cleanoutput&api=<key>` in a private `browser_source`. The page connects to `wss://api.vdo.ninja:443` and joins with `<key>`.

* **Outbound Commands (C++ -> HTTP):** `GET https://api.vdo.ninja/<key>/<action>/<target>/<value>`, sent with `Qt6::Network`:

  * `mic` + target `<streamId>` + value `true` (mute), `false` (unmute), `toggle`

  * `video` + target `<streamId>` + value `true` (camera off) or `false` (camera on). This is the "blind" control; the action name `blind` does not exist.

  * `hangup` + target `<streamId>`. This is the "kick" control; the action name `kick` does not exist.

  * `bitrate` + target `null` + value `<kbps>`. The API applies this to every incoming stream. It has no per-guest bitrate command, so a per-guest target is refused instead of changing the whole room.

  * `display` + target `<streamId>` + value `true`/`false`: hides or shows the room for that guest.

* **Inbound State (HTTP poll):** two requests every 2.5 s.

  * `GET https://api.vdo.ninja/<key>/getDetails`: a JSON object keyed by guest stream ID, with `label`, `muted`, `videoMuted`, `localStream`, `featured` and `slot`. New keys call `RoomStateManager::onGuestJoined`; missing keys call `onGuestLeft` only when the same answer contains the director's `localStream` entry, so a timeout cannot wipe the list.

  * `GET https://api.vdo.ninja/<key>/getStats`: `{"inbound": {<streamId>: {...}}, "outbound": {...}}`. Each inbound entry has `resolution` (text, e.g. `1920 x 1080 @ 30`), `videoBitrate_kbps` and `audioBitrate_kbps`. The bridge adds the two bitrates and reports the worst `packetLoss_in_percentage` of the per-track entries, then calls `RoomStateManager::onGuestStatsUpdated`.

* **Not available through this API:** tally (`sceneState`) and per-guest bitrate. Both exist only on the iframe API, which needs the Director page inside an iframe.



### 5.3 `VdoGuestSource` (`obs_source_info`)

* **Registration:** Registered as `OBS_SOURCE_TYPE_INPUT` with capability flags:

&#x20; `OBS_SOURCE_VIDEO`

* **Properties (`obs_properties_t`):**

&#x20; * `guest_stream_id` (`OBS_PROPERTY_LIST`): Dynamically populated from `RoomStateManager::getConnectedGuests()`. Includes a `"Refresh List"` button (`OBS_PROPERTY_BUTTON`).

&#x20; * `video_quality` (`OBS_PROPERTY_LIST`): Options for `1080p60`, `1080p30`, `720p60`, `Audio Only`.

&#x20; * `custom_bitrate` (`OBS_PROPERTY_INT`): Slider (`500` to `10000` kbps, default `4000`).

&#x20; * `buffer_delay_ms` (`OBS_PROPERTY_INT`): Jitter buffer override (`0` to `1000` ms, default `0`).

* **Internal Private Source Management:**

&#x20; * Creates a private `browser_source` (`obs_source_create_private`) configured with `reroute_audio = true` so audio routes directly through `VdoGuestSource` into the OBS Audio Mixer.

&#x20; * Constructs URL: `https://<host>/?view=<streamId>&room=<room>&password=<pass>&solo&cleanoutput&bitrate=<bitrate>&codec=h264`

&#x20; * Implements `video_render` by calling `obs_source_video_render(internal_browser_source)`. Implements `get_width` and `get_height` by returning `obs_source_get_width` / `obs_source_get_height` of the private source, so OBS shows the browser picture with the right size.

&#x20; * The source owns its data (`VdoGuestSourceInstance`): `create` allocates it, `destroy` releases the private `browser_source` and frees it. No other code holds a pointer to the guest source data.

&#x20; * Audio forwarding (`obs_source_add_audio_capture_callback` -> `obs_source_output_audio`) is not implemented yet; the source declares video only.

* **Automated Tally Light:**

&#x20; * Subscribes to `OBS_FRONTEND_EVENT_SCENE_CHANGED` and `OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED`.

&#x20; * Checks `obs_source_showing(source)` (active on Program output). When state changes, triggers `VdoBridge::setTally(streamId, isShowing)`.



### 5.4 `DirectorDock` (Qt6 UI)

* **Registration:** Registered via `obs_frontend_add_dock_by_id("vdoninja_director_dock", "VDO.Ninja Director", dockWidget)`.

* **UI Layout:**

&#x20; 1. **Header / Room Bar:**

&#x20;    * `QLineEdit` for Room Name & Password (masked toggle).

&#x20;    * `QPushButton` ("Start Room" / "Disconnect").

&#x20;    * `QPushButton` ("Copy Guest Invite") -> Copies `https://<host>/?room=<room>&password=<pass>` to `QApplication::clipboard()`.

&#x20;    * Settings Gear Icon -> Opens modal for Custom Server URL (e.g., self-hosted VDO.Ninja) and Default Guest Video Settings.

&#x20;    * Room video bitrate bar: `QSpinBox` (`0` to `20000` kbps, `0` shows "No limit") and an "Apply" button. Apply calls `VdoBridge::sendBitrateCommand("*", kbps)`, which sends `bitrate/null/<kbps>` to the room, or `bitrate/null/true` when the value is `0`. The bar is enabled only while a room runs, because the API applies `bitrate` to every incoming stream and has no per-guest bitrate command.

&#x20; 2. **Return Feed (Mix-Minus) Bar:**

&#x20;    * Toggle switch: `"Send OBS Program to Guests"`.

&#x20;    * When enabled, starts OBS Virtual Camera (`obs_frontend_start_virtualcam()`) or routes a hidden publisher `browser_source` pointing to `&room=<room>&push=OBS_Director&device=OBS Virtual Camera&noaudio` (or selected monitor audio track) so guests see the live show without hearing their own echo.

&#x20; 3. **Guest List (`QScrollArea`):**

&#x20;    * Dynamically adds/removes rows in the DirectorDock guest table as guests connect/disconnect.

&#x20;    * Each row shows: Guest Name, Live Tally indicator dot (Red = Live, Green = Connected), Mute Mic button, Blind Video button, read-only Bitrate text (`1234 kbps`), read-only Resolution text (`1920 x 1080 @ 30`), and Kick button. A dash (`-`) means no data yet. Both texts come from the `getStats` poll; the VDO.Ninja API has no per-guest bitrate command, so the row has no bitrate control.



---



## 6. Edge Cases & Error Handling

1. **Guest Reconnects with Same Label:** If a guest drops and rejoins with a new `streamId` but the same display label, `VdoGuestSource` should optionally match by `label` fallback if the saved `streamId` is offline.

Use code with caution.

2. OBS Shutdown: Ensure all private browser_source instances are released via obs_source_release() and QCefWidget is destroyed cleanly in obs_module_unload() to prevent CEF subprocess hangs on exit.

3. Missing obs-browser Plugin: Check obs_get_module("obs-browser") on startup. If missing or disabled, display a clear error banner in DirectorDock rather than crashing on null QCef pointers.



7. Implementation Milestones for Coding Agent



• Milestone 1 (Scaffold & Build): Initialize CMake project using obs-plugintemplate, verify compilation against libobs, obs-frontend-api, and Qt6, and register an empty DirectorDock and vdoninja_guest_source.

• Milestone 2 (CEF Bridge & Room State): Implement RoomStateManager and VdoBridge to load the VDO.Ninja Director URL, inject the postMessage listener, and parse guest join/leave events into C++ structs.

• Milestone 3 (Custom Guest Source): Implement VdoGuestSource wrapping a private browser_source, dynamic guest dropdown property, video rendering, and isolated audio routing to the OBS Audio Mixer.

• Milestone 4 (Director Dock UI & Controls): Build DirectorDock in Qt6, wiring Mute, Blind, Bitrate, Kick, and Copy Invite buttons to VdoBridge.

• Milestone 5 (Tally & Return Feed): Hook OBS_FRONTEND_EVENT_SCENE_CHANGED for live Tally Light signaling and implement the OBS Virtual Camera return feed toggle.



<FollowUp>

If you'd like me to expand on any part of this spec before you hand it to your agent, let me know:

* **CMake & `obs-browser` header setup** (specifically how to link against OBS's internal `QCef` headers on Windows/macOS/Linux)

* **Exact VDO.Ninja IFrame API payloads** (generating a verified lookup table of `postMessage` commands and event schemas)

* **Mix-Minus audio routing details** (how to route a specific OBS audio monitor/bus into the guest return feed without echo)

</FollowUp>



