/*
VDO.Ninja Studio
Copyright (C) 2025 Wednesday Solutions <hello@wednesday.is>

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>.
*/

#include "core/VdoBridge.hpp"
#include "core/RoomStateManager.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/dstr.h>

#include <nlohmann/json.hpp>

#include <random>
#include <chrono>
#include <sstream>

// JavaScript code to inject for postMessage listener
static const char* INJECTED_JS = R"(
(function() {
    const iframe = document.querySelector('iframe');
    if (!iframe) return;

    window.addEventListener('message', function(e) {
        if (e.source !== iframe.contentWindow) return;
        if (e.origin !== new URL(iframe.src).origin) return;
        window.obsstudio.emitEvent('vdoninja-iframe-event', e.data);
    });

    iframe.addEventListener('load', function() {
        window.obsstudio.emitEvent('vdoninja-iframe-ready', {});
    });
})();
)";

VdoBridge::VdoBridge(RoomStateManager* roomState)
    : roomState_(roomState)
    , directorSource_(nullptr) {
}

VdoBridge::~VdoBridge() {
    stopDirector();
}

std::string VdoBridge::generateApiKey() {
    static const char hex_chars[] = "0123456789abcdef";
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<> dis(0, 15);

    std::string key;
    key.reserve(32);
    for (int i = 0; i < 32; ++i) {
        key += hex_chars[dis(gen)];
    }
    return key;
}

std::string VdoBridge::buildDirectorUrl(const DirectorConfig& config, const std::string& apiKey) const {
    std::ostringstream url;

    std::string host = config.customHostUrl.empty() ? "https://vdo.ninja" : config.customHostUrl;
    // Ensure no trailing slash
    if (!host.empty() && host.back() == '/') {
        host.pop_back();
    }

    url << host << "/?director=" << config.roomName;

    if (!config.password.empty()) {
        url << "&password=" << config.password;
    }

    url << "&cleanoutput&api=" << apiKey;

    return url.str();
}

bool VdoBridge::startDirector(const DirectorConfig& config) {
    if (directorSource_ != nullptr) {
        blog(LOG_WARNING, "[VdoBridge] Director bridge already active, stopping first");
        stopDirector();
    }

    if (config.roomName.empty()) {
        blog(LOG_ERROR, "[VdoBridge] Cannot start Director: roomName is empty");
        return false;
    }

    currentConfig_ = config;
    bridgeApiKey_ = generateApiKey();

    std::string directorUrl = buildDirectorUrl(config, bridgeApiKey_);

    // Mask password in logs
    std::string logUrl = directorUrl;
    size_t passPos = logUrl.find("password=");
    if (passPos != std::string::npos) {
        size_t endPos = logUrl.find('&', passPos);
        if (endPos != std::string::npos) {
            logUrl.replace(passPos + 9, endPos - passPos - 9, "***");
        }
    }
    // Mask API key in logs
    size_t apiPos = logUrl.find("api=");
    if (apiPos != std::string::npos) {
        logUrl.replace(apiPos + 4, 32, "***");
    }

    blog(LOG_INFO, "[VdoBridge] Starting Director bridge for room: %s", config.roomName.c_str());
    blog(LOG_DEBUG, "[VdoBridge] Director URL: %s", logUrl.c_str());

    // Create browser_source settings
    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "url", directorUrl.c_str());
    obs_data_set_int(settings, "width", 1920);
    obs_data_set_int(settings, "height", 1080);
    obs_data_set_bool(settings, "reroute_audio", false);
    obs_data_set_bool(settings, "shutdown", false);
    obs_data_set_bool(settings, "restart_when_active", true);
    obs_data_set_string(settings, "css", "body { display: none; }");
    obs_data_set_int(settings, "control_level", 0); // NONE - no OBS API access from CEF

    // Create private browser_source
    directorSource_ = obs_source_create_private("browser_source", "vdoninja_director_bridge", settings);
    obs_data_release(settings);

    if (!directorSource_) {
        blog(LOG_ERROR, "[VdoBridge] Failed to create private browser_source (browser_source type not found or obs-browser not loaded)");
        return false;
    }

    blog(LOG_INFO, "[VdoBridge] Private browser_source created successfully");

    // Inject postMessage listener
    injectPostMessageListener();

    return true;
}

void VdoBridge::stopDirector() {
    if (!directorSource_) {
        return;
    }

    blog(LOG_INFO, "[VdoBridge] Stopping Director bridge");

    // Set shutdown flag to gracefully stop the browser source
    obs_data_t* settings = obs_data_create();
    obs_data_set_bool(settings, "shutdown", true);
    obs_source_update(directorSource_, settings);
    obs_data_release(settings);

    // Release the source
    obs_source_release(directorSource_);
    directorSource_ = nullptr;
    bridgeApiKey_.clear();

    blog(LOG_INFO, "[VdoBridge] Director bridge stopped");
}

bool VdoBridge::isDirectorActive() const {
    return directorSource_ != nullptr;
}

void VdoBridge::injectPostMessageListener() {
    if (!directorSource_) {
        blog(LOG_WARNING, "[VdoBridge] Cannot inject JS: directorSource_ is null");
        return;
    }

    proc_handler_t* ph = obs_source_get_proc_handler(directorSource_);
    if (!ph) {
        blog(LOG_ERROR, "[VdoBridge] Failed to get proc_handler from browser_source");
        return;
    }

    calldata_t params;
    calldata_init(&params);
    calldata_set_string(&params, "script", INJECTED_JS);

    bool success = proc_handler_call(ph, "execute_js", &params);
    calldata_free(&params);

    if (success) {
        blog(LOG_DEBUG, "[VdoBridge] PostMessage listener injected successfully");
    } else {
        blog(LOG_WARNING, "[VdoBridge] Failed to inject postMessage listener (execute_js may not be ready yet)");
    }
}

void VdoBridge::sendCommandToIframe(const nlohmann::json& command) {
    if (!directorSource_) {
        blog(LOG_WARNING, "[VdoBridge] Cannot send command: Director bridge not active");
        return;
    }

    proc_handler_t* ph = obs_source_get_proc_handler(directorSource_);
    if (!ph) {
        blog(LOG_ERROR, "[VdoBridge] Failed to get proc_handler for execute_js");
        return;
    }

    // Build the JavaScript to send postMessage to iframe
    std::string js = "try { ";
    js += "var iframe = document.querySelector('iframe'); ";
    js += "if (iframe && iframe.contentWindow) { ";
    js += "iframe.contentWindow.postMessage(";
    js += command.dump();
    js += ", 'https://vdo.ninja'); ";
    js += "} } catch(e) { console.error('postMessage failed:', e); }";

    calldata_t params;
    calldata_init(&params);
    calldata_set_string(&params, "script", js.c_str());

    bool success = proc_handler_call(ph, "execute_js", &params);
    calldata_free(&params);

    if (!success) {
        blog(LOG_WARNING, "[VdoBridge] execute_js call failed for outbound command");
    } else {
        blog(LOG_DEBUG, "[VdoBridge] Outbound command sent: %s", command.dump().c_str());
    }
}

void VdoBridge::sendMicCommand(const std::string& target, const std::string& value) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendMicCommand: empty target");
        return;
    }

    nlohmann::json cmd;
    cmd["action"] = "mic";
    cmd["target"] = target;
    cmd["value"] = value;

    sendCommandToIframe(cmd);
    blog(LOG_DEBUG, "[VdoBridge] sendMicCommand: target=%s, value=%s", target.c_str(), value.c_str());
}

void VdoBridge::sendCameraCommand(const std::string& target, bool blind) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendCameraCommand: empty target");
        return;
    }

    nlohmann::json cmd;
    cmd["action"] = "camera";
    cmd["target"] = target;
    cmd["value"] = blind;

    sendCommandToIframe(cmd);
    blog(LOG_DEBUG, "[VdoBridge] sendCameraCommand: target=%s, blind=%d", target.c_str(), blind);
}

void VdoBridge::sendHangupCommand(const std::string& target) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendHangupCommand: empty target");
        return;
    }

    nlohmann::json cmd;
    cmd["action"] = "hangup";
    cmd["target"] = target;

    sendCommandToIframe(cmd);
    blog(LOG_DEBUG, "[VdoBridge] sendHangupCommand: target=%s", target.c_str());
}

void VdoBridge::sendBitrateCommand(const std::string& target, int bitrateKbps) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendBitrateCommand: empty target");
        return;
    }

    if (bitrateKbps <= 0) {
        blog(LOG_WARNING, "[VdoBridge] sendBitrateCommand: invalid bitrate %d", bitrateKbps);
        return;
    }

    nlohmann::json cmd;
    cmd["action"] = "bitrate";
    cmd["target"] = target;
    cmd["value"] = bitrateKbps;

    sendCommandToIframe(cmd);
    blog(LOG_DEBUG, "[VdoBridge] sendBitrateCommand: target=%s, bitrate=%d", target.c_str(), bitrateKbps);
}

void VdoBridge::sendSceneStateCommand(bool visibility) {
    nlohmann::json cmd;
    cmd["sceneState"] = nlohmann::json::object();
    cmd["sceneState"]["visibility"] = visibility;

    sendCommandToIframe(cmd);
    blog(LOG_DEBUG, "[VdoBridge] sendSceneStateCommand: visibility=%d", visibility);
}

void VdoBridge::onIframeReady() {
    blog(LOG_INFO, "[VdoBridge] Director iframe ready - bridge fully initialized");

    // Request guest list to sync initial state
    nlohmann::json cmd;
    cmd["action"] = "getGuestList";
    sendCommandToIframe(cmd);
}

void VdoBridge::onIframeEvent(const nlohmann::json& eventData) {
    try {
        blog(LOG_DEBUG, "[VdoBridge] Received iframe event: %s", eventData.dump().c_str());
        parseAndDispatchEvent(eventData);
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "[VdoBridge] Exception parsing iframe event: %s", e.what());
    }
}

void VdoBridge::parseAndDispatchEvent(const nlohmann::json& eventData) {
    if (!eventData.is_object()) {
        blog(LOG_WARNING, "[VdoBridge] Received non-object event data, ignoring");
        return;
    }

    // VDO.Ninja uses both "action" and "type" fields for event identification
    std::string action;
    if (eventData.contains("action") && eventData["action"].is_string()) {
        action = eventData["action"].get<std::string>();
    } else if (eventData.contains("type") && eventData["type"].is_string()) {
        action = eventData["type"].get<std::string>();
    } else {
        blog(LOG_DEBUG, "[VdoBridge] Unhandled iframe event (no action/type): %s", eventData.dump().c_str());
        return;
    }

    try {
        if (action == "guest-connected") {
            // { streamId: "abc123", label: "Guest 01", uuid: "push-id-stable" }
            std::string streamId = eventData.value("streamId", "");
            std::string label = eventData.value("label", "");
            if (!streamId.empty()) {
                blog(LOG_INFO, "[VdoBridge] Guest joined: streamId=%s, label=%s", streamId.c_str(), label.c_str());
                if (roomState_) {
                    roomState_->onGuestJoined(streamId, label);
                }
            }

        } else if (action == "director-connected") {
            // {}
            blog(LOG_INFO, "[VdoBridge] Director connected");

        } else if (action == "joining-room") {
            // { roomId: "MYROOM" }
            std::string roomId = eventData.value("roomId", "");
            blog(LOG_INFO, "[VdoBridge] Joining room: %s", roomId.c_str());

        } else if (action == "iframe-loaded" || action == "iframe-ready") {
            // {}
            blog(LOG_INFO, "[VdoBridge] Iframe loaded");
            onIframeReady();

        } else if (action == "remote-mute-state") {
            // { value: true, uuid: "stream-id" }
            bool value = eventData.value("value", false);
            std::string uuid = eventData.value("uuid", "");
            if (!uuid.empty() && roomState_) {
                blog(LOG_DEBUG, "[VdoBridge] Remote mute state: uuid=%s, muted=%d", uuid.c_str(), value);
                roomState_->onGuestMuteChanged(uuid, value);
            }

        } else if (action == "remote-video-mute-state") {
            // { value: false, uuid: "stream-id" }
            bool value = eventData.value("value", false);
            std::string uuid = eventData.value("uuid", "");
            if (!uuid.empty() && roomState_) {
                blog(LOG_DEBUG, "[VdoBridge] Remote video mute state: uuid=%s, blinded=%d", uuid.c_str(), value);
                roomState_->onGuestVideoMuteChanged(uuid, value);
            }

        } else if (action == "remoteStats" || action == "stats") {
            // { uuid: "...", bitrate: 2500, packetLoss: 0.1, resolution: "1920x1080" }
            std::string uuid = eventData.value("uuid", "");
            int bitrate = eventData.value("bitrate", 0);
            float packetLoss = eventData.value("packetLoss", 0.0f);
            std::string resolution = eventData.value("resolution", "");
            if (!uuid.empty() && roomState_) {
                blog(LOG_DEBUG, "[VdoBridge] Remote stats: uuid=%s, bitrate=%d, packetLoss=%.1f, resolution=%s",
                              uuid.c_str(), bitrate, packetLoss, resolution.c_str());
                roomState_->onGuestStatsUpdated(uuid, bitrate, packetLoss, resolution);
            }

        } else if (action == "guestList") {
            // Array of guests: [{ streamId, label, uuid, ... }, ...]
            if (eventData.is_array() && roomState_) {
                for (const auto& guest : eventData) {
                    std::string streamId = guest.value("streamId", "");
                    std::string label = guest.value("label", "");
                    if (!streamId.empty()) {
                        roomState_->onGuestJoined(streamId, label);
                    }
                }
                blog(LOG_INFO, "[VdoBridge] Received guest list with %zu guests", eventData.size());
            }

        } else if (action == "guest-left" || action == "guest-disconnected") {
            // { streamId: "abc123" } or { uuid: "..." }
            std::string streamId = eventData.value("streamId", "");
            if (streamId.empty()) {
                streamId = eventData.value("uuid", "");
            }
            if (!streamId.empty() && roomState_) {
                blog(LOG_INFO, "[VdoBridge] Guest left: %s", streamId.c_str());
                roomState_->onGuestLeft(streamId);
            }

        } else {
            blog(LOG_DEBUG, "[VdoBridge] Unhandled iframe event action: %s", action.c_str());
        }
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "[VdoBridge] Exception in parseAndDispatchEvent for action '%s': %s", action.c_str(), e.what());
    }
}