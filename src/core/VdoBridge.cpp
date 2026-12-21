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
#include "core/VdoUrlBuilder.hpp"
#include "core/WinHttpGet.hpp"
#include "core/LocalBridgeServer.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>

#include <bcrypt.h>

#include <QTimer>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <random>
#include <set>
#include <string>
#include <thread>

namespace {

/// VDO.Ninja remote API server. The page connects to the same server through
/// its own websocket when the URL carries &api=<key>.
constexpr const char* kApiServer = "https://api.vdo.ninja";

/// Poll interval for getDetails, in milliseconds.
constexpr int kPollIntervalMs = 2500;

/// Shorten a response body for logging.
std::string shortBody(std::string text) {
    if (text.size() > 200) {
        text.resize(200);
    }
    return text;
}

/// Read a JSON string member, or return fallback.
std::string jsonString(const nlohmann::json& object, const char* key, const char* fallback) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_string()) {
        return fallback;
    }
    return it->get<std::string>();
}

/// Read a JSON bool member, or return false.
bool jsonBool(const nlohmann::json& object, const char* key) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_boolean()) {
        return false;
    }
    return it->get<bool>();
}

/// Read a JSON number member as int, or return 0.
int jsonInt(const nlohmann::json& object, const char* key) {
    auto it = object.find(key);
    if (it == object.end() || !it->is_number()) {
        return 0;
    }
    return it->get<int>();
}

} // namespace

VdoBridge::VdoBridge(RoomStateManager* roomState, QObject* parent)
    : QObject(parent)
    , roomState_(roomState)
    , http_(std::make_shared<HttpState>())
    , pollTimer_(new QTimer(this))
    , eventTimer_(new QTimer(this)) {
    http_->roomState = roomState;
    pollTimer_->setInterval(kPollIntervalMs);
    connect(pollTimer_, &QTimer::timeout, this, [this]() {
        pollDetails();
        pollStats();
    });
    // The loopback server collects iframe events on its own thread; drain them
    // on the UI thread so the signals stay on the Qt thread.
    eventTimer_->setInterval(150);
    connect(eventTimer_, &QTimer::timeout, this, &VdoBridge::pollServerEvents);
}

VdoBridge::~VdoBridge() {
    stopDirector();

    // Stop the HTTP workers before this object and the room state go away.
    {
        std::lock_guard<std::mutex> lock(http_->lock);
        http_->alive = false;
        http_->roomState = nullptr;
    }
}

std::string VdoBridge::generateApiKey() {
    // The key is the only credential on api.vdo.ninja, so it must come from the
    // OS random generator (128 bits), not a 32-bit-seeded PRNG.
    static const char hex_chars[] = "0123456789abcdef";
    unsigned char bytes[16] = {};
    const NTSTATUS status = BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    if (status < 0) {
        blog(LOG_ERROR, "[VdoBridge] BCryptGenRandom failed (0x%08lx)", static_cast<unsigned long>(status));
        return std::string();
    }

    std::string key;
    key.reserve(32);
    for (unsigned char b : bytes) {
        key += hex_chars[b >> 4];
        key += hex_chars[b & 0x0F];
    }
    return key;
}

std::string VdoBridge::buildDirectorUrl(const DirectorConfig& config, const std::string& apiKey) const {
    std::string host = config.customHostUrl.empty() ? "https://vdo.ninja" : config.customHostUrl;
    std::string url = vdoUrl::buildDirectorUrl(host, config.roomName, config.password, apiKey);
    // When Return Feed is enabled, add &noaudio to disable incoming audio playback
    // on the director page (feedback prevention). &noaudio is a viewer-side
    // parameter that works on director pages too, since the director receives
    // incoming guest streams. Note: &noaudio disables audio playback (hearing),
    // not mic capture. To disable mic capture, use &audiodevice=0 instead.
    if (config.returnFeedEnabled) {
        url += "&noaudio";
    }
    return url;
}

std::string VdoBridge::apiBaseUrl() const {
    if (bridgeApiKey_.empty()) {
        return {};
    }
    return std::string(kApiServer) + "/" + bridgeApiKey_;
}

std::string VdoBridge::prepareBrowserUrl(const std::string& directorUrl) {
    server_.reset();
    eventTimer_->stop();

    std::string iframeUrl = directorUrl;
    iframeUrl += (directorUrl.find('?') == std::string::npos ? "?" : "&");
    iframeUrl += "iframetarget=*";

    server_ = std::make_unique<LocalBridgeServer>();
    std::string browserUrl = directorUrl;
    if (server_->start(iframeUrl)) {
        eventTimer_->start();
        blog(LOG_INFO, "[VdoBridge] Director page runs in the loopback iframe bridge");
        browserUrl = server_->pageUrl();
    } else {
        server_.reset();
        blog(LOG_WARNING, "[VdoBridge] Loopback iframe bridge not available; "
                          "incoming chat and guest tally are off");
    }
    // The page starts fresh, so any cached iframe state must be sent again.
    emit directorPageReloaded();
    return browserUrl;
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
    if (bridgeApiKey_.empty()) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(http_->lock);
        http_->alive = true;
        http_->roomState = roomState_;
        http_->warnedAboutTimeout = false;
    }
    http_->detailsInFlight = false;
    http_->statsInFlight = false;

    std::string directorUrl = buildDirectorUrl(config, bridgeApiKey_);
    std::string logUrl = vdoUrl::maskUrlForLog(directorUrl);

    blog(LOG_INFO, "[VdoBridge] Starting Director bridge for room: %s", config.roomName.c_str());
    blog(LOG_DEBUG, "[VdoBridge] Director URL: %s", logUrl.c_str());

    // Embed the Director page in a local wrapper page when possible. The
    // wrapper relays iframe events (incoming chat, hand raised) and lets the
    // plugin send iframe-only commands (tally). If the local server fails,
    // fall back to loading the Director URL directly as before.
    const std::string browserUrl = prepareBrowserUrl(directorUrl);

    // Create browser_source settings
    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "url", browserUrl.c_str());
    obs_data_set_int(settings, "width", 1920);
    obs_data_set_int(settings, "height", 1080);
    // Route page audio into OBS only. Never play guest sound through the
    // computer speakers: that loops back through the microphone.
    obs_data_set_bool(settings, "reroute_audio", true);
    obs_data_set_bool(settings, "shutdown", false);
    obs_data_set_bool(settings, "restart_when_active", false);
    // Hide the Director page: the dock is the visible UI.
    obs_data_set_string(settings, "css", "body { display: none; }");

    directorSource_ = obs_source_create_private("browser_source", "vdoninja_director_bridge", settings);
    obs_data_release(settings);
    if (!directorSource_) {
        blog(LOG_ERROR, "[VdoBridge] Failed to create private browser_source "
                        "(browser_source type not found or obs-browser not loaded)");
        bridgeApiKey_.clear();
        server_.reset();
        eventTimer_->stop();
        return false;
    }

    blog(LOG_INFO, "[VdoBridge] Private browser_source created; API polling starts in %d ms",
         kPollIntervalMs);
    pollTimer_->start();
    return true;
}

void VdoBridge::stopDirector() {
    pollTimer_->stop();
    eventTimer_->stop();
    http_->detailsInFlight = false;
    http_->statsInFlight = false;

    if (!directorSource_) {
        server_.reset();
        bridgeApiKey_.clear();
        return;
    }

    blog(LOG_INFO, "[VdoBridge] Stopping Director bridge");

    // Let any preview drop its reference first.
    emit directorStopping();

    // Set shutdown flag to stop the browser page cleanly.
    obs_data_t* settings = obs_data_create();
    obs_data_set_bool(settings, "shutdown", true);
    obs_source_update(directorSource_, settings);
    obs_data_release(settings);

    obs_source_release(directorSource_);
    directorSource_ = nullptr;
    server_.reset();
    bridgeApiKey_.clear();

    blog(LOG_INFO, "[VdoBridge] Director bridge stopped");
}

bool VdoBridge::isDirectorActive() const {
    return directorSource_ != nullptr;
}

void VdoBridge::setPreviewVisible(bool visible) {
    if (!directorSource_) {
        return;
    }

    obs_data_t* settings = obs_data_create();
    // The page is blank while the preview is hidden. restart_when_active stays
    // off so showing the preview does not reload the page and drop the room.
    obs_data_set_string(settings, "css", visible ? "" : "body { display: none; }");
    obs_data_set_bool(settings, "restart_when_active", false);
    obs_data_set_int(settings, "width", 1280);
    obs_data_set_int(settings, "height", 720);
    obs_source_update(directorSource_, settings);
    obs_data_release(settings);
}

void VdoBridge::setReturnFeedEnabled(bool enabled) {
    if (currentConfig_.returnFeedEnabled == enabled) {
        return;
    }
    currentConfig_.returnFeedEnabled = enabled;
    blog(LOG_INFO, "[VdoBridge] Return Feed %s", enabled ? "enabled" : "disabled");
    if (!directorSource_) {
        return;
    }
    // Reload the director page with or without &noaudio. The wrapper page is
    // rebuilt so the embedded iframe gets the new URL, and iframe commands
    // (tally) keep working after the reload.
    const std::string url = buildDirectorUrl(currentConfig_, bridgeApiKey_);
    const std::string browserUrl = prepareBrowserUrl(url);
    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "url", browserUrl.c_str());
    obs_source_update(directorSource_, settings);
    obs_data_release(settings);
}

void VdoBridge::sendApiCommand(const std::string& action,
                               const std::string& target,
                               const std::string& value) {
    const std::string base = apiBaseUrl();
    if (base.empty()) {
        blog(LOG_WARNING, "[VdoBridge] Cannot send '%s': Director bridge not active", action.c_str());
        return;
    }

    const std::string url = base + "/" + vdoUrl::encodeQueryValue(action) + "/" +
                            vdoUrl::encodeQueryValue(target) + "/" +
                            vdoUrl::encodeQueryValue(value);

    // The call blocks, so it runs on its own thread.
    std::thread([url, action]() {
        std::string body;
        std::string error;
        if (!vdoHttp::httpGet(url, body, error)) {
            blog(LOG_WARNING, "[VdoBridge] '%s' request failed: %s", action.c_str(), error.c_str());
            return;
        }

        const std::string text = shortBody(body);
        if (text == "timeout" || text == "failed") {
            blog(LOG_WARNING, "[VdoBridge] VDO.Ninja did not answer '%s' (%s). "
                              "Check that the room is open and the page is connected.",
                 action.c_str(), text.c_str());
            return;
        }

        blog(LOG_DEBUG, "[VdoBridge] '%s' answered: %s", action.c_str(), text.c_str());
    }).detach();
}

void VdoBridge::sendMicCommand(const std::string& target, const std::string& value) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendMicCommand: empty target");
        return;
    }
    if (value != "true" && value != "false" && value != "toggle") {
        blog(LOG_WARNING, "[VdoBridge] sendMicCommand: invalid value '%s'", value.c_str());
        return;
    }

    sendApiCommand("mic", target, value);
    blog(LOG_DEBUG, "[VdoBridge] sendMicCommand: target=%s, value=%s", target.c_str(), value.c_str());
}

void VdoBridge::sendCameraCommand(const std::string& target, bool blind) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendCameraCommand: empty target");
        return;
    }

    // API action "video" mutes the guest camera. Value true = camera off.
    sendApiCommand("video", target, blind ? "true" : "false");
    blog(LOG_DEBUG, "[VdoBridge] sendCameraCommand: target=%s, blind=%d", target.c_str(), blind);
}

void VdoBridge::sendHangupCommand(const std::string& target) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendHangupCommand: empty target");
        return;
    }

    sendApiCommand("hangup", target, "null");
    blog(LOG_DEBUG, "[VdoBridge] sendHangupCommand: target=%s", target.c_str());
}

void VdoBridge::sendAddSceneCommand(const std::string& target, int scene) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendAddSceneCommand: empty target");
        return;
    }
    if (scene < 1 || scene > 8) {
        blog(LOG_WARNING, "[VdoBridge] sendAddSceneCommand: invalid scene %d", scene);
        return;
    }

    sendApiCommand("addScene", target, std::to_string(scene));
    blog(LOG_DEBUG, "[VdoBridge] sendAddSceneCommand: target=%s, scene=%d", target.c_str(), scene);
}

void VdoBridge::sendSceneMembershipCommand(const std::string& target, int scene, bool enabled) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendSceneMembershipCommand: empty target");
        return;
    }
    if (scene < 0 || scene > 8) {
        blog(LOG_WARNING, "[VdoBridge] sendSceneMembershipCommand: invalid scene %d", scene);
        return;
    }
    const std::string base = apiBaseUrl();
    if (base.empty()) {
        blog(LOG_WARNING, "[VdoBridge] Cannot set scene: Director bridge not active");
        return;
    }

    // setScene with value2 sets the state explicitly. Older VDO.Ninja versions
    // lack it; then the fallback is the plain addScene toggle.
    nlohmann::json payload = {
        {"action", "setScene"},
        {"target", target},
        {"value", scene},
        {"value2", enabled},
    };
    const std::string postUrl = base;
    const std::string json = payload.dump();
    const std::string toggleUrl = base + "/addScene/" + vdoUrl::encodeQueryValue(target) + "/" +
                                  std::to_string(scene);

    std::thread([postUrl, json, toggleUrl, target, scene, enabled]() {
        std::string body;
        std::string error;
        std::string text;
        if (vdoHttp::httpPostJson(postUrl, json, body, error)) {
            text = shortBody(body);
        }
        blog(LOG_INFO, "[VdoBridge] setScene guest=%s scene=%d in=%d answer='%s' %s",
             target.c_str(), scene, enabled ? 1 : 0, text.c_str(), error.c_str());

        // A page that knows setScene answers with the new state. Done only
        // when that state is the one asked for. Some pages answer "false"
        // without acting on value2, so a mismatch falls back to the toggle.
        const std::string wanted = enabled ? "true" : "false";
        if (text == wanted) {
            return;
        }

        if (!vdoHttp::httpGet(toggleUrl, body, error)) {
            blog(LOG_WARNING, "[VdoBridge] addScene request failed: %s", error.c_str());
            return;
        }
        const std::string toggled = shortBody(body);
        blog(LOG_INFO, "[VdoBridge] addScene toggle guest=%s scene=%d answer='%s'",
             target.c_str(), scene, toggled.c_str());

        // The toggle answers with the new state. If it went the wrong way
        // (the guest was already in that state), toggle once more.
        const bool nowIn = toggled == "true";
        if ((toggled == "true" || toggled == "false") && nowIn != enabled) {
            if (vdoHttp::httpGet(toggleUrl, body, error)) {
                blog(LOG_INFO, "[VdoBridge] addScene toggled back guest=%s answer='%s'",
                     target.c_str(), shortBody(body).c_str());
            }
        }
    }).detach();
}

void VdoBridge::sendSetSlotCommand(const std::string& target, int slot) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendSetSlotCommand: empty target");
        return;
    }
    if (slot < 0 || slot > 99) {
        blog(LOG_WARNING, "[VdoBridge] sendSetSlotCommand: invalid slot %d", slot);
        return;
    }

    sendApiCommand("setslot", target, std::to_string(slot));
    blog(LOG_DEBUG, "[VdoBridge] sendSetSlotCommand: target=%s, slot=%d", target.c_str(), slot);
}

void VdoBridge::sendSoloVideoCommand(const std::string& target) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendSoloVideoCommand: empty target");
        return;
    }

    // The API toggles the highlight; a "null" value keeps the toggle.
    sendApiCommand("soloVideo", target, "null");
    blog(LOG_DEBUG, "[VdoBridge] sendSoloVideoCommand: target=%s", target.c_str());
}

void VdoBridge::sendLayoutCommand(int layout) {
    if (layout < 0 || layout > 8) {
        blog(LOG_WARNING, "[VdoBridge] sendLayoutCommand: invalid layout %d", layout);
        return;
    }

    if (layout == 0) {
        // False removes the custom layout and returns to the automatic layout.
        sendApiCommand("layout", "null", "false");
    } else {
        sendApiCommand("layout", "null", std::to_string(layout));
    }
    blog(LOG_DEBUG, "[VdoBridge] sendLayoutCommand: layout=%d", layout);
}

void VdoBridge::sendRenameCommand(const std::string& target, const std::string& label) {
    if (target.empty() || label.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendRenameCommand: empty target or label");
        return;
    }

    // "label" is a custom action in the self-hosted VDO.Ninja page (lib.js):
    // it updates the guest label and sends the changeLabel message to the guest.
    sendApiCommand("label", target, label);
    blog(LOG_DEBUG, "[VdoBridge] sendRenameCommand: target=%s label=%s",
         target.c_str(), label.c_str());
}

void VdoBridge::sendHideCommand(const std::string& target, bool hide) {
    if (target.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendHideCommand: empty target");
        return;
    }

    // "hide" is a custom action in the self-hosted VDO.Ninja page (lib.js):
    // it calls the page's own hide/unhide guest function.
    sendApiCommand("hide", target, hide ? "true" : "false");
    blog(LOG_DEBUG, "[VdoBridge] sendHideCommand: target=%s hide=%d", target.c_str(), hide ? 1 : 0);
}

void VdoBridge::sendBitrateCommand(const std::string& target, int bitrateKbps) {
    if (bitrateKbps < 0) {
        blog(LOG_WARNING, "[VdoBridge] sendBitrateCommand: invalid bitrate %d", bitrateKbps);
        return;
    }

    // The VDO.Ninja API applies "bitrate" to every incoming stream. It has no
    // per-guest bitrate command, so refuse a per-guest target instead of
    // silently changing the whole room.
    if (!target.empty() && target != "*") {
        blog(LOG_WARNING, "[VdoBridge] Per-guest bitrate is not supported by the VDO.Ninja API. "
                          "Ignored target '%s' (%d kbps).",
             target.c_str(), bitrateKbps);
        return;
    }

    if (bitrateKbps == 0) {
        // The API reads value true as "unlock and reset the bitrate".
        sendApiCommand("bitrate", "null", "true");
        blog(LOG_DEBUG, "[VdoBridge] sendBitrateCommand: room-wide bitrate reset");
        return;
    }

    sendApiCommand("bitrate", "null", std::to_string(bitrateKbps));
    blog(LOG_DEBUG, "[VdoBridge] sendBitrateCommand: room-wide bitrate=%d", bitrateKbps);
}

void VdoBridge::sendChatCommand(const std::string& message) {
    if (message.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendChatCommand: empty message");
        return;
    }
    sendApiCommand("sendChat", "null", message);
}

void VdoBridge::sendDirectorChatCommand(const std::string& target, const std::string& message) {
    if (target.empty() || message.empty()) {
        blog(LOG_WARNING, "[VdoBridge] sendDirectorChatCommand: empty target or message");
        return;
    }
    sendApiCommand("sendDirectorChat", target, message);
}

void VdoBridge::sendGuestTallyCommand(const std::string& target, int tally) {
    if (target.empty()) {
        return;
    }
    if (!hasIframeBridge()) {
        blog(LOG_DEBUG, "[VdoBridge] sendGuestTallyCommand: iframe bridge not active "
                        "(target=%s tally=%d)", target.c_str(), tally);
        return;
    }
    const char* value = tally >= 2 ? "onair" : tally == 1 ? "standby" : "off";
    sendIframeCommand(nlohmann::json{
        {"action", "tallylight"},
        {"target", target},
        {"value", value},
    });
    blog(LOG_DEBUG, "[VdoBridge] sendGuestTallyCommand: target=%s tally=%s",
         target.c_str(), value);
}

bool VdoBridge::hasIframeBridge() const {
    return server_ && server_->running();
}

void VdoBridge::sendIframeCommand(const nlohmann::json& command) {
    if (hasIframeBridge()) {
        server_->enqueueCommand(command);
    }
}

void VdoBridge::pollServerEvents() {
    if (!server_) {
        return;
    }
    const auto events = server_->takeEvents();
    for (const auto& event : events) {
        handleIframeEvent(event);
    }
}

void VdoBridge::handleIframeEvent(const nlohmann::json& event) {
    if (!event.is_object()) {
        return;
    }

    auto firstString = [](const nlohmann::json& object,
                          std::initializer_list<const char*> keys) -> std::string {
        for (const char* key : keys) {
            auto it = object.find(key);
            if (it != object.end() && it->is_string()) {
                return it->get<std::string>();
            }
        }
        return {};
    };

    std::string lowerAction = jsonString(event, "action", "");
    std::transform(lowerAction.begin(), lowerAction.end(), lowerAction.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    // Sender: prefer the guest label known for the stream ID, then any name
    // field sent with the event.
    auto resolveSender = [this, &event, &firstString](const nlohmann::json& source) {
        std::string streamId = firstString(source, {"streamID", "streamId", "streamid"});
        if (streamId.empty()) {
            streamId = firstString(event, {"streamID", "streamId", "streamid"});
        }
        if (!streamId.empty() && roomState_) {
            auto guest = roomState_->getGuest(streamId);
            if (guest && !guest->label.empty()) {
                return guest->label;
            }
        }
        std::string name = firstString(source, {"from", "name", "label", "sender", "user"});
        if (name.empty()) {
            name = firstString(event, {"from", "name", "label", "sender", "user"});
        }
        if (name.empty() && !streamId.empty()) {
            name = streamId;
        }
        return name.empty() ? std::string("Guest") : name;
    };

    // Incoming chat: VDO.Ninja uses several shapes (gotChat object/string, or
    // action "chat" with a value). Handle each one defensively.
    const bool isChatKey = event.contains("gotChat") || event.contains("chat") ||
                           lowerAction.find("chat") != std::string::npos;
    if (isChatKey && lowerAction != "sendchat" && lowerAction != "senddirectorchat") {
        const nlohmann::json* payload = &event;
        if (event.contains("gotChat")) {
            payload = &event["gotChat"];
        } else if (event.contains("chat")) {
            payload = &event["chat"];
        } else if (event.contains("value")) {
            payload = &event["value"];
        }

        std::string message;
        std::string sender;
        if (payload->is_string()) {
            message = payload->get<std::string>();
        } else if (payload->is_object()) {
            message = firstString(*payload, {"message", "text", "value", "chat", "msg", "data"});
            sender = resolveSender(*payload);
        } else if (payload->is_array() && !payload->empty() && (*payload)[0].is_string()) {
            message = (*payload)[0].get<std::string>();
        }
        if (message.empty()) {
            return;
        }
        if (sender.empty()) {
            sender = resolveSender(event);
        }
        emit chatReceived(QString::fromStdString(sender), QString::fromStdString(message));
        return;
    }

    // Raise-hand notices. Ignore our own togglehand echo.
    const bool isHand = lowerAction.find("hand") != std::string::npos || event.contains("gotHand");
    if (isHand && lowerAction != "togglehand") {
        const nlohmann::json* payload = &event;
        if (event.contains("gotHand")) {
            payload = &event["gotHand"];
        }
        bool raised = true;
        auto readBool = [](const nlohmann::json& object, const char* key, bool& out) {
            auto it = object.find(key);
            if (it != object.end() && it->is_boolean()) {
                out = it->get<bool>();
                return true;
            }
            return false;
        };
        if (payload->is_object()) {
            if (!readBool(*payload, "raised", raised) &&
                !readBool(*payload, "value", raised)) {
                readBool(*payload, "hand", raised);
            }
        } else if (payload->is_string()) {
            raised = payload->get<std::string>() != "false";
        } else if (event.contains("value") && event["value"].is_boolean()) {
            raised = event["value"].get<bool>();
        }
        if (lowerAction.find("lower") != std::string::npos ||
            lowerAction.find("down") != std::string::npos) {
            raised = false;
        }
        const std::string sender = resolveSender(payload->is_object() ? *payload : event);
        emit handRaised(QString::fromStdString(sender), raised);
    }
}

void VdoBridge::pollDetails() {
    if (!directorSource_ || http_->detailsInFlight.exchange(true)) {
        return;
    }

    const std::string base = apiBaseUrl();
    if (base.empty()) {
        http_->detailsInFlight = false;
        return;
    }

    const std::string url = base + "/getDetails";

    // WinHTTP blocks, so the request runs on its own short-lived thread. The
    // thread only uses the shared state, and stops before this QObject frees.
    auto http = http_;
    std::thread([this, http, url]() {
        std::string body;
        std::string error;

        if (!vdoHttp::httpGet(url, body, error)) {
            blog(LOG_DEBUG, "[VdoBridge] getDetails failed: %s", error.c_str());
            http->detailsInFlight = false;
            return;
        }

        nlohmann::json details = nlohmann::json::parse(body, nullptr, false);
        if (details.is_discarded() || !details.is_object() || details.empty()) {
            // "timeout" / "failed" / not JSON: the page is not connected yet.
            // Keep the current guest list untouched.
            std::lock_guard<std::mutex> lock(http->lock);
            if (http->alive && !http->warnedAboutTimeout) {
                http->warnedAboutTimeout = true;
                blog(LOG_WARNING, "[VdoBridge] getDetails returned no state yet: %s",
                     shortBody(body).c_str());
            }
            http->detailsInFlight = false;
            return;
        }

        {
            std::lock_guard<std::mutex> lock(http->lock);
            if (http->alive) {
                http->warnedAboutTimeout = false;
                applyDetails(details);
            }
        }
        http->detailsInFlight = false;
    }).detach();
}

void VdoBridge::applyDetails(const nlohmann::json& details) {
    if (!roomState_) {
        return;
    }

    std::set<std::string> seen;
    bool sawSelf = false;

    for (auto it = details.begin(); it != details.end(); ++it) {
        if (!it.value().is_object()) {
            continue;
        }
        const nlohmann::json& guest = it.value();

        // The director's own feed is listed with localStream = true.
        if (jsonBool(guest, "localStream")) {
            sawSelf = true;
            continue;
        }

        const std::string streamId = jsonString(guest, "streamID", "");
        if (streamId.empty()) {
            continue;
        }

        std::string label = jsonString(guest, "label", "");
        if (label.empty()) {
            label = "Guest";
        }

        seen.insert(streamId);
        roomState_->onGuestJoined(streamId, label);

        const bool muted = jsonBool(guest, "muted");
        const bool videoMuted = jsonBool(guest, "videoMuted");

        auto current = roomState_->getGuest(streamId);
        if (current && current->isMuted != muted) {
            roomState_->onGuestMuteChanged(streamId, muted);
        }
        if (current && current->isBlinded != videoMuted) {
            roomState_->onGuestVideoMuteChanged(streamId, videoMuted);
        }

        const int slot = jsonInt(guest, "slot");
        const bool featured = jsonBool(guest, "featured");
        if (current && current->slot != slot) {
            roomState_->onGuestSlotChanged(streamId, slot);
        }
        if (current && current->isFeatured != featured) {
            roomState_->onGuestFeaturedChanged(streamId, featured);
        }
        if (current && current->label != label) {
            roomState_->onGuestLabelChanged(streamId, label);
        }

        bool hidden = false;
        auto others = guest.find("others");
        if (others != guest.end() && others->is_object()) {
            auto hide = others->find("hide-guest");
            if (hide != others->end()) {
                if (hide->is_boolean()) {
                    hidden = hide->get<bool>();
                } else if (hide->is_number()) {
                    hidden = hide->get<int>() != 0;
                } else if (hide->is_string()) {
                    const std::string value = hide->get<std::string>();
                    hidden = (value == "1" || value == "true");
                }
            }
        }
        if (current && current->isHidden != hidden) {
            roomState_->onGuestHiddenChanged(streamId, hidden);
        }
    }

    // Only remove guests when the page sent a full answer. A partial or empty
    // answer must not wipe the list.
    if (sawSelf) {
        const auto guests = roomState_->getAllGuests();
        for (const auto& entry : guests) {
            if (seen.find(entry.first) == seen.end()) {
                roomState_->onGuestLeft(entry.first);
            }
        }
    }
}

void VdoBridge::pollStats() {
    if (!directorSource_ || http_->statsInFlight.exchange(true)) {
        return;
    }

    const std::string base = apiBaseUrl();
    if (base.empty()) {
        http_->statsInFlight = false;
        return;
    }

    // No target and no value: the page answers getQuickStats() for all guests.
    const std::string url = base + "/getStats";

    auto http = http_;
    std::thread([this, http, url]() {
        std::string body;
        std::string error;

        if (!vdoHttp::httpGet(url, body, error)) {
            blog(LOG_DEBUG, "[VdoBridge] getStats failed: %s", error.c_str());
            http->statsInFlight = false;
            return;
        }

        nlohmann::json stats = nlohmann::json::parse(body, nullptr, false);
        auto inbound = stats.is_object() ? stats.find("inbound") : stats.end();
        if (stats.is_discarded() || inbound == stats.end() || !inbound->is_object()) {
            // "timeout" / "failed": the page is not connected yet.
            http->statsInFlight = false;
            return;
        }

        {
            std::lock_guard<std::mutex> lock(http->lock);
            if (http->alive) {
                applyStats(*inbound);
            }
        }
        http->statsInFlight = false;
    }).detach();
}

void VdoBridge::applyStats(const nlohmann::json& inbound) {
    if (!roomState_) {
        return;
    }

    for (auto it = inbound.begin(); it != inbound.end(); ++it) {
        if (!it.value().is_object()) {
            continue;
        }

        const std::string streamId = it.key();
        if (streamId.empty()) {
            continue;
        }

        const nlohmann::json& stats = it.value();
        const int bitrateKbps = jsonInt(stats, "videoBitrate_kbps") +
                                jsonInt(stats, "audioBitrate_kbps");
        const std::string resolution = jsonString(stats, "resolution", "");

        // Packet loss is stored per track id. Report the worst track.
        float lossPct = 0.0f;
        for (auto track = stats.begin(); track != stats.end(); ++track) {
            if (!track.value().is_object()) {
                continue;
            }
            auto loss = track.value().find("packetLoss_in_percentage");
            if (loss != track.value().end() && loss->is_number()) {
                lossPct = std::max(lossPct, loss->get<float>());
            }
        }

        // Unknown stream IDs are ignored inside RoomStateManager.
        roomState_->onGuestStatsUpdated(streamId, bitrateKbps, lossPct, resolution);
    }
}
