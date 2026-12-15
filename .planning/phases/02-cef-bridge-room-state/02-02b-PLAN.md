---
phase: 02-cef-bridge-room-state
plan: 02b
type: execute
wave: 3
depends_on: ["02-01", "02-02"]
files_modified:
  - src/core/VdoBridge.cpp
  - src/plugin-main.cpp
  - CMakeLists.txt
autonomous: true
requirements: [FR-5]
nyquist_compliant: false
user_setup: []
must_haves:
  truths:
    - "Outbound commands (mic, camera, hangup, bitrate, sceneState) sent via postMessage to iframe"
    - "VdoBridge fully wired into plugin lifecycle (module_load/unload)"
    - "VdoBridge constructed with RoomStateManager dependency"
  artifacts:
    - path: src/core/VdoBridge.cpp
      provides: "All five outbound command implementations"
      min_lines: 80
      exports: ["sendMicCommand", "sendCameraCommand", "sendHangupCommand", "sendBitrateCommand", "sendSceneStateCommand"]
    - path: CMakeLists.txt
      provides: "VdoBridge.cpp included in plugin library (already added in 02-02)"
      min_lines: 2
    - path: src/plugin-main.cpp
      provides: "VdoBridge instantiated, started on load, stopped on unload"
      min_lines: 20
  key_links:
    - from: src/core/VdoBridge.cpp
      to: proc_handler_call
      via: "execute_js for outbound postMessage commands"
      pattern: "proc_handler_call.*execute_js.*postMessage"
    - from: src/core/VdoBridge.cpp
      to: src/core/RoomStateManager.hpp
      via: "isDirectorActive() check before sending commands"
      pattern: "isDirectorActive"
    - from: src/plugin-main.cpp
      to: src/core/VdoBridge.hpp
      via: "VdoBridge constructed with roomState pointer"
      pattern: "new VdoBridge.*roomState"
    - from: src/plugin-main.cpp
      to: src/core/VdoBridge.cpp
      via: "startDirector/stopDirector in module_load/unload"
      pattern: "vdoBridge->startDirector|vdoBridge->stopDirector"
---

<context>
@.planning/PROJECT.md
@.planning/ROADMAP.md
@.planning/STATE.md
@.planning/phases/02-cef-bridge-room-state/02-RESEARCH.md
@.planning/phases/02-cef-bridge-room-state/02-PATTERNS.md
@.planning/phases/02-cef-bridge-room-state/02-01-PLAN.md
@.planning/phases/02-cef-bridge-room-state/02-02-PLAN.md
</context>

<interfaces>
<!-- Existing interfaces from 02-02-PLAN.md (VdoBridge header already created) -->

From 02-02-PLAN.md - VdoBridge public API:
```cpp
struct DirectorConfig {
    std::string roomName;
    std::string password;
    std::string customHostUrl;  // Optional, defaults to "https://vdo.ninja"
    int defaultBitrateKbps = 4000;
};

class VdoBridge {
public:
    VdoBridge(RoomStateManager* roomState);
    ~VdoBridge();
    
    bool startDirector(const DirectorConfig& config);
    void stopDirector();
    bool isDirectorActive() const;
    
    // Outbound commands (to implement in this plan)
    void sendMicCommand(const std::string& target, const std::string& value);  // "toggle", "true", "false"
    void sendCameraCommand(const std::string& target, bool blind);             // true = blind, false = unblind
    void sendHangupCommand(const std::string& target);
    void sendBitrateCommand(const std::string& target, int bitrateKbps);
    void sendSceneStateCommand(bool visibility);  // true = live (red), false = preview (green)
    
    // Event from JS bridge (implemented in 02-02)
    void onIframeEvent(const nlohmann::json& eventData);
    void onIframeReady();
    
private:
    RoomStateManager* roomState_;
    obs_source_t* directorSource_ = nullptr;
    std::string bridgeApiKey_;
    DirectorConfig currentConfig_;
    
    std::string buildDirectorUrl(const DirectorConfig& config, const std::string& apiKey);
    std::string generateApiKey();
    void injectPostMessageListener();
    void sendCommandToIframe(const nlohmann::json& command);
    void parseAndDispatchEvent(const nlohmann::json& eventData);
};
```

From 02-RESEARCH.md - Verified outbound commands (postMessage to iframe):
```javascript
// Mute/unmute mic
iframe.contentWindow.postMessage({ action: "mic", target: "STREAM_ID_OR_*", value: "toggle" }, "https://vdo.ninja");

// Blind/unblind video
iframe.contentWindow.postMessage({ action: "camera", target: "STREAM_ID_OR_*", value: false }, "https://vdo.ninja");

// Kick guest
iframe.contentWindow.postMessage({ action: "hangup", target: "STREAM_ID" }, "https://vdo.ninja");

// Set bitrate
iframe.contentWindow.postMessage({ action: "bitrate", target: "STREAM_ID_OR_*", value: 2500 }, "https://vdo.ninja");

// Tally (sceneState)
iframe.contentWindow.postMessage({ sceneState: { visibility: true } }, "https://vdo.ninja");
```

From 02-PATTERNS.md - Outbound command via proc_handler_call:
```cpp
void sendCommandToIframe(const nlohmann::json& command) {
    if (!directorSource_ || !isDirectorActive()) return;
    
    proc_handler_t *ph = obs_source_get_proc_handler(directorSource_);
    calldata_t params;
    calldata_init(&params);
    
    std::string script = "iframe.contentWindow.postMessage(" + command.dump() + ", 'https://vdo.ninja');";
    calldata_set_string(&params, "script", script.c_str());
    proc_handler_call(ph, "execute_js", &params);
    calldata_free(&params);
}
```

From Phase 1 - plugin-main.cpp (existing structure):
```cpp
// module_load (add VdoBridge wiring)
static VdoBridge* g_vdoBridge = nullptr;
static RoomStateManager* g_roomState = nullptr;

bool module_load() {
    // ... existing code ...
    g_roomState = new RoomStateManager();
    g_vdoBridge = new VdoBridge(g_roomState);
    
    DirectorConfig config;
    config.roomName = g_roomState->getRoomName();
    config.password = g_roomState->getPassword();
    g_vdoBridge->startDirector(config);
    
    // ... dock registration ...
    return true;
}

void module_unload() {
    if (g_vdoBridge) {
        g_vdoBridge->stopDirector();
        delete g_vdoBridge;
        g_vdoBridge = nullptr;
    }
    if (g_roomState) {
        delete g_roomState;
        g_roomState = nullptr;
    }
    // ... dock cleanup ...
}
```
</interfaces>

<tasks>

<task type="auto" tdd="true">
  <name>Task 4: Implement outbound command senders</name>
  <files>src/core/VdoBridge.cpp</files>
  <behavior>
    - sendCommandToIframe(json): wraps command in nlohmann::json, serializes to string, calls proc_handler_call("execute_js") with script: "iframe.contentWindow.postMessage({...}, 'https://vdo.ninja');"
    - sendMicCommand(target, value): sends { action: "mic", target: target, value: value }
    - sendCameraCommand(target, blind): sends { action: "camera", target: target, value: blind }
    - sendHangupCommand(target): sends { action: "hangup", target: target }
    - sendBitrateCommand(target, bitrateKbps): sends { action: "bitrate", target: target, value: bitrateKbps }
    - sendSceneStateCommand(visibility): sends { sceneState: { visibility: visibility } } (note: different shape, no action field)
    - All methods check isDirectorActive(), log warning and return early if not
    - Target can be streamId, "*", or slot number; passed through as-is
  </behavior>
  <action>Implement all five outbound command methods in VdoBridge.cpp. Use the exact JSON shapes from 02-RESEARCH.md verified mapping. Ensure sceneState uses the distinct object format. Add spdlog debug logging for each outbound command with target and value.</action>
  <verify>
    <automated>cmake --build build/obs-windows-x64 --config RelWithDebInfo --target vdoninja 2>&1 | tail -20</automated>
  </verify>
  <done>All five outbound commands implemented with correct JSON shapes; proc_handler_call executes JS in browser_source</done>
</task>

<task type="auto">
  <name>Task 5: Wire VdoBridge into plugin-main.cpp and CMakeLists.txt</name>
  <files>src/plugin-main.cpp, CMakeLists.txt</files>
  <behavior>
    - CMakeLists.txt: adds src/core/VdoBridge.cpp to the add_library() source list (verify already done in 02-02)
    - plugin-main.cpp: includes VdoBridge.hpp, creates VdoBridge instance in module_load (after RoomStateManager)
    - plugin-main.cpp: VdoBridge constructed with RoomStateManager* pointer
    - module_load: calls vdoBridge->startDirector(config) with room settings from RoomStateManager (or defaults)
    - module_unload: calls vdoBridge->stopDirector(), destroys VdoBridge instance
    - Instances stored in anonymous namespace static pointers for cross-file access
  </behavior>
  <action>Update CMakeLists.txt to include VdoBridge.cpp (verify from 02-02). Update plugin-main.cpp to instantiate VdoBridge with RoomStateManager dependency. Wire start/stop in module_load/unload. Use RoomStateManager's getRoomName/getPassword for DirectorConfig.</action>
  <verify>
    <automated>cmake --build build/obs-windows-x64 --config RelWithDebInfo --target vdoninja 2>&1 | tail -20</automated>
  </verify>
  <done>Plugin builds successfully; VdoBridge instantiated, Director bridge starts on load, stops on unload</done>
</task>

</tasks>

<threat_model>
## Trust Boundaries

| Boundary | Description |
|----------|-------------|
| CEF Subprocess ↔ Plugin | postMessage crosses process boundary; iframe runs in obs-browser CEF renderer |
| Plugin ↔ VDO.Ninja Origin | Director page loaded from https://vdo.ninja; all postMessage targets this origin |

## STRIDE Threat Register

| Threat ID | Category | Component | Disposition | Mitigation Plan |
|-----------|----------|-----------|-------------|-----------------|
| T-02-07 | Spoofing | Outbound command target validation | mitigate | Accept streamId, "*", or numeric slot; reject empty target; log all outbound commands |
| T-02-09 | Tampering | Use-after-free on unload | mitigate | module_unload stops bridge before destroying RoomStateManager; null checks in all methods |
</threat_model>

<verification>
- Build succeeds: `cmake --build build/obs-windows-x64 --config RelWithDebInfo --target vdoninja`
- Outbound commands compile and link correctly
- Manual test: call sendMicCommand from debugger, verify guest mic toggles in VDO.Ninja Director
- Clean shutdown: Exit OBS with active room, verify no lingering obs-browser processes
</verification>

<success_criteria>
- All five outbound commands implemented with correct JSON shapes
- proc_handler_call executes JS in browser_source for outbound
- VdoBridge instantiated in module_load with RoomStateManager dependency
- startDirector/stopDirector called in module_load/unload
- Build passes and integrates with prior tasks
</success_criteria>

<output>
Create .planning/phases/02-cef-bridge-room-state/02-02b-SUMMARY.md when done
</output>