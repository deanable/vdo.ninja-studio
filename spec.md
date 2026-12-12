Here is a complete, production-ready spec.md file tailored for an AI coding agent. It uses the pragmatic Managed CEF/Browser + IFrame API architecture (which avoids rewriting WebRTC codecs in C++ while delivering a 100% native OBS user experience).

You can save this directly as spec.md in your project root and instruct your agent to scaffold the repository from it.

markdown

\# Technical Specification: VDO.Ninja Studio (OBS Studio Plugin)



\## 1. Overview \& Objective

\*\*VDO.Ninja Studio\*\* is a native C++ OBS Studio plugin that fully encapsulates VDO.Ninja inside OBS. It eliminates the need for external browsers, manual URL parameter construction, or standalone browser sources by providing:

1\. A native \*\*Qt6 Director Dock\*\* for room management, guest invites, telemetry, and remote guest control.

2\. A custom \*\*OBS Source (`vdoninja\_guest\_source`)\*\* that binds to specific guests by name/ID and outputs isolated video and audio tracks directly into OBS scenes and the OBS Audio Mixer.

3\. Automated \*\*OBS-to-VDO.Ninja synchronization\*\*, including live Tally Lights and a Mix-Minus return feed.



\---



\## 2. Architecture \& Design Decisions



\### 2.1 Media \& Signaling Strategy (Managed CEF + IFrame API)

Rather than implementing a custom C++ WebRTC stack (`libwebrtc`/`libdatachannel`) and maintaining VDO.Ninja's proprietary signaling protocol, this plugin leverages OBS's built-in \*\*Chromium Embedded Framework (`obs-browser` / `QCef`)\*\*:

\* \*\*Signaling \& Control Plane:\*\* Hosted inside a hidden or docked `QCefWidget` running the VDO.Ninja Director URL (`https://vdo.ninja...` or a user-configured self-hosted instance).

\* \*\*Control Bridge:\*\* Two-way communication between C++ and the embedded VDO.Ninja instance via the \*\*VDO.Ninja IFrame API\*\* (`window.postMessage` / `window.addEventListener('message', ...)`), injected via custom JS (`ExecuteJavaScript`).

\* \*\*Media Plane:\*\* Each `vdoninja\_guest\_source` wraps an internal, managed `browser\_source` instance (`obs\_source\_create\_private("browser\_source", ...)`). The plugin dynamically constructs and updates the internal solo-view URL (`\&view=<streamID>\&solo\&cleanoutput...`) and proxies the resulting video textures and audio buffers directly out of the custom OBS source.



\### 2.2 High-Level Component Diagram

```text

+-------------------------------------------------------------------+



|                           OBS Studio                              |

|                                                                   |

|  +-----------------------------+   +---------------------------+  |

|  |   Director Dock (Qt6 UI)    |   |  Custom OBS Source        |  |

|  |  - Room Name / Password     |   |  (vdoninja\_guest\_source)  |  |

|  |  - Copy Invite Link         |   |  - Property: Guest Select |  |

|  |  - Guest Control Strips     |   |  - Output: Video + Audio  |  |

|  |  - Return Feed Toggle       |   |  - Tally Light Listener   |  |

|  +--------------+--------------+   +-------------+-------------+  |

|                 |                                |                |

|                 v                                v                |

|  +-------------------------------------------------------------+  |

|  |                 RoomStateManager (Singleton)                |  |

|  |  - Active Room Config \& Signaling Server URL                |  |

|  |  - Thread-safe Guest Registry (StreamID, Label, Stats)      |  |

|  |  - Event Dispatcher (GuestJoined, GuestLeft, TallyChanged)  |  |

|  +--------------+----------------------------------------------+  |

|                 | (JS Injection \& postMessage Bridge)             |

|                 v                                                 |

|  +-------------------------------------------------------------+  |

|  |        Headless / Embedded Director QCefWidget              |  |

|  +-------------------------------------------------------------+  |

+-------------------------------------------------------------------+

```



\---



\## 3. Target Environment \& Dependencies

\* \*\*OBS Studio Target:\*\* OBS Studio 30.0+ (`libobs`, `obs-frontend-api`, `obs-browser` headers)

\* \*\*Language Standard:\*\* C++17

\* \*\*Build System:\*\* CMake 3.22+ (using standard `obs-plugintemplate` structure)

\* \*\*UI Framework:\*\* Qt 6 (`Qt6::Widgets`, `Qt6::Core`, `Qt6::Gui`)

\* \*\*Platforms:\*\* Windows (MSVC), macOS (Clang/Universal), Linux (GCC/Clang)



\---



\## 4. Core Modules \& File Structure



```text

vdoninja-studio/

├── CMakeLists.txt

├── data/

│   └── locale/

│       └── en-US.ini

└── src/

&#x20;   ├── plugin-main.cpp              # OBS module entry/exit, source \& dock registration

&#x20;   ├── core/

&#x20;   │   ├── RoomStateManager.hpp/.cpp # Central state, guest registry, persistence (obs\_data\_t)

&#x20;   │   └── VdoBridge.hpp/.cpp       # JS injection \& postMessage JSON parser for VDO.Ninja API

&#x20;   ├── sources/

&#x20;   │   └── VdoGuestSource.hpp/.cpp  # Custom OBS source wrapping private browser\_source

&#x20;   └── ui/

&#x20;       ├── DirectorDock.hpp/.cpp    # Main Qt6 QDockWidget

&#x20;       └── GuestControlWidget.hpp/.cpp # Per-guest UI strip (mute, blind, bitrate, stats)

```



\---



\## 5. Detailed Functional Specifications



\### 5.1 `RoomStateManager` (Central State \& Persistence)

\* \*\*Data Structures:\*\*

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

\* \*\*Persistence:\*\* Uses `obs\_frontend\_add\_save\_callback` to save and load room settings (`room\_name`, `room\_password`, `custom\_host\_url`, `default\_bitrate`) into OBS's global or scene-collection JSON config.

\* \*\*Thread Safety:\*\* All guest map reads/writes must be guarded by a `std::mutex` because CEF callbacks execute on the browser/UI thread while OBS source ticks execute on the video/audio threads.



\### 5.2 `VdoBridge` (CEF \& VDO.Ninja IFrame API)

\* \*\*Initialization:\*\* Loads `https://<host>/?director=<room>\&password=<pass>\&cleanoutput\&api` inside a `QCefWidget` (obtained via `obs\_browser\_init\_panel()`).

\* \*\*Inbound Events (JS -> C++):\*\* Injects a `window.addEventListener("message", ...)` listener that forwards VDO.Ninja JSON events to C++ via a bound JS callback:

&#x20; \* `push-connection` / `view-connection`: Registers or removes a `GuestInfo` entry in `RoomStateManager`.

&#x20; \* `director-state` / `stats`: Updates resolution, bitrate, and packet loss per `streamId`.

&#x20; \* `track-muted` / `video-blinded`: Syncs UI button states if a guest mutes themselves locally.

\* \*\*Outbound Commands (C++ -> JS):\*\* Executes `iframe.contentWindow.postMessage({...}, '\*')` for:

&#x20; \* `{"action": "mic", "target": "<streamId>", "value": "toggle"}`

&#x20; \* `{"action": "blind", "target": "<streamId>", "value": "toggle"}`

&#x20; \* `{"action": "kick", "target": "<streamId>"}`

&#x20; \* `{"action": "bitrate", "target": "<streamId>", "value": <kbps>}`

&#x20; \* `{"action": "tally", "target": "<streamId>", "value": true|false}`



\### 5.3 `VdoGuestSource` (`obs\_source\_info`)

\* \*\*Registration:\*\* Registered as `OBS\_SOURCE\_TYPE\_INPUT` with capability flags:

&#x20; `OBS\_SOURCE\_VIDEO | OBS\_SOURCE\_AUDIO | OBS\_SOURCE\_CUSTOM\_DRAW | OBS\_SOURCE\_DO\_NOT\_DUPLICATE`

\* \*\*Properties (`obs\_properties\_t`):\*\*

&#x20; \* `guest\_stream\_id` (`OBS\_PROPERTY\_LIST`): Dynamically populated from `RoomStateManager::getConnectedGuests()`. Includes a `"Refresh List"` button (`OBS\_PROPERTY\_BUTTON`).

&#x20; \* `video\_quality` (`OBS\_PROPERTY\_LIST`): Options for `1080p60`, `1080p30`, `720p60`, `Audio Only`.

&#x20; \* `custom\_bitrate` (`OBS\_PROPERTY\_INT`): Slider (`500` to `10000` kbps, default `4000`).

&#x20; \* `buffer\_delay\_ms` (`OBS\_PROPERTY\_INT`): Jitter buffer override (`0` to `1000` ms, default `0`).

\* \*\*Internal Private Source Management:\*\*

&#x20; \* Creates a private `browser\_source` (`obs\_source\_create\_private`) configured with `reroute\_audio = true` so audio routes directly through `VdoGuestSource` into the OBS Audio Mixer.

&#x20; \* Constructs URL: `https://<host>/?view=<streamId>\&room=<room>\&password=<pass>\&solo\&cleanoutput\&bitrate=<bitrate>\&codec=h264`

&#x20; \* Implements `video\_render` by calling `obs\_source\_video\_render(internal\_browser\_source)` and intercepts/forwards audio frames via `obs\_source\_add\_audio\_capture\_callback` -> `obs\_source\_output\_audio`.

\* \*\*Automated Tally Light:\*\*

&#x20; \* Subscribes to `OBS\_FRONTEND\_EVENT\_SCENE\_CHANGED` and `OBS\_FRONTEND\_EVENT\_PREVIEW\_SCENE\_CHANGED`.

&#x20; \* Checks `obs\_source\_showing(source)` (active on Program output). When state changes, triggers `VdoBridge::setTally(streamId, isShowing)`.



\### 5.4 `DirectorDock` (Qt6 UI)

\* \*\*Registration:\*\* Registered via `obs\_frontend\_add\_dock\_by\_id("vdoninja\_director\_dock", "VDO.Ninja Director", dockWidget)`.

\* \*\*UI Layout:\*\*

&#x20; 1. \*\*Header / Room Bar:\*\*

&#x20;    \* `QLineEdit` for Room Name \& Password (masked toggle).

&#x20;    \* `QPushButton` ("Start Room" / "Disconnect").

&#x20;    \* `QPushButton` ("Copy Guest Invite") -> Copies `https://<host>/?room=<room>\&password=<pass>` to `QApplication::clipboard()`.

&#x20;    \* Settings Gear Icon -> Opens modal for Custom Server URL (e.g., self-hosted VDO.Ninja) and Default Guest Video Settings.

&#x20; 2. \*\*Return Feed (Mix-Minus) Bar:\*\*

&#x20;    \* Toggle switch: `"Send OBS Program to Guests"`.

&#x20;    \* When enabled, starts OBS Virtual Camera (`obs\_frontend\_start\_virtualcam()`) or routes a hidden publisher `browser\_source` pointing to `\&room=<room>\&push=OBS\_Director\&device=OBS Virtual Camera\&noaudio` (or selected monitor audio track) so guests see the live show without hearing their own echo.

&#x20; 3. \*\*Guest List (`QScrollArea`):\*\*

&#x20;    \* Dynamically adds/removes `GuestControlWidget` rows as guests connect/disconnect.

&#x20;    \* Each row shows: Guest Name, Live Tally indicator dot (Red = Live, Green = Connected), Telemetry label (`1080p60 | 4.1 Mbps`), Mute Mic button, Blind Video button, Bitrate slider popover, and Kick button.



\---



\## 6. Edge Cases \& Error Handling

1\. \*\*Guest Reconnects with Same Label:\*\* If a guest drops and rejoins with a new `streamId` but the same display label, `VdoGuestSource` should optionally match by `label` fallback if the saved `streamId` is offline.

Use code with caution.

2\. OBS Shutdown: Ensure all private browser\_source instances are released via obs\_source\_release() and QCefWidget is destroyed cleanly in obs\_module\_unload() to prevent CEF subprocess hangs on exit.

3\. Missing obs-browser Plugin: Check obs\_get\_module("obs-browser") on startup. If missing or disabled, display a clear error banner in DirectorDock rather than crashing on null QCef pointers.



7\. Implementation Milestones for Coding Agent



• Milestone 1 (Scaffold \& Build): Initialize CMake project using obs-plugintemplate, verify compilation against libobs, obs-frontend-api, and Qt6, and register an empty DirectorDock and vdoninja\_guest\_source.

• Milestone 2 (CEF Bridge \& Room State): Implement RoomStateManager and VdoBridge to load the VDO.Ninja Director URL, inject the postMessage listener, and parse guest join/leave events into C++ structs.

• Milestone 3 (Custom Guest Source): Implement VdoGuestSource wrapping a private browser\_source, dynamic guest dropdown property, video rendering, and isolated audio routing to the OBS Audio Mixer.

• Milestone 4 (Director Dock UI \& Controls): Build DirectorDock and GuestControlWidget in Qt6, wiring Mute, Blind, Bitrate, Kick, and Copy Invite buttons to VdoBridge.

• Milestone 5 (Tally \& Return Feed): Hook OBS\_FRONTEND\_EVENT\_SCENE\_CHANGED for live Tally Light signaling and implement the OBS Virtual Camera return feed toggle.



<FollowUp>

If you'd like me to expand on any part of this spec before you hand it to your agent, let me know:

\* \*\*CMake \& `obs-browser` header setup\*\* (specifically how to link against OBS's internal `QCef` headers on Windows/macOS/Linux)

\* \*\*Exact VDO.Ninja IFrame API payloads\*\* (generating a verified lookup table of `postMessage` commands and event schemas)

\* \*\*Mix-Minus audio routing details\*\* (how to route a specific OBS audio monitor/bus into the guest return feed without echo)

</FollowUp>



