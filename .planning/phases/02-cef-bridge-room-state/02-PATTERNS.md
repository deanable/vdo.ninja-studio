# Phase 2: CEF Bridge & Room State - Pattern Map

**Mapped:** 2026-12-13
**Files analyzed:** 4 new/modified core architecture files
**Analogs found:** 3 / 4

## File Classification

| New/Modified File | Role | Data Flow | Closest Analog | Match Quality |
|-------------------|------|-----------|----------------|---------------|
| `src/core/RoomStateManager.hpp/.cpp` | service / registry | CRUD + event-driven | `aja-card-manager.hpp` (.deps/obs-studio-31.1.1/plugins/aja/) | role-match |
| `src/core/VdoBridge.hpp/.cpp` | controller / bridge | request-response + pub-sub | `output-timer.cpp` (.deps/obs-studio-31.1.1/frontend/plugins/frontend-tools/) | role-match |
| `src/ui/DirectorDock.hpp/.cpp` | component / UI | request-response | `output-timer.cpp` (.deps/obs-studio-31.1.1/frontend/plugins/frontend-tools/) | exact |
| `CMakeLists.txt` | config | build | `src/plugin-main.cpp` | exact |

## Pattern Assignments

### `src/core/RoomStateManager.hpp/.cpp` (service, CRUD + event-driven)

**Analog:** `.deps/obs-studio-31.1.1/plugins/aja/aja-card-manager.hpp`

**Mutex & Concurrency pattern** (lines 59-65 of aja-card-manager.hpp):
```cpp
mutable std::mutex mMutex; // Use std::shared_mutex for RoomStateManager (shared_lock for reads, unique_lock for writes)
```

**Persistence & Save callback pattern** (from `.deps/obs-studio-31.1.1/frontend/plugins/frontend-tools/output-timer.cpp` lines 237-255):
```cpp
static void SaveRoomState(obs_data_t *save_data, bool saving, void *private_data)
{
    auto *self = static_cast<RoomStateManager *>(private_data);
    if (saving) {
        obs_data_t *roomData = obs_data_create();
        obs_data_set_string(roomData, "room_name", self->GetRoomName().c_str());
        obs_data_set_string(roomData, "room_password", self->GetPassword().c_str());
        obs_data_set_obj(save_data, "vdoninja_room", roomData);
        obs_data_release(roomData);
    } else {
        obs_data_t *roomData = obs_data_get_obj(save_data, "vdoninja_room");
        if (roomData) {
            self->SetRoomName(obs_data_get_string(roomData, "room_name"));
            self->SetPassword(obs_data_get_string(roomData, "room_password"));
        }
    }
}
```

---

### `src/core/VdoBridge.hpp/.cpp` (controller, request-response)

**Analog:** No direct analog for CEF bridge, but uses standard OBS private browser source pattern combined with `proc_handler_call` for JS execution.

**Private browser source creation pattern** (OBS SDK `obs.h` + obs-browser spec):
```cpp
obs_data_t *settings = obs_data_create();
obs_data_set_string(settings, "url", directorUrl.c_str());
obs_data_set_int(settings, "width", 1920);
obs_data_set_int(settings, "height", 1080);
obs_data_set_bool(settings, "reroute_audio", false);
obs_data_set_bool(settings, "shutdown", false);
obs_data_set_bool(settings, "restart_when_active", true);
obs_data_set_string(settings, "css", "body { display: none; }");

obs_source_t *source = obs_source_create_private("browser_source", "vdoninja_director_bridge", settings);
obs_data_release(settings);
```

**JS execution / postMessage injection pattern:**
```cpp
proc_handler_t *ph = obs_source_get_proc_handler(directorSource);
calldata_t params;
calldata_init(&params);
calldata_set_string(&params, "script", injectedJsCode);
proc_handler_call(ph, "execute_js", &params);
calldata_free(&params);
```

---

## Shared Patterns

### OBS Frontend Save Callback
**Source:** `.deps/obs-studio-31.1.1/frontend/plugins/frontend-tools/output-timer.cpp` (lines 315)
**Apply to:** `RoomStateManager` persistence
```cpp
obs_frontend_add_save_callback(SaveRoomState, this);
```

### Thread Safety (Read-Heavy Registry)
**Source:** C++17 Standard Library (`std::shared_mutex`)
**Apply to:** `RoomStateManager` guest map (`std::unordered_map<std::string, GuestInfo>`)
```cpp
std::shared_lock lock(mutex_); // For OBS render/audio ticks and UI reads
std::unique_lock lock(mutex_); // For iframe event callbacks writing guest state
```

---

## No Analog Found

| File | Role | Data Flow | Reason |
|      |      |           |        |
| `src/core/VdoBridge.cpp` | controller | request-response | No other CEF postMessage bridge exists in OBS SDK; relies on `obs-browser` proc handler and `window.obsstudio.emitEvent`. |

## Metadata

**Analog search scope:** `src/`, `.deps/obs-studio-31.1.1/frontend/`, `.deps/obs-studio-31.1.1/plugins/`
**Files scanned:** 35+
**Pattern extraction date:** 2026-12-13
