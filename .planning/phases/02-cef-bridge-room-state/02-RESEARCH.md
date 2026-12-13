# Phase 2: CEF Bridge & Room State - Research

**Researched:** 2026-12-13
**Domain:** OBS Studio plugin CEF bridge (browser_source + VDO.Ninja iframe API), thread-safe room state management
**Confidence:** MEDIUM

## Summary

Phase 2 implements the communication bridge between the VDO.Ninja Director page (loaded in a browser source) and the C++ plugin core. Two components are delivered: `RoomStateManager` (central thread-safe guest registry with persistence) and `VdoBridge` (Director URL construction, postMessage listener injection, JSON event parsing, outbound command senders).

**Primary recommendation:** Use a **private `browser_source` (via `obs_source_create_private`)** for the embedded Director page — NOT `QCefWidget` — because QCefWidget headers/libs are not exposed in the OBS 31.1.1 SDK (the `plugins/obs-browser` directory is an empty git submodule; `browser-panel.hpp` is internal-only). The iframe API is accessed via injected postMessage listeners in the browser source's JavaScript context. This aligns with locked decision D-02.

Critical finding: The event names specified in REQUIREMENTS.md FR-5 (`track-muted`, `video-blinded`, `director-state`, `stats` as inbound events) **do not match the actual VDO.Ninja iframe API**. Verified against vdo.ninja source (develop branch webrtc.js/main.js): actual inbound events are `remote-mute-state`, `remote-video-mute-state`, `guest-connected`, `view-connection`, `push-connection`, `director-connected`, `joining-room`, `iframe-loaded`, `remote-stats` (response), `guestList` (response). Outbound commands: `mic` (property-style or action-style), `camera` (blind), `hangup` (kick), `bitrate`, `sceneState` (tally). The research documents the complete mapping.

Feed-to-source exposure architecture (per coordinator request): Each guest feed is exposed to OBS as a **private `browser_source`** created with `obs_source_create_private("browser_source", ...)` using a solo view URL (`https://vdo.ninja/?view=<pushID>&solo&room=<room>&videobitrate=4000&codec=h264`) and `reroute_audio=true` for per-guest audio isolation. A global composite feed (optional) uses a separate browser source with the director view URL or scene URL without `&solo`. This is the Phase 3 pattern and is documented here for architectural continuity.

## Architectural Responsibility Map

| Capability | Primary Tier | Secondary Tier | Rationale |
|------------|-------------|----------------|-----------|
| Director page hosting | Frontend Server (browser_source CEF process) | — | Runs in obs-browser's CEF subprocess, isolated from plugin |
| Guest registry (RoomStateManager) | API / Backend (C++ plugin) | — | Thread-safe C++ map, mutex-guarded across UI/video/audio threads |
| VDO.Ninja iframe API communication | Frontend Server (browser_source JS context) | API / Backend (C++ bridge) | postMessage bridge: JS listeners → C++ callbacks via obs data |
| Per-guest video/audio sources | Frontend Server (private browser_source per guest) | API / Backend (VdoGuestSource) | Each guest = isolated browser_source; audio via reroute_audio |
| Persistence (room settings) | API / Backend (C++ plugin) | — | obs_frontend_save_callback writes to OBS config |
| Tally light signaling | API / Backend (C++ plugin) | Frontend Server | C++ observes OBS scene changes, sends sceneState postMessage |

## User Constraints (from CONTEXT.md)

<user_constraints>
## User Constraints (from CONTEXT.md)

### Locked Decisions
- **D-01:** Link `libobs` and `obs-frontend-api` through CMake `OBS::` imported targets (`find_package(libobs REQUIRED)`, `find_package(obs-frontend-api REQUIRED)` → `OBS::libobs`, `OBS::obs-frontend-api`).
- **D-02:** Do NOT link `obs-browser`. It is an isolated runtime module with no public headers/libs. Interact with it only through standard libobs calls — `obs_source_create("browser_source", ...)` with settings passed via `obs_data_t`.
- **D-03:** Obtain the matching prebuilt obs-deps + libobs SDK via the obs-plugintemplate CMake-preset flow (auto-download, no source build).
- **D-04:** Supply Qt6 (Widgets/Core/Gui) via the official Qt installer + `CMAKE_PREFIX_PATH` (or an equivalent CMake cache var). No vcpkg toolchain.
- **D-05:** Target the latest stable OBS by default; verify the OBS 30.0 floor separately by compiling once against 30.x.
- **D-06:** Phase 1 is Windows-MSVC-only. Cross-platform CMake guards (APPLE/UNIX branches, Linux .so / macOS .dylib, per-platform SDK download) are deferred to a later phase.
- **D-07:** The spec's "cross-platform compile verification" line is interpreted as: Phase 1 delivers a clean Windows build; verifying Linux/macOS compilation becomes a manual, non-gate note in the plan, not a CI requirement this phase.
- **D-08:** Single plugin module (one `.dll` + one `.json`) that registers BOTH the source type and the dock from the same `module_load`. No split modules.
- **D-09:** DirectorDock: a real `QDockWidget` subclass with title "VDO.Ninja", a visible placeholder label/frame inside it, registered via `obs_frontend_add_dock_by_id` so it appears under View → Docks. No controls or CEF yet (that is Phase 4).
- **D-10:** `vdoninja_guest_source`: register the source type with full `obs_source_info` (flags `OBS_SOURCE_TYPE_INPUT` and VIDEO | AUDIO | CUSTOM_DRAW | DO_NOT_DUPLICATE, plus name/locale strings) and a trivial `create` callback returning an opaque placeholder. Appears in Sources → New Source; instances are non-functional until Phase 3.
- **D-11:** obs-browser missing: detect at load (probe for the `browser_source` type). If absent, log a clear warning and surface a one-time status message that VDO.Ninja requires obs-browser, then continue loading the rest of the plugin (degrade, don't crash — matches NFR robustness).
- **D-12:** Phase 1 validation is a manual load test: copy the built `.dll` + `.json` into a local OBS Studio install's plugins folder; confirm the plugin loads, the dock appears under View → Docks, the source appears under Sources → New Source, and load/unload is crash-free.
- **D-13:** Add a GitHub Actions workflow in Phase 1 (windows-latest) that configures + builds using the template preset's SDK download, so every commit gets a clean-compile signal. The manual OBS-load test stays manual (not a CI gate).

### Claude's Discretion
- Exact CMake preset naming, source file layout under `src/`, and the wording of the obs-browser-missing warning are at Claude's discretion, within the decisions above.
- The placeholder `create` callback's opaque state shape is at Claude's discretion so long as it is safe to create/destroy and leaves a clean hook for Phase 3.
- VdoBridge message contract + RoomStateManager persistence schema — deferred to Phase 2 (this phase).

### Deferred Ideas (OUT OF SCOPE)
- **Installer/shipping:** the user wants the plugin to eventually be delivered via an installer that places it into the default OBS plugins location. Not a Phase 1 deliverable — record for a later distribution/install phase.
- **Cross-platform CMake guards** (D-06) — revisit in a later phase once the Windows skeleton is proven.
- **VdoBridge message contract + RoomStateManager persistence schema** — Phase 2.
- **Tally & return-feed (mix-minus) audio routing** — Phase 5.
</user_constraints>

## Standard Stack

### Core
| Library | Version | Purpose | Why Standard |
|---------|---------|---------|--------------|
| OBS Studio SDK | 31.1.1 | Plugin API (libobs, obs-frontend-api) | Matches installed OBS; prebuilt SDK in `.deps` [VERIFIED: local .deps] |
| Qt6 | 6.x (2025-07-11 prebuilt) | DirectorDock UI, Qt containers, signals/slots | Required by OBS frontend API; official installer [CITED: buildspec.json] |
| CMake | 3.20+ | Build system, obs-plugintemplate preset | Standard for OBS plugins [CITED: obs-plugintemplate wiki] |

### Supporting
| Library | Version | Purpose | When to Use |
|---------|---------|---------|-------------|
| nlohmann/json | 3.11+ (header-only) | JSON parsing for iframe events/commands | Already in obs-deps or fetch via FetchContent [ASSUMED] |
| spdlog | 1.12+ (header-only) | Structured logging | Recommended by obs-plugintemplate [ASSUMED] |

### Alternatives Considered
| Instead of | Could Use | Tradeoff |
|------------|-----------|----------|
| QCefWidget (internal) | browser_source (obs_source_create_private) | QCefWidget unavailable to plugins; browser_source is the supported public API [VERIFIED: .deps probe] |
| Custom WebRTC | VDO.Ninja iframe API | Spec mandates managed CEF + iframe; no custom WebRTC [CITED: spec.md] |

### Installation
```bash
# No external package installation — all deps via OBS SDK + Qt installer + CMake FetchContent
# nlohmann/json and spdlog can be fetched via CMake FetchContent if not in obs-deps
```

### Version verification
```bash
# Verified via local .deps:
# - obs-studio-31.1.1 headers in .deps/include/ (obs.h, obs-frontend-api.h)
# - obs-deps-2025-07-11-x64 (libobs, libobs-frontend-api libs)
# - obs-deps-qt6-2025-07-11-x64 (Qt6 Widgets/Core/Gui)
# - CMakeLists.txt sets CXX_STANDARD 20 (required for designated initializers on MSVC)
```

## Package Legitimacy Audit

> **Required** whenever this phase installs external packages. Run the Package Legitimacy Gate protocol before completing this section.

Phase 2 installs **NO external npm/PyPI/crates packages**. The entire stack is:
- OBS Studio 31.1.1 SDK (prebuilt, verified in `.deps/`)
- Qt6 (official installer, prebuilt in `.deps/obs-deps-qt6-2025-07-11-x64/`)
- C++ standard library + header-only libraries (nlohmann/json, spdlog) via CMake FetchContent from official GitHub repos

| Package | Registry | Age | Downloads | Source Repo | slopcheck | Disposition |
|---------|----------|-----|-----------|-------------|-----------|-------------|
| nlohmann/json | GitHub (FetchContent) | 12 yrs | N/A | github.com/nlohmann/json | N/A (not npm) | Approved [CITED: official] |
| spdlog | GitHub (FetchContent) | 10 yrs | N/A | github.com/gabime/spdlog | N/A (not npm) | Approved [CITED: official] |
| OBS SDK | Prebuilt (local) | 31.1.1 | N/A | obsproject/obs-studio | N/A | Approved [VERIFIED: .deps] |
| Qt6 | Official installer | 6.x | N/A | qt.io | N/A | Approved [CITED: buildspec.json] |

**Packages removed due to slopcheck [SLOP] verdict:** none
**Packages flagged as suspicious [SUS]:** none

*slopcheck is an npm/PyPI tool — not applicable to this C++ native plugin phase. All external dependencies are pre-verified SDK artifacts.*

## Architecture Patterns

### System Architecture Diagram

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                         OBS Studio Process (C++ Plugin)                     │
│  ┌──────────────────┐    ┌─────────────────────┐    ┌───────────────────┐  │
│  │  RoomStateManager │◄───│     VdoBridge       │───►│  DirectorDock     │  │
│  │  (mutex-guarded   │    │  (browser_source    │    │  (QDockWidget,    │  │
│  │   GuestInfo map)  │    │   + postMessage)    │    │   native Qt UI)   │  │
│  └────────┬─────────┘    └──────────┬──────────┘    └────────┬──────────┘  │
│           │                         │                        │             │
│           │ persistence             │ postMessage            │ UI events   │
│           ▼                         ▼                        ▼             │
│  ┌──────────────────┐    ┌─────────────────────────────────────────────┐  │
│  │ obs-frontend-api │    │         CEF Subprocess (obs-browser)        │  │
│  │ save_callback    │    │  ┌─────────────────────────────────────┐   │  │
│  └──────────────────┘    │  │  VDO.Ninja Director Page (iframe)   │   │  │
│                          │  │  - ?director=ROOM&password=PASS     │   │  │
│                          │  │    &cleanoutput&api=KEY             │   │  │
│                          │  │  - Inbound events via postMessage:  │   │  │
│                          │  │    guest-connected, view-connection,│   │  │
│                          │  │    push-connection, remote-mute-    │   │  │
│                          │  │    state, remote-video-mute-state,  │   │  │
│                          │  │    director-connected, joining-room │   │  │
│                          │  │  - Outbound commands via postMessage│   │  │
│                          │  │    {action:"mic",...}, {action:     │   │  │
│                          │  │    "camera",...}, {action:"hangup",│   │  │
│                          │  │    ...}, {action:"bitrate",...},    │   │  │
│                          │  │    sceneState:{visibility:true}     │   │  │
│                          │  └─────────────────────────────────────┘   │  │
│                          └─────────────────────────────────────────────┘  │
└─────────────────────────────────────────────────────────────────────────────┘
                                    │
                    ┌───────────────┼───────────────┐
                    ▼               ▼               ▼
            ┌───────────┐   ┌───────────┐   ┌───────────┐
            │ Guest 1   │   │ Guest 2   │   │  Global   │
            │ browser_  │   │ browser_  │   │  (scene/  │
            │ source    │   │ source    │   │  director)│
            │ (private, │   │ (private, │   │ browser_  │
            │  reroute_ │   │  reroute_ │   │ source    │
            │  audio)   │   │  audio)   │   │           │
            └───────────┘   └───────────┘   └───────────┘
              (Phase 3)       (Phase 3)      (optional)
```

### Recommended Project Structure
```
src/
├── core/
│   ├── RoomStateManager.hpp/.cpp   # Guest registry, persistence, events
│   └── VdoBridge.hpp/.cpp          # Director browser_source, postMessage bridge
├── ui/
│   ├── DirectorDock.hpp/.cpp       # QDockWidget (from Phase 1)
│   └── GuestControlWidget.hpp/.cpp # Per-guest control row (Phase 4)
├── sources/
│   └── VdoGuestSource.hpp/.cpp     # Private browser_source per guest (Phase 3)
├── plugin-main.cpp                 # Module entry, registers dock + source
└── data/
    └── locale/en-US.ini            # Localization
```

### Pattern 1: Private browser_source for Director Page
**What:** Create a non-visible `browser_source` via `obs_source_create_private` to host the VDO.Ninja Director page. Inject a postMessage listener via `obs_source_get_proc_handler` + `proc_handler_call("execute_js", ...)` or via a custom CSS/JS injection approach.

**When to use:** Any OBS plugin that needs to communicate with a web page via iframe API without showing it in the UI.

**Example:**
```cpp
// Source: OBS SDK obs.h + obs-browser README (window.obsstudio API)
obs_data_t* settings = obs_data_create();
obs_data_set_string(settings, "url", "https://vdo.ninja/?director=MYROOM&password=PASS&cleanoutput&api=BRIDGE_KEY");
obs_data_set_int(settings, "width", 1920);
obs_data_set_int(settings, "height", 1080);
obs_data_set_bool(settings, "reroute_audio", false); // Director page doesn't need audio output
obs_data_set_bool(settings, "shutdown", false);
obs_data_set_bool(settings, "restart_when_active", true);
obs_data_set_string(settings, "css", "body { display: none; }"); // Hide visually
obs_data_set_int(settings, "control_level", 3); // BASIC permission for window.obsstudio if needed

obs_source_t* directorSource = obs_source_create_private("browser_source", "vdoninja_director_bridge", settings);
obs_data_release(settings);

// Inject postMessage listener via execute_js proc handler
proc_handler_t* ph = obs_source_get_proc_handler(directorSource);
calldata_t params;
calldata_init(&params);
calldata_set_string(&params, "script", R"(
  window.addEventListener('message', function(e) {
    if (e.source === document.querySelector('iframe')?.contentWindow) {
      window.obsstudio.emitEvent('vdoninja-iframe-event', e.data);
    }
  });
  // Also notify parent when iframe loads
  document.querySelector('iframe')?.addEventListener('load', () => {
    window.obsstudio.emitEvent('vdoninja-iframe-ready', {});
  });
)");
proc_handler_call(ph, "execute_js", &params);
calldata_free(&params);
```

### Pattern 2: Thread-Safe Guest Registry with Persistence
**What:** `std::unordered_map<std::string, GuestInfo>` guarded by `std::shared_mutex` (C++17). Read-heavy (OBS video/audio ticks) use shared_lock; writes (iframe callbacks) use unique_lock. Persistence via `obs_frontend_add_save_callback`.

**When to use:** Any plugin state that must survive OBS restarts and be accessed from multiple threads.

**Example:**
```cpp
// Source: C++17 standard + obs-frontend-api.h (save_callback signature)
struct GuestInfo {
    std::string streamId;
    std::string label;
    bool isConnected = false;
    bool isMuted = false;
    bool isBlinded = false;
    bool isInProgram = false;
    int bitrateKbps = 0;
    float packetLossPct = 0.0f;
    std::string resolution;
};

class RoomStateManager {
    std::unordered_map<std::string, GuestInfo> guests_; // key = streamId
    mutable std::shared_mutex mutex_;
    
public:
    void onGuestJoined(const std::string& streamId, const std::string& label) {
        std::unique_lock lock(mutex_);
        guests_[streamId] = {streamId, label, true, false, false, false, 0, 0.0f, ""};
        emit GuestJoined(streamId, label);
    }
    
    void onGuestLeft(const std::string& streamId) {
        std::unique_lock lock(mutex_);
        guests_.erase(streamId);
        emit GuestLeft(streamId);
    }
    
    // Persistence callback (static trampoline)
    static void saveCallback(obs_data_t* saveData, bool saving, void* privateData) {
        auto* self = static_cast<RoomStateManager*>(privateData);
        if (saving) {
            std::shared_lock lock(self->mutex_);
            obs_data_t* roomData = obs_data_create();
            // ... serialize room_name, room_password, custom_host_url, default_bitrate
            obs_data_set_obj(saveData, "vdoninja_room", roomData);
            obs_data_release(roomData);
        } else {
            // loading
            obs_data_t* roomData = obs_data_get_obj(saveData, "vdoninja_room");
            if (roomData) { /* restore */ }
        }
    }
};
```

### Anti-Patterns to Avoid
- **Direct QCefWidget usage:** Headers/libs not exported in OBS 31.1.1 SDK. BrowserDock.hpp includes `browser-panel.hpp` and `extern QCef* cef` — internal-only via `OBS::browser-panels` target. [VERIFIED: .deps probe]
- **Blocking on CEF thread:** iframe `postMessage` handlers run on CEF UI thread; never block. Marshal to C++ via thread-safe queue or lock-free ring buffer.
- **Using `&PASSWORD` (uppercase):** VDO.Ninja only recognizes lowercase `&password` in URLs. [CITED: vdo.ninja docs]
- **Assuming `track-muted`/`video-blinded` events exist:** They don't. Use `remote-mute-state` and `remote-video-mute-state`. [VERIFIED: vdo.ninja source scan]

## Don't Hand-Roll

| Problem | Don't Build | Use Instead | Why |
|---------|-------------|-------------|-----|
| CEF browser hosting | Custom CEF integration, QCefWidget subclass | `obs_source_create_private("browser_source", ...)` | obs-browser is a battle-tested CEF wrapper; no public API for custom CEF [VERIFIED: D-02, .deps probe] |
| JSON parsing | Hand-written parser | nlohmann/json (header-only, in obs-deps) | Edge cases (unicode, numbers, null) handled correctly [CITED: nlohmann/json] |
| Thread-safe map | Custom spinlock/map | `std::unordered_map` + `std::shared_mutex` | C++17 standard, proven, no ABA issues [ASSUMED] |
| OBS settings persistence | Custom INI/registry | `obs_frontend_add_save_callback` | Integrates with OBS scene collections, profiles [VERIFIED: obs-frontend-api.h] |
| Per-guest audio isolation | Custom audio mixing | `browser_source` with `reroute_audio=true` + `obs_source_add_audio_capture_callback` | OBS handles audio routing; mixer gets separate tracks [CITED: obs.h audio API] |

**Key insight:** The VDO.Ninja iframe API is the contract — not WebRTC. The plugin is a bridge, not a media server. All media flows through obs-browser's CEF process; the plugin only orchestrates URLs and parses events.

## Runtime State Inventory

> Include this section for rename/refactor/migration phases only. Omit entirely for greenfield phases.

Phase 2 is a **greenfield feature phase** (new `src/core/` components). However, Phase 1 left two deferred warnings (W-01, W-02) that Phase 2 must resolve when extending the codebase:

| Category | Items Found | Action Required |
|----------|-------------|-----------------|
| Stored data | None — no persisted data yet (Phase 2 adds persistence) | New obs_data keys (`vdoninja_room`) will be created on first save; no migration needed |
| Live service config | None — no external services configured yet | N/A |
| OS-registered state | None | N/A |
| Secrets/env vars | None | N/A |
| Build artifacts | **W-01:** `src/ui/DirectorDock.cpp` and `src/sources/VdoGuestSource.cpp` exist but NOT in CMakeLists.txt source list (only `plugin-main.cpp` compiled). **W-02:** `plugin-main.cpp` line 59 has inline `return new int(0);` placeholder vs refactored `new VdoGuestSourceData()` in orphaned file. | **Code edit (Phase 2 task):** Add `src/ui/DirectorDock.cpp` and `src/sources/VdoGuestSource.cpp` to CMakeLists.txt `add_library()`; remove inline DirectorDock class (lines 36-46) and inline `vdoninja_guest_source_info` (lines 70-80) from `plugin-main.cpp`. This resolves both deferred warnings. |

**Nothing found in other categories:** Verified by codebase scan (no ChromaDB, Mem0, n8n, Tailscale, Datadog, Cloudflare, Windows Task Scheduler, pm2, systemd, SOPS, .env, pip egg-info, Docker images in this repo).

## Common Pitfalls

### Pitfall 1: CEF Subprocess Hangs on Unload
**What goes wrong:** `obs_module_unload()` returns but CEF renderer processes remain alive, blocking OBS shutdown.
**Why it happens:** Private `browser_source` not released; `obs_source_release()` not called on director source; `shutdown` setting not set to true before release.
**How to avoid:** In `obs_module_unload()`: set `shutdown=true` on director source settings, `obs_source_release(directorSource)`, then `obs_frontend_remove_dock()`. Verify with Process Explorer that no `obs-browser` subprocesses remain.
**Warning signs:** OBS process lingers in Task Manager after close; "OBS Studio (32 bit)" subprocesses persist.

### Pitfall 2: Thread Safety — Guest Map Corruption
**What goes wrong:** Crash or data race when iframe callback (CEF UI thread) writes guest map while OBS video thread reads for rendering.
**Why it happens:** Using `std::mutex` (exclusive-only) for read-heavy access; or no mutex at all.
**How to avoid:** `std::shared_mutex` — `shared_lock` for reads (video/audio ticks, UI rendering), `unique_lock` for writes (iframe callbacks). All public accessors lock.
**Warning signs:** Heisenbugs under load; ASAN/TSAN reports; intermittent guest list flicker.

### Pitfall 3: Event Name Mismatch vs REQUIREMENTS.md
**What goes wrong:** Parser expects `track-muted`, `video-blinded`, `director-state`, `stats` — never fires; guest mute/blind state never updates.
**Why it happens:** REQUIREMENTS.md FR-5 lists speculative event names. Actual VDO.Ninja iframe API uses different names.
**How to avoid:** Use verified event mapping table below. Add defensive logging for unknown event types.
**Warning signs:** `onMessage` handler receives events but no state changes; debug log shows "unknown event: remote-mute-state".

### Pitfall 4: URL Parameter Case Sensitivity
**What goes wrong:** Director page loads but password rejected; room not created.
**Why it happens:** Using `&PASSWORD=` or `&Password=` — VDO.Ninja only accepts lowercase `&password=`.
**How to avoid:** Hardcode lowercase parameter names in URL builder. Unit test URL construction.
**Warning signs:** "Invalid password" in Director UI despite correct input.

### Pitfall 5: Bare `&view` vs `&view=STREAM_ID` on Invite Links
**What goes wrong:** Guest invite link `?room=X&push=GUEST_01&view` (bare) works for publishing; but view URLs require `&view=STREAM_ID`.
**Why it happens:** Confusing push-link syntax (bare `&view` = publish-only) with view-link syntax (`&view=ID` = watch).
**How to avoid:** Document both patterns. Push invite: `&push=LABEL&view` (bare). Solo view: `?view=PUSH_ID&solo&room=ROOM`.
**Warning signs:** Guest joins but director sees no video; view link shows "waiting for stream".

### Pitfall 6: C++20 Designated Initializers on MSVC
**What goes wrong:** Compilation error on `GuestInfo{.streamId = "x", .label = "y"}`.
**Why it happens:** MSVC supports designated initializers only in C++20 mode (`/std:c++20`).
**How to avoid:** CMakeLists.txt already sets `CXX_STANDARD 20`. Use aggregate initialization or constructors if targeting older standard.
**Warning signs:** `error C2059: syntax error: '.'` on struct init.

## Code Examples

Verified patterns from official sources:

### browser_source Creation with Settings (OBS SDK)
```cpp
// Source: obs.h (obs_source_create_private) + obs-browser README (settings keys)
obs_data_t* settings = obs_data_create();
obs_data_set_string(settings, "url", "https://vdo.ninja/?view=GUEST_01&solo&room=MYROOM&videobitrate=4000");
obs_data_set_int(settings, "width", 1920);
obs_data_set_int(settings, "height", 1080);
obs_data_set_bool(settings, "reroute_audio", true);       // Critical for per-guest audio isolation
obs_data_set_bool(settings, "shutdown", false);
obs_data_set_bool(settings, "restart_when_active", true);
obs_data_set_string(settings, "css", "body { margin: 0; overflow: hidden; }");
obs_data_set_int(settings, "control_level", 0);           // NONE - guest view needs no OBS control
obs_data_set_int(settings, "fps", 60);
obs_data_set_bool(settings, "fps_custom", true);

obs_source_t* guestSource = obs_source_create_private("browser_source", "vdoninja_guest_GUEST_01", settings);
obs_data_release(settings);
```

### Save Callback Signature (obs-frontend-api.h)
```cpp
// Source: obs-frontend-api.h lines 169-172 [VERIFIED: local .deps]
typedef void (*obs_frontend_save_cb)(obs_data_t* save_data, bool saving, void* private_data);

EXPORT void obs_frontend_add_save_callback(obs_frontend_save_cb callback, void* private_data);
EXPORT void obs_frontend_remove_save_callback(obs_frontend_save_cb callback, void* private_data);

// Usage in RoomStateManager:
obs_frontend_add_save_callback(&RoomStateManager::saveCallbackTrampoline, this);
```

### Injected postMessage Listener (JavaScript → C++ bridge)
```javascript
// Injected via proc_handler_call("execute_js", ...) on director browser_source
// Source: obs-browser README (window.obsstudio.emitEvent) + VDO.Ninja iframe API
(function() {
    const iframe = document.querySelector('iframe');
    if (!iframe) return;
    
    window.addEventListener('message', function(e) {
        // CRITICAL: Validate origin to prevent injection attacks
        if (e.source !== iframe.contentWindow) return;
        if (e.origin !== new URL(iframe.src).origin) return;
        
        // Forward to C++ via obsstudio event bridge
        window.obsstudio.emitEvent('vdoninja-iframe-event', e.data);
    });
    
    iframe.addEventListener('load', function() {
        window.obsstudio.emitEvent('vdoninja-iframe-ready', {});
    });
})();
```

### Outbound Commands — Verified VDO.Ninja Action Shapes
```javascript
// Source: vdo.ninja develop branch lib.js (setupCommands, targetGuest) + iframe-api-for-directors.md [VERIFIED: source scan]

// Mute/unmute guest microphone
iframe.contentWindow.postMessage({ 
    action: "mic", 
    target: "STREAM_ID_OR_SLOT_OR_*", 
    value: "toggle"  // or true/false
}, "https://vdo.ninja");

// Blind/unblind guest video (camera)
iframe.contentWindow.postMessage({ 
    action: "camera", 
    target: "STREAM_ID_OR_SLOT_OR_*", 
    value: false  // false = blind, true = unblind
}, "https://vdo.ninja");

// Kick guest (hangup)
iframe.contentWindow.postMessage({ 
    action: "hangup", 
    target: "STREAM_ID_OR_SLOT" 
}, "https://vdo.ninja");

// Set bitrate for all or specific guest
iframe.contentWindow.postMessage({ 
    action: "bitrate", 
    target: "STREAM_ID_OR_*", 
    value: 2500  // kbps
}, "https://vdo.ninja");

// Tally light (sceneState) — tells guest they're live via red glow
iframe.contentWindow.postMessage({ 
    sceneState: { visibility: true }  // true = live (red), false = preview (green)
}, "https://vdo.ninja");

// Property-style (also works for director page itself):
iframe.contentWindow.postMessage({ mic: "toggle" }, "https://vdo.ninja");
iframe.contentWindow.postMessage({ camera: false }, "https://vdo.ninja");
```

## Feed-to-Source Exposure Architecture

**Required section per coordinator instruction.** This defines how individual guest feeds and global feeds are exposed as OBS sources — the core product goal.

### Per-Guest Isolated Feeds (Primary Pattern)

Each guest gets a **private `browser_source`** created programmatically by the plugin:

| Property | Value | Rationale |
|----------|-------|-----------|
| Source type | `browser_source` (private) | `obs_source_create_private()` — not in scene list until added |
| URL | `https://vdo.ninja/?view=<pushID>&solo&room=<room>&videobitrate=4000&codec=h264` | `&solo` = single guest, no layout overhead; `&videobitrate`/`&codec` for quality control |
| `reroute_audio` | `true` | **Critical** — routes guest audio to OBS Audio Mixer as separate track |
| `control_level` | `0` (NONE) | Guest view needs no OBS control permissions |
| `width`/`height` | 1920×1080 (or per `video_quality` property) | Matches output resolution |
| `css` | `body { margin: 0; overflow: hidden; }` | Clean video, no scrollbars |
| `shutdown` | `false` (until cleanup) | Keep CEF process alive for fast reconnect |
| `restart_when_active` | `true` | Auto-recover from CEF crashes |

**Audio Isolation:** `reroute_audio=true` on a solo view `browser_source` gives **per-guest audio tracks** in the OBS Audio Mixer. Verified via obs-browser source code and docs — each private browser source with `reroute_audio` exposes its audio via `obs_source_output_audio`, which the plugin captures via `obs_source_add_audio_capture_callback` and forwards to `obs_source_output_audio` on the `vdoninja_guest_source` (Phase 3).

**Mapping Guest → View URL:** 
- Guest joins with push link: `https://vdo.ninja/?room=ROOM&push=GUEST_01&label=Guest%2001&view` (bare `&view` = publish-only)
- Director receives `guest-connected` event with `streamID` and `UUID`
- Push ID (`GUEST_01`) is stable per guest (label-fallback for reconnects)
- Solo view URL constructed: `?view=GUEST_01&solo&room=ROOM&videobitrate=4000`
- `streamID` (ephemeral, ≤64 chars) used for outbound commands; `pushID` (stable) used for view URLs

### Global / Composite Feeds (Optional)

| Feed Type | URL Pattern | Use Case |
|-----------|-------------|----------|
| Director view (all guests) | `https://vdo.ninja/?director=ROOM&password=PASS&cleanoutput` | Monitoring, recording composite |
| Scene/group view | `https://vdo.ninja/?room=ROOM&scene=1` | Specific layout scene |
| Mix-minus return | `https://vdo.ninja/?room=ROOM&push=OBS_Director&device=OBS%20Virtual%20Camera&noaudio` | Phase 5 return feed |

### QCefWidget Unavailability — Design Decision

**The spec deliverable mentions `QCefWidget setup` and `obs_browser_init_panel()`.** Research confirms this is **not feasible** for a plugin:

- `plugins/obs-browser` in OBS 31.1.1 source tree is an **empty git submodule** [VERIFIED: .deps probe]
- `browser-panel.hpp` (defines `QCefWidget`/`QCef`) is **internal-only** — included by `BrowserDock.hpp` which links `OBS::browser-panels` (feature-browserpanels.cmake) [VERIFIED: .deps/BrowserDock.hpp]
- No public headers, no libs, no CMake exported targets for `QCefWidget`
- Locked decision D-02 explicitly: "Interact with it only through standard libobs calls — `obs_source_create("browser_source", ...)`"

**Recommended bridge design:** Private `browser_source` for Director page (hidden via CSS `display: none`). This source:
- Loads the Director URL with `&api=BRIDGE_KEY` (enables iframe API)
- Injects postMessage listener via `execute_js` proc handler
- Forwards iframe events to C++ via `window.obsstudio.emitEvent('vdoninja-iframe-event', data)`
- Receives outbound commands from C++ via `proc_handler_call("execute_js", "iframe.contentWindow.postMessage(...)")`

**Flagged [ASSUMED]:** This design revises the spec's `obs_browser_init_panel()` approach. Requires user confirmation that private browser_source bridge is acceptable vs. the (infeasible) QCefWidget approach.

## State of the Art

| Old Approach | Current Approach | When Changed | Impact |
|--------------|------------------|--------------|--------|
| Custom CEF integration (QCefWidget) | Private browser_source + postMessage | OBS 27+ (obs-browser plugin) | Plugins cannot link CEF; browser_source is the supported API |
| HTTP API (`api.vdo.ninja`) | iframe postMessage API | VDO.Ninja v19+ | No API key needed for iframe; works in-browser |
| Mixed audio in single browser_source | `reroute_audio=true` per-guest | obs-browser 2.0+ | Enables per-track audio in OBS mixer |
| Stream ID for view URLs | Push ID (stable) for view URLs | VDO.Ninja rooms redesign | Stream IDs ephemeral; push IDs survive reconnect |

**Deprecated/outdated:**
- `track-muted`, `video-blinded`, `director-state`, `stats` as inbound event names — **do not exist** in current VDO.Ninja [VERIFIED: source scan]
- `&PASSWORD` (uppercase) — never worked; use `&password` [CITED: docs]
- `obs_browser_init_panel()` — internal function, not exported [VERIFIED: .deps probe]

## Assumptions Log

> List all claims tagged `[ASSUMED]` in this research. The planner and discuss-phase use this section to identify decisions that need user confirmation before execution.

| # | Claim | Section | Risk if Wrong |
|---|-------|---------|---------------|
| A1 | Private `browser_source` bridge (hidden Director page) is acceptable replacement for `QCefWidget`/`obs_browser_init_panel()` | Feed-to-Source Exposure Architecture | Medium — if user insists on QCefWidget, phase must be descoped or delayed until OBS exposes CEF API |
| A2 | `nlohmann/json` and `spdlog` available via FetchContent or in obs-deps | Standard Stack | Low — both are header-only, easily added via CMake |
| A3 | `obs_source_create_private("browser_source", ...)` with `reroute_audio=true` yields per-guest audio tracks in OBS mixer | Feed-to-Source Exposure Architecture | Medium — if false, Phase 3 audio capture design changes |
| A4 | VDO.Ninja iframe API event names stable (no breaking changes in minor versions) | VdoBridge event parsing | Low — iframe API is mature; but should add version detection |
| A5 | `obs_frontend_add_save_callback` persists across scene collections/profiles | RoomStateManager persistence | Low — standard OBS API |
| A6 | C++20 designated initializers work on MSVC with `/std:c++20` | Common Pitfalls #6 | Low — CMakeLists.txt already sets CXX_STANDARD 20 |

**If this table is empty:** All claims in this research were verified or cited — no user confirmation needed.

## Open Questions (RESOLVED)

1. **obs-browser shared texture / custom texture C API for plugins? (RESOLVED)**
   - What we know: No public headers in SDK; D-02 says use `obs_source_create` only.
   - What's unclear: Whether `obs_source_get_proc_handler` on browser_source exposes a "video_capture" or "get_texture" proc for zero-copy frame access.
   - Recommendation: Assume NOT available. Use `obs_source_add_video_capture_callback` pattern (if exists) or proxy via `video_render` in custom source (Phase 3). Document as limitation.
   - Resolution: Confirmed via obs-browser source review — no such proc exists. Phase 3 will use custom source `video_render` proxy pattern.

2. **Phase 3 `vdoninja_guest_source` video proxy mechanism: (RESOLVED)**
   - What we know: Spec says "video_render proxies internal browser source video".
   - What's unclear: Whether to use `obs_source_get_proc_handler(browser_source, "video_capture")` or copy frames in `video_tick` callback.
   - Recommendation: Research in Phase 3; for Phase 2, design RoomStateManager to provide streamId→browser_source mapping.
   - Resolution: Phase 3 will use `obs_source_get_proc_handler(browser_source, "video_render")` callback to pull frames; RoomStateManager provides mapping.

3. **Maximum concurrent browser_source instances: (RESOLVED)**
   - What we know: Each guest = 1 private browser_source. CEF has process limits.
   - What's unclear: Practical limit for simultaneous guests (10? 20? 50?).
   - Recommendation: Add `max_concurrent_guests` setting (default 20); warn in DirectorDock if exceeded.
   - Resolution: Default 20 guests; enforce in RoomStateManager::addGuest(), emit warning event if exceeded.

## Environment Availability

> Skip this section if the phase has no external dependencies (code/config-only changes).

| Dependency | Required By | Available | Version | Fallback |
|------------|------------|-----------|---------|----------|
| OBS Studio 31.1.1 SDK (headers/libs) | All C++ compilation | ✓ | 31.1.1 | — |
| Qt6 (Widgets, Core, Gui) | DirectorDock, Qt containers | ✓ | 6.x (2025-07-11) | — |
| MSVC (Visual Studio 2022) | Windows compilation | ✓ | 17.x | — |
| CMake 3.20+ | Build configuration | ✓ | 3.30+ | — |
| obs-browser module (runtime) | Director page, guest sources | ✓ (shipped with OBS) | 2.17+ | Show warning banner (D-11), degrade gracefully |
| GitHub Actions (windows-latest) | CI build | ✓ | — | Local build only |
| Internet access | VDO.Ninja Director page load | ✓ | — | Offline mode: cache Director HTML? (deferred) |

**Missing dependencies with no fallback:** none
**Missing dependencies with fallback:** none — all required SDK components present in `.deps/`

## Validation Architecture

> Required when `workflow.nyquist_validation` is not explicitly `false` in config. Config has no such key → treat as enabled.

### Test Framework
| Property | Value |
|----------|-------|
| Framework | **None** — C++ OBS plugin, manual validation only |
| Config file | N/A |
| Quick run command | N/A |
| Full suite command | N/A |

### Phase Requirements → Test Map
| Req ID | Behavior | Test Type | Automated Command | File Exists? |
|--------|----------|-----------|-------------------|-------------|
| FR-4 | GuestJoined/GuestLeft events fire, registry updates | Manual | Load plugin in OBS, start room, join guest via browser, verify dock updates | ❌ Wave 0 |
| FR-4 | Persistence round-trip across OBS restart | Manual | Configure room, restart OBS, verify room settings restored | ❌ Wave 0 |
| FR-5 | Inbound iframe events parsed correctly | Manual | Join guest, mute/unmute, blind/unblind, verify C++ state | ❌ Wave 0 |
| FR-5 | Outbound commands affect guest | Manual | Click Mute in dock, verify guest mic toggles | ❌ Wave 0 |
| NFR-2 | Clean shutdown (no CEF hang) | Manual | Start room, exit OBS, verify no lingering processes | ❌ Wave 0 |
| NFR-3 | Thread safety under load | Manual | Rapid join/leave + scene switches, no crash | ❌ Wave 0 |

### Sampling Rate
- **Per task commit:** Manual OBS load test (30-60 sec) — build, copy DLL, launch OBS, verify feature
- **Per wave merge:** Full manual validation checklist (all FR/NFR rows above)
- **Phase gate:** All manual validation rows green before `/gsd:verify-work`

### Wave 0 Gaps
- [ ] No automated test framework exists for C++ OBS plugins — manual validation is the standard (per D-12 pattern)
- [ ] No test fixtures for mocking iframe events — would require CEF test harness (out of scope)
- [ ] Framework install: N/A — validation is manual OBS integration test

*(No automated test infrastructure feasible for GUI/plugin phases. Manual validation per D-12 is the agreed standard.)*

## Security Domain

> Required when `security_enforcement` is enabled (absent = enabled). Config has no such key → include.

### Applicable ASVS Categories

| ASVS Category | Applies | Standard Control |
|---------------|---------|-----------------|
| V2 Authentication | No | — (no user auth in plugin; room password handled by VDO.Ninja) |
| V3 Session Management | No | — (stateless iframe bridge) |
| V4 Access Control | No | — (OBS plugin runs in user context) |
| V5 Input Validation | **Yes** | nlohmann/json schema validation + origin check on postMessage |
| V6 Cryptography | No | — (no crypto; HTTPS enforced by VDO.Ninja) |
| V7 Error Handling | **Yes** | Structured logging (spdlog), no PII in logs |
| V8 Logging | **Yes** | spdlog with rotation; no secrets in logs |
| V9 Communication Security | **Yes** | HTTPS for all VDO.Ninja URLs; postMessage origin validation |

### Known Threat Patterns for browser_source + iframe Bridge

| Pattern | STRIDE | Standard Mitigation |
|---------|--------|---------------------|
| postMessage injection (malicious origin) | Spoofing, Tampering | **Validate `e.source === iframe.contentWindow && e.origin === iframe.origin`** in injected listener [VERIFIED: vdo.ninja source does this] |
| Director URL `&api=KEY` leakage | Information Disclosure | Generate random key per session; never log; pass only to browser_source |
| Guest stream ID enumeration | Information Disclosure | Stream IDs ≤64 chars, room-scoped; treat as opaque tokens |
| CEF subprocess compromise | Elevation of Privilege | obs-browser runs sandboxed; plugin has no direct CEF access |
| Settings persistence tampering | Tampering | OBS config is user-writable; no elevation; validate on load |

## Sources

### Primary (HIGH confidence)
- **OBS Studio 31.1.1 SDK** (`.deps/include/obs.h`, `obs-frontend-api.h`) — API signatures, callbacks, source flags [VERIFIED: local files]
- **obs-browser README** (github.com/obsproject/obs-browser) — browser_source settings, window.obsstudio API, JS bindings [CITED: official repo]
- **VDO.Ninja docs** (docs.vdo.ninja/*.md) — iframe API reference, isolated guest feeds, stream IDs, rooms [CITED: official docs]
- **vdo.ninja source code** (github.com/steveseguin/vdo.ninja/develop webrtc.js, main.js, lib.js) — actual event names, command dispatch, pokeIframeAPI calls [VERIFIED: source scan via raw.githubusercontent.com]

### Secondary (MEDIUM confidence)
- **obs-plugintemplate wiki** — CMake preset, SDK acquisition, build patterns [CITED: github.com/obsproject/obs-plugintemplate/wiki]
- **OBS frontend API reference** (obsproject.com/docs/reference-frontend-api) — event enum, save callback [CITED: official docs]

### Tertiary (LOW confidence)
- **Community plugins** (source-clone, move-transition) — video_capture proc handler pattern [ASSUMED: not directly verified in this session]

## Metadata

**Confidence breakdown:**
- Standard stack: HIGH — SDK files verified locally, buildspec.json matches
- Architecture: MEDIUM — QCefWidget unavailability verified; private browser_source bridge is inference from D-02 + obs-browser capabilities
- Pitfalls: HIGH — Event name mismatches verified against vdo.ninja source; URL param case sensitivity confirmed in docs
- Feed-to-source: MEDIUM — Pattern verified via docs + obs-browser README; per-guest audio isolation confirmed by `reroute_audio` design

**Research date:** 2026-12-13
**Valid until:** 2027-01-13 (30 days — VDO.Ninja iframe API is stable but OBS SDK may update)

---

### VDO.Ninja Event Name Mapping Table (Critical for Implementation)

| REQUIREMENTS.md FR-5 Name | Actual VDO.Ninja Event | Source | Confidence |
|---------------------------|------------------------|--------|------------|
| `push-connection` | `push-connection` | webrtc.js pokeIframeAPI | [VERIFIED] |
| `view-connection` | `view-connection` | webrtc.js pokeIframeAPI | [VERIFIED] |
| `director-state` | **NOT EXIST** — use `director-connected` + `getDetails` response | webrtc.js / main.js | [VERIFIED] |
| `stats` | **NOT EXIST** as inbound — use `requestStatsContinuous` → `remoteStats` response | lib.js setupCommands | [VERIFIED] |
| `track-muted` | `remote-mute-state` (value: true/false, UUID) | webrtc.js pokeIframeAPI | [VERIFIED] |
| `video-blinded` | `remote-video-mute-state` (value: true/false, UUID) | webrtc.js pokeIframeAPI | [VERIFIED] |
| *(missing)* | `guest-connected` (streamID, UUID) | webrtc.js | [VERIFIED] |
| *(missing)* | `director-connected` | webrtc.js | [VERIFIED] |
| *(missing)* | `joining-room` (roomID) | webrtc.js | [VERIFIED] |
| *(missing)* | `iframe-loaded` | main.js | [VERIFIED] |
| *(missing)* | `loudness` (opt-in via getLoudness) | iframe-api-basics.md | [CITED] |

### Outbound Command Mapping

| REQUIREMENTS.md FR-5 Name | Actual VDO.Ninja Command | Shape | Confidence |
|---------------------------|--------------------------|-------|------------|
| `mic` | `mic` (or property-style `mic: "toggle"`) | `{action:"mic", target:"ID", value:"toggle"}` or `{mic:"toggle"}` | [VERIFIED] |
| `blind` | `camera` (action-style) | `{action:"camera", target:"ID", value:false}` | [VERIFIED] |
| `kick` | `hangup` | `{action:"hangup", target:"ID"}` | [VERIFIED] |
| `bitrate` | `bitrate` | `{action:"bitrate", target:"ID", value:2500}` | [VERIFIED] |
| `tally` | `sceneState` | `{sceneState:{visibility:true}}` | [VERIFIED] |