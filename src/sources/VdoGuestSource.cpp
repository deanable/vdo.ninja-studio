/* VDO.Ninja Studio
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

#include "sources/VdoGuestSource.hpp"
#include "core/RoomStateManager.hpp"
#include "core/VdoBridge.hpp"
#include "core/VdoUrlBuilder.hpp"

#include <obs-module.h>

#include <QSettings>

#include <algorithm>
#include <cstring>
#include <new>

// Single global manager instance (no static singleton).
VdoGuestSourceManager vdo_guest_source_manager;

namespace {

/// Audio selector value that turns guest audio off.
constexpr const char* kAudioNone = "none";

/// A locale key, a saved placeholder or the OBS default source name is not a
/// real guest stream ID.
bool isPlaceholderStreamId(const std::string& streamId, obs_source_t* source) {
    if (streamId.empty()) {
        return true;
    }
    if (streamId.rfind("VdoGuestSource.", 0) == 0) {
        return true;
    }
    if (source) {
        const char* name = obs_source_get_name(source);
        if (name && streamId == name) {
            return true;
        }
    }
    return false;
}

/// First guest stream ID in the current room, or an empty string.
std::string firstRoomGuestId(RoomStateManager* roomState) {
    if (!roomState) {
        return std::string();
    }
    const auto roomGuests = roomState->getAllGuests();
    for (const auto& entry : roomGuests) {
        if (!entry.first.empty()) {
            return entry.first;
        }
    }
    return std::string();
}

} // namespace

VdoGuestSourceManager::VdoGuestSourceManager() {}

VdoGuestSourceManager::~VdoGuestSourceManager() {
    // OBS destroys every source before the module unloads, so no instance
    // should be left here. Only log; do not touch OBS after unload.
    std::lock_guard<std::mutex> lock(mutex);
    if (!instances.empty()) {
        blog(LOG_WARNING, "VdoGuestSource: %zu guest source instance(s) still live at unload",
             instances.size());
    }
    instances.clear();
    guests.clear();
}

void VdoGuestSourceManager::init(RoomStateManager* roomState, VdoBridge* vdoBridge) {
    roomState_ = roomState;
    vdoBridge_ = vdoBridge;
}

static std::string buildSoloUrlForStream(const std::string& streamId,
                                          const std::string& label,
                                          const std::string& room,
                                          const std::string& password,
                                          int bitrateKbps,
                                          const std::string& codec,
                                          bool includeAudio) {
    QSettings appSettings("VDO.Ninja", "Studio");
    QString serverUrl = appSettings.value("serverUrl", "https://vdo.ninja").toString();
    return vdoUrl::buildSoloViewUrl(serverUrl.toStdString(), streamId, label, room, password,
                                    bitrateKbps, codec, includeAudio);
}

/// Read a locale string, with a built-in English fallback when the locale
/// file is missing or not loaded.
static const char* guestText(const char* key, const char* fallback) {
    const char* text = obs_module_text(key);
    if (!text || !*text || std::strcmp(text, key) == 0) {
        return fallback;
    }
    return text;
}

static obs_source_t* createPrivateBrowserSource(const std::string& name,
                                                 const std::string& url,
                                                 bool rerouteAudio) {
    obs_data_t* props = obs_data_create();
    obs_data_set_string(props, "url", url.c_str());
    obs_data_set_bool(props, "reroute_audio", rerouteAudio);
    obs_data_set_bool(props, "is_local_file", false);
    obs_data_set_bool(props, "shutdown", false);
    obs_data_set_int(props, "width", 1920);
    obs_data_set_int(props, "height", 1080);
    obs_source_t* browser = obs_source_create_private("browser_source", name.c_str(), props);
    obs_data_release(props);
    return browser;
}

VdoGuestSourceInstance* VdoGuestSourceManager::createInstance(obs_data_t* settings, obs_source_t* source) {
    // Read video and audio stream IDs from settings.
    std::string videoStreamId;
    std::string audioStreamId;
    bool audioDisabled = false;

    if (settings) {
        const char* videoSid = obs_data_get_string(settings, "videoStreamId");
        if (videoSid && *videoSid) {
            videoStreamId = videoSid;
        }
        const char* audioSid = obs_data_get_string(settings, "audioStreamId");
        if (audioSid && *audioSid) {
            if (std::strcmp(audioSid, kAudioNone) == 0) {
                audioDisabled = true;
            } else {
                audioStreamId = audioSid;
            }
        }
    }
    // Drop placeholder IDs left by older builds (for example a locale key).
    if (isPlaceholderStreamId(videoStreamId, source)) {
        videoStreamId.clear();
        if (settings) {
            const char* legacySid = obs_data_get_string(settings, "streamId");
            if (legacySid && *legacySid && !isPlaceholderStreamId(legacySid, source)) {
                videoStreamId = legacySid;
            }
        }
    }
    // No stream selected in settings: use the first guest in the room.
    if (videoStreamId.empty()) {
        videoStreamId = firstRoomGuestId(roomState_);
    }
    if (videoStreamId.empty()) {
        blog(LOG_WARNING, "VdoGuestSource: create called without videoStreamId");
        return nullptr;
    }
    if (isPlaceholderStreamId(audioStreamId, source)) {
        audioStreamId.clear();
    }
    // Drop a saved audio stream ID that is not a guest in the current room.
    if (!audioDisabled && !audioStreamId.empty() && audioStreamId != videoStreamId && roomState_ &&
        !roomState_->getGuest(audioStreamId).has_value()) {
        audioStreamId.clear();
    }
    // If audioStreamId is empty, default to videoStreamId (same guest for both).
    if (!audioDisabled && audioStreamId.empty()) {
        audioStreamId = videoStreamId;
    }

    // Resolve label, host, room, password, bitrate and codec.
    std::string videoLabel = "Guest";
    std::string audioLabel = "Guest";
    std::string room;
    std::string password;
    int bitrateKbps = 4000;
    std::string codec = "h264";

    if (roomState_) {
        room = roomState_->getRoomName();
        password = roomState_->getPassword();
        auto videoGuestInfo = roomState_->getGuest(videoStreamId);
        if (videoGuestInfo.has_value() && !videoGuestInfo.value().label.empty()) {
            videoLabel = videoGuestInfo.value().label;
        }
        if (audioStreamId != videoStreamId && !audioStreamId.empty()) {
            auto audioGuestInfo = roomState_->getGuest(audioStreamId);
            if (audioGuestInfo.has_value() && !audioGuestInfo.value().label.empty()) {
                audioLabel = audioGuestInfo.value().label;
            }
        } else {
            audioLabel = videoLabel;
        }
    }
    if (settings) {
        // The text property overrides the guest label from the room state.
        const char* text = obs_data_get_string(settings, "label");
        if (text && *text && std::strcmp(text, "VdoGuestSource.Name") != 0) {
            videoLabel = text;
            if (audioStreamId == videoStreamId) {
                audioLabel = videoLabel;
            }
        }
        const char* c = obs_data_get_string(settings, "codec");
        if (c && *c) {
            codec = c;
        }
        long long b = obs_data_get_int(settings, "bitrate");
        if (b > 0) {
            bitrateKbps = static_cast<int>(b);
        }
    }

    // Store the resolved stream IDs so the saved source keeps them.
    if (settings) {
        obs_data_set_string(settings, "videoStreamId", videoStreamId.c_str());
        obs_data_set_string(settings, "audioStreamId",
                            audioDisabled ? kAudioNone : audioStreamId.c_str());
    }

    // Build the video URL. No audio here: the audio browser below carries the
    // guest sound, so the guest is not heard twice and does not loop back
    // through the speakers and microphone.
    std::string videoUrl = buildSoloUrlForStream(videoStreamId, videoLabel, room, password,
                                                 bitrateKbps, codec, false);

    // Create video browser_source. Audio is routed to OBS and muted.
    const std::string videoBrowserName = "Guest Video Feed - " + videoLabel;
    obs_source_t* videoBrowser = createPrivateBrowserSource(videoBrowserName, videoUrl, true);
    if (!videoBrowser) {
        blog(LOG_WARNING, "VdoGuestSource: video browser_source not available for stream %s",
             videoStreamId.c_str());
        return nullptr;
    }
    obs_source_set_muted(videoBrowser, true);

    // Create audio browser_source (separate from video so audio can be off).
    obs_source_t* audioBrowser = nullptr;
    std::string audioUrl;
    if (!audioDisabled && !audioStreamId.empty()) {
        audioUrl = buildSoloUrlForStream(audioStreamId, audioLabel, room, password,
                                         bitrateKbps, codec, true);
        const std::string audioBrowserName = "Guest Audio Feed - " + audioLabel;
        audioBrowser = createPrivateBrowserSource(audioBrowserName, audioUrl, true);
        if (!audioBrowser) {
            blog(LOG_WARNING, "VdoGuestSource: audio browser_source not available for stream %s",
                 audioStreamId.c_str());
            obs_source_release(videoBrowser);
            return nullptr;
        }
    }

    // Allocate instance.
    VdoGuestSourceInstance* instance = new (std::nothrow) VdoGuestSourceInstance();
    if (!instance) {
        obs_source_release(videoBrowser);
        if (audioBrowser) {
            obs_source_release(audioBrowser);
        }
        blog(LOG_ERROR, "VdoGuestSource: out of memory for guest %s", videoStreamId.c_str());
        return nullptr;
    }
    instance->videoStreamId = videoStreamId;
    instance->audioStreamId = audioStreamId;
    instance->source = source;
    instance->videoBrowser = videoBrowser;
    instance->audioBrowser = audioBrowser;

    // Link the private browser sources to this source so libobs activates
    // them (loads the page and renders video) while this source is shown.
    if (source) {
        obs_source_add_active_child(source, videoBrowser);
        if (audioBrowser) {
            obs_source_add_active_child(source, audioBrowser);
        }
    }

    {
        std::lock_guard<std::mutex> lock(mutex);
        instances.push_back(instance);
    }

    blog(LOG_INFO, "VdoGuestSource: created guest source video=%s audio=%s URL=%s",
         videoStreamId.c_str(),
         audioBrowser ? audioStreamId.c_str() : kAudioNone,
         vdoUrl::maskUrlForLog(videoUrl).c_str());

    return instance;
}

void VdoGuestSourceManager::destroyInstance(VdoGuestSourceInstance* instance) {
    if (!instance) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex);
        instances.erase(std::remove(instances.begin(), instances.end(), instance), instances.end());
    }

    if (instance->videoBrowser) {
        if (instance->source) {
            obs_source_remove_active_child(instance->source, instance->videoBrowser);
        }
        // Ask the page to stop before the reference is dropped.
        obs_data_t* settings = obs_data_create();
        obs_data_set_bool(settings, "shutdown", true);
        obs_source_update(instance->videoBrowser, settings);
        obs_data_release(settings);

        obs_source_release(instance->videoBrowser);
        instance->videoBrowser = nullptr;
    }

    if (instance->audioBrowser && instance->audioBrowser != instance->videoBrowser) {
        if (instance->source) {
            obs_source_remove_active_child(instance->source, instance->audioBrowser);
        }
        obs_data_t* settings = obs_data_create();
        obs_data_set_bool(settings, "shutdown", true);
        obs_source_update(instance->audioBrowser, settings);
        obs_data_release(settings);

        obs_source_release(instance->audioBrowser);
        instance->audioBrowser = nullptr;
    }

    blog(LOG_INFO, "VdoGuestSource: destroyed guest source video=%s audio=%s",
         instance->videoStreamId.c_str(), instance->audioStreamId.c_str());
    delete instance;
}

bool VdoGuestSourceManager::updateInstance(VdoGuestSourceInstance* instance, obs_data_t* settings) {
    if (!instance || !settings) {
        return false;
    }

    // Read new video and audio stream IDs from settings.
    const bool audioWasEnabled = instance->audioBrowser != nullptr;
    std::string newVideoStreamId;
    std::string newAudioStreamId;
    bool audioDisabled = false;

    const char* videoSid = obs_data_get_string(settings, "videoStreamId");
    if (videoSid && *videoSid && !isPlaceholderStreamId(videoSid, instance->source)) {
        newVideoStreamId = videoSid;
    }
    const char* audioSid = obs_data_get_string(settings, "audioStreamId");
    if (audioSid && *audioSid) {
        if (std::strcmp(audioSid, kAudioNone) == 0) {
            audioDisabled = true;
        } else if (!isPlaceholderStreamId(audioSid, instance->source)) {
            newAudioStreamId = audioSid;
        }
    }
    if (newVideoStreamId.empty()) {
        newVideoStreamId = instance->videoStreamId; // keep the current stream
    }
    // Drop an audio stream ID that is not a guest in the current room.
    if (!newAudioStreamId.empty() && newAudioStreamId != newVideoStreamId && roomState_ &&
        !roomState_->getGuest(newAudioStreamId).has_value()) {
        newAudioStreamId.clear();
    }
    if (audioDisabled) {
        newAudioStreamId.clear();
    } else if (newAudioStreamId.empty()) {
        newAudioStreamId = (audioWasEnabled && !instance->audioStreamId.empty())
                               ? instance->audioStreamId
                               : newVideoStreamId;
    }

    const bool audioNowEnabled = !newAudioStreamId.empty();

    // Nothing changed: keep the current browser pages.
    if (newVideoStreamId == instance->videoStreamId &&
        newAudioStreamId == instance->audioStreamId &&
        audioNowEnabled == audioWasEnabled) {
        obs_data_set_string(settings, "videoStreamId", instance->videoStreamId.c_str());
        obs_data_set_string(settings, "audioStreamId",
                            audioNowEnabled ? instance->audioStreamId.c_str() : kAudioNone);
        return true;
    }

    // Remove from the instance list while the browsers are replaced.
    {
        std::lock_guard<std::mutex> lock(mutex);
        instances.erase(std::remove(instances.begin(), instances.end(), instance), instances.end());
    }

    // Shutdown old browsers
    obs_source_t* oldVideoBrowser = instance->videoBrowser;
    obs_source_t* oldAudioBrowser = instance->audioBrowser;
    if (oldVideoBrowser) {
        if (instance->source) {
            obs_source_remove_active_child(instance->source, oldVideoBrowser);
        }
        obs_data_t* shutdownSettings = obs_data_create();
        obs_data_set_bool(shutdownSettings, "shutdown", true);
        obs_source_update(oldVideoBrowser, shutdownSettings);
        obs_data_release(shutdownSettings);
        obs_source_release(oldVideoBrowser);
        instance->videoBrowser = nullptr;
    }
    if (oldAudioBrowser && oldAudioBrowser != oldVideoBrowser) {
        if (instance->source) {
            obs_source_remove_active_child(instance->source, oldAudioBrowser);
        }
        obs_data_t* shutdownSettings = obs_data_create();
        obs_data_set_bool(shutdownSettings, "shutdown", true);
        obs_source_update(oldAudioBrowser, shutdownSettings);
        obs_data_release(shutdownSettings);
        obs_source_release(oldAudioBrowser);
        instance->audioBrowser = nullptr;
    } else {
        instance->audioBrowser = nullptr;
    }

    // Build new URLs
    std::string videoLabel = "Guest";
    std::string audioLabel = "Guest";
    std::string room;
    std::string password;
    int bitrateKbps = 4000;
    std::string codec = "h264";

    if (roomState_) {
        room = roomState_->getRoomName();
        password = roomState_->getPassword();
        auto videoGuestInfo = roomState_->getGuest(newVideoStreamId);
        if (videoGuestInfo.has_value() && !videoGuestInfo.value().label.empty()) {
            videoLabel = videoGuestInfo.value().label;
        }
        if (audioNowEnabled && newAudioStreamId != newVideoStreamId) {
            auto audioGuestInfo = roomState_->getGuest(newAudioStreamId);
            if (audioGuestInfo.has_value() && !audioGuestInfo.value().label.empty()) {
                audioLabel = audioGuestInfo.value().label;
            }
        } else {
            audioLabel = videoLabel;
        }
    }
    {
        // The text property overrides the guest label from the room state.
        const char* text = obs_data_get_string(settings, "label");
        if (text && *text) {
            videoLabel = text;
            if (newAudioStreamId == newVideoStreamId) {
                audioLabel = videoLabel;
            }
        }
        const char* c = obs_data_get_string(settings, "codec");
        if (c && *c) {
            codec = c;
        }
        long long b = obs_data_get_int(settings, "bitrate");
        if (b > 0) {
            bitrateKbps = static_cast<int>(b);
        }
    }

    // Store the resolved stream IDs so the saved source keeps them.
    obs_data_set_string(settings, "videoStreamId", newVideoStreamId.c_str());
    obs_data_set_string(settings, "audioStreamId",
                        audioNowEnabled ? newAudioStreamId.c_str() : kAudioNone);

    // No audio on the video page: the audio browser carries the sound.
    std::string videoUrl = buildSoloUrlForStream(newVideoStreamId, videoLabel, room, password,
                                                 bitrateKbps, codec, false);

    // Create video browser_source. Audio is routed to OBS and muted.
    const std::string videoBrowserName = "Guest Video Feed - " + videoLabel;
    obs_source_t* videoBrowser = createPrivateBrowserSource(videoBrowserName, videoUrl, true);
    if (!videoBrowser) {
        blog(LOG_WARNING, "VdoGuestSource: video browser_source not available for stream %s",
             newVideoStreamId.c_str());
        return false;
    }
    obs_source_set_muted(videoBrowser, true);

    // Create audio browser_source when audio is on.
    obs_source_t* audioBrowser = nullptr;
    if (audioNowEnabled) {
        std::string audioUrl = buildSoloUrlForStream(newAudioStreamId, audioLabel, room, password,
                                                     bitrateKbps, codec, true);
        const std::string audioBrowserName = "Guest Audio Feed - " + audioLabel;
        audioBrowser = createPrivateBrowserSource(audioBrowserName, audioUrl, true);
        if (!audioBrowser) {
            blog(LOG_WARNING, "VdoGuestSource: audio browser_source not available for stream %s",
                 newAudioStreamId.c_str());
            obs_source_release(videoBrowser);
            return false;
        }
    }

    // Update instance
    instance->videoStreamId = newVideoStreamId;
    instance->audioStreamId = audioNowEnabled ? newAudioStreamId : std::string();
    instance->videoBrowser = videoBrowser;
    instance->audioBrowser = audioBrowser;

    // Link the new browsers to this source and activate them if it is shown.
    if (instance->source) {
        obs_source_add_active_child(instance->source, videoBrowser);
        if (audioBrowser) {
            obs_source_add_active_child(instance->source, audioBrowser);
        }
    }

    {
        std::lock_guard<std::mutex> lock(mutex);
        instances.push_back(instance);
    }

    blog(LOG_INFO, "VdoGuestSource: updated guest source video=%s audio=%s",
         newVideoStreamId.c_str(),
         audioNowEnabled ? newAudioStreamId.c_str() : kAudioNone);

    return true;
}

void VdoGuestSourceManager::clearState() {
    std::lock_guard<std::mutex> lock(mutex);
    guests.clear();
    if (!instances.empty()) {
        blog(LOG_WARNING, "VdoGuestSource: %zu guest source instance(s) still live during clear",
             instances.size());
    }
}

VdoGuestSourceData VdoGuestSourceManager::getGuestData(const std::string& streamId) const {
    std::lock_guard<std::mutex> lock(mutex);
    auto it = guests.find(streamId);
    if (it != guests.end()) {
        return it->second;
    }
    return VdoGuestSourceData();
}

std::vector<VdoGuestSourceData> VdoGuestSourceManager::getAllGuestData() const {
    std::lock_guard<std::mutex> lock(mutex);
    std::vector<VdoGuestSourceData> result;
    result.reserve(guests.size());
    for (const auto& pair : guests) {
        result.push_back(pair.second);
    }
    return result;
}

void VdoGuestSourceManager::updateGuestData(const VdoGuestSourceData& data) {
    std::lock_guard<std::mutex> lock(mutex);
    auto it = guests.find(data.streamId);
    if (it == guests.end()) {
        // Unknown guest: do not add a row for a guest that never joined.
        return;
    }
    it->second.label = data.label;
    it->second.mute = data.mute;
    it->second.blind = data.blind;
    it->second.tally = data.tally;
    it->second.bitrate = data.bitrate;
    it->second.packetLoss = data.packetLoss;
    it->second.resolution = data.resolution;
}

void VdoGuestSourceManager::forEachInstance(
    const std::function<void(const std::string& streamId, obs_source_t* browser)>& visit) const {
    if (!visit) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto* instance : instances) {
        if (instance && instance->videoBrowser) {
            visit(instance->videoStreamId, instance->videoBrowser);
        }
    }
}

// ===== Local OBS audio control for one guest =====

namespace {

bool instanceMatchesStream(const VdoGuestSourceInstance* instance, const std::string& streamId) {
    if (!instance || !instance->source || streamId.empty()) {
        return false;
    }
    return instance->videoStreamId == streamId || instance->audioStreamId == streamId;
}

} // namespace

obs_source_t* VdoGuestSourceManager::getGuestSource(const std::string& streamId) const {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto* instance : instances) {
        if (instanceMatchesStream(instance, streamId)) {
            return instance->source;
        }
    }
    return nullptr;
}

VdoGuestSourceManager::GuestSourceAudioState VdoGuestSourceManager::getGuestSourceAudioState(
    const std::string& streamId) const {
    GuestSourceAudioState state;
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto* instance : instances) {
        if (!instanceMatchesStream(instance, streamId)) {
            continue;
        }
        obs_source_t* source = instance->source;
        state.found = true;
        state.volumePercent = obs_source_get_volume(source) * 100.0f;
        state.muted = obs_source_muted(source);
        state.monitorOnly =
            obs_source_get_monitoring_type(source) == OBS_MONITORING_TYPE_MONITOR_ONLY;
        break;
    }
    return state;
}

bool VdoGuestSourceManager::setGuestSourceVolumePercent(const std::string& streamId,
                                                                int volumePercent) {
    // Guard: clamp to OBS source volume limits (0..100 %).
    const int clampedPercent = std::max(0, std::min(volumePercent, 100));
    if (clampedPercent != volumePercent) {
        // Log out-of-range volume changes for debugging.
        fprintf(stderr, "[VdoGuestSourceManager] volume %d out of range, clamped to %d\n",
                volumePercent, clampedPercent);
    }
    const float clamped = clampedPercent / 100.0f;
    bool matched = false;
    std::lock_guard<std::mutex> lock(mutex);
    for (auto* instance : instances) {
        if (!instanceMatchesStream(instance, streamId)) {
            continue;
        }
        if (!instance->source) {
            continue;
        }
        obs_source_set_volume(instance->source, clamped);
        matched = true;
    }
    return matched;
}

bool VdoGuestSourceManager::setGuestSourceMuted(const std::string& streamId, bool muted) {
    bool matched = false;
    std::lock_guard<std::mutex> lock(mutex);
    for (auto* instance : instances) {
        if (!instanceMatchesStream(instance, streamId)) {
            continue;
        }
        obs_source_set_muted(instance->source, muted);
        matched = true;
    }
    return matched;
}

bool VdoGuestSourceManager::setGuestSourceMonitorOnly(const std::string& streamId,
                                                      bool monitorOnly) {
    bool matched = false;
    std::lock_guard<std::mutex> lock(mutex);
    for (auto* instance : instances) {
        if (!instanceMatchesStream(instance, streamId)) {
            continue;
        }
        obs_source_set_monitoring_type(
            instance->source,
            monitorOnly ? OBS_MONITORING_TYPE_MONITOR_ONLY : OBS_MONITORING_TYPE_NONE);
        matched = true;
    }
    return matched;
}

void VdoGuestSourceManager::clearOtherGuestMonitors(const std::string& keepStreamId) {
    std::lock_guard<std::mutex> lock(mutex);
    for (auto* instance : instances) {
        if (!instance || !instance->source || instanceMatchesStream(instance, keepStreamId)) {
            continue;
        }
        if (obs_source_get_monitoring_type(instance->source) == OBS_MONITORING_TYPE_MONITOR_ONLY) {
            obs_source_set_monitoring_type(instance->source, OBS_MONITORING_TYPE_NONE);
        }
    }
}

bool VdoGuestSourceManager::anyGuestSourceMonitorOnly() const {
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto* instance : instances) {
        if (!instance || !instance->source) {
            continue;
        }
        if (obs_source_get_monitoring_type(instance->source) == OBS_MONITORING_TYPE_MONITOR_ONLY) {
            return true;
        }
    }
    return false;
}

bool VdoGuestSourceManager::isGuestSourceInScene(const std::string& streamId,
                                                 obs_source_t* scene) const {
    if (!scene) {
        return false;
    }
    obs_scene_t* sceneData = obs_scene_from_source(scene);
    if (!sceneData) {
        return false;
    }
    bool found = false;
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto* instance : instances) {
        if (!instanceMatchesStream(instance, streamId)) {
            continue;
        }
        const char* name = obs_source_get_name(instance->source);
        if (name && obs_scene_find_source_recursive(sceneData, name)) {
            found = true;
            break;
        }
    }
    return found;
}

static const char* guestTypeGetName(void* type_data);
static void* guestSourceCreate(obs_data_t* settings, obs_source_t* source);
static void guestSourceDestroy(void* data);
static uint32_t guestSourceGetWidth(void* data);
static uint32_t guestSourceGetHeight(void* data);
static void guestSourceVideoRender(void* data, gs_effect_t* effect);
static bool guestSourceAudioRender(void* data, uint64_t* ts_out,
                                   struct obs_source_audio_mix* audio_output,
                                   uint32_t mixers, size_t channels, size_t sample_rate);
static void guestSourceEnumActiveSources(void* data, obs_source_enum_proc_t enum_callback, void* param);
static void guestSourceUpdate(void* data, obs_data_t* settings);
static void guestSourceGetDefaults2(void* type_data, obs_data_t* settings);
static obs_properties_t* guestSourceGetProperties2(void* data, void* type_data);

obs_properties_t* VdoGuestSourceManager::buildGuestProperties(const std::string& presetStreamId,
                                                              const std::string& presetLabel) {
    obs_properties_t* props = obs_properties_create();

    // Text property: the guest label used in the view URL.
    obs_properties_add_text(props, "label",
        guestText("VdoGuestSource.Text", "Name"),
        OBS_TEXT_DEFAULT);

    // Video stream selector
    obs_properties_add_list(props, "videoStreamId",
        guestText("VdoGuestSource.VideoStream", "Video Feed"),
        OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
    // Audio stream selector
    obs_properties_add_list(props, "audioStreamId",
        guestText("VdoGuestSource.AudioStream", "Audio Feed"),
        OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);

    // Collect detected guests: current room state first, then cached data.
    std::map<std::string, std::string> listed;
    if (roomState_) {
        const auto roomGuests = roomState_->getAllGuests();
        for (const auto& entry : roomGuests) {
            if (entry.first.empty() || entry.first.rfind("VdoGuestSource.", 0) == 0) {
                continue;
            }
            const std::string& lbl = entry.second.label;
            if (lbl.rfind("VdoGuestSource.", 0) == 0) {
                continue;
            }
            listed[entry.first] = lbl.empty() ? entry.first : lbl;
        }
    }
    std::vector<VdoGuestSourceData> cached;
    {
        std::lock_guard<std::mutex> lock(mutex);
        cached.reserve(guests.size());
        for (const auto& pair : guests) {
            cached.push_back(pair.second);
        }
    }
    for (const auto& guest : cached) {
        if (guest.streamId.empty() || guest.streamId.rfind("VdoGuestSource.", 0) == 0 ||
            listed.find(guest.streamId) != listed.end()) {
            continue;
        }
        listed[guest.streamId] = guest.label.empty() ? guest.streamId : guest.label;
    }
    if (!presetStreamId.empty() && presetStreamId.rfind("VdoGuestSource.", 0) != 0 &&
        listed.find(presetStreamId) == listed.end()) {
        listed[presetStreamId] = presetLabel.empty() ? presetStreamId : presetLabel;
    }

    for (const auto& pair : listed) {
        obs_property_list_add_string(obs_properties_get(props, "videoStreamId"),
            pair.second.c_str(), pair.first.c_str());
        obs_property_list_add_string(obs_properties_get(props, "audioStreamId"),
            pair.second.c_str(), pair.first.c_str());
    }
    // Add "None" option for audio
    obs_property_list_add_string(obs_properties_get(props, "audioStreamId"),
        guestText("VdoGuestSource.None", "None"), kAudioNone);

    // Codec and bitrate settings
    obs_properties_add_list(props, "codec",
        guestText("VdoGuestSource.Codec", "Codec"),
        OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
    obs_property_list_add_string(obs_properties_get(props, "codec"), "h264", "h264");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "vp8", "vp8");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "vp9", "vp9");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "av1", "av1");

    obs_properties_add_int(props, "bitrate",
        guestText("VdoGuestSource.Bitrate", "Bitrate (kbps)"),
        500, 20000, 250);

    return props;
}

void VdoGuestSourceManager::registerGuestSourceType(const std::string& streamId,
                                                    const std::string& label) {
    if (streamId.empty()) {
        return;
    }
    const std::string guestLabel = label.empty() ? streamId : label;

    std::lock_guard<std::mutex> lock(mutex);

    // A guest can drop and rejoin with a new stream ID. Reuse the type with
    // the same label and point it at the new stream.
    auto existing = guestTypesByLabel.find(guestLabel);
    if (existing != guestTypesByLabel.end()) {
        existing->second->streamId = streamId;
        if (guests.find(streamId) == guests.end()) {
            VdoGuestSourceData data;
            data.streamId = streamId;
            data.label = guestLabel;
            guests[streamId] = data;
        }
        return;
    }

    // Keep the entry for the process lifetime: libobs keeps the type_data
    // pointer in its source type table and has no unregister call.
    auto* entry = new VdoGuestSourceTypeEntry();
    entry->streamId = streamId;
    entry->label = guestLabel;
    entry->displayName = "vdo." + guestLabel + ".feed";
    entry->typeId = std::string("vdoninja_guest_") + vdoUrl::sanitizeRoomName(guestLabel);
    while (std::find(usedGuestTypeIds.begin(), usedGuestTypeIds.end(), entry->typeId) !=
           usedGuestTypeIds.end()) {
        entry->typeId += "_";
    }
    usedGuestTypeIds.push_back(entry->typeId);

    entry->info.id = entry->typeId.c_str();
    entry->info.type = OBS_SOURCE_TYPE_INPUT;
    entry->info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW |
                               OBS_SOURCE_DO_NOT_DUPLICATE;
    entry->info.get_name = guestTypeGetName;
    entry->info.create = guestSourceCreate;
    entry->info.destroy = guestSourceDestroy;
    entry->info.get_width = guestSourceGetWidth;
    entry->info.get_height = guestSourceGetHeight;
    entry->info.video_render = guestSourceVideoRender;
    entry->info.audio_render = guestSourceAudioRender;
    entry->info.enum_active_sources = guestSourceEnumActiveSources;
    entry->info.get_properties2 = guestSourceGetProperties2;
    entry->info.get_defaults2 = guestSourceGetDefaults2;
    entry->info.update = guestSourceUpdate;
    entry->info.type_data = entry;

    guestTypesByLabel[guestLabel] = entry;

    if (guests.find(streamId) == guests.end()) {
        VdoGuestSourceData data;
        data.streamId = streamId;
        data.label = guestLabel;
        guests[streamId] = data;
    }

    obs_register_source(&entry->info);
    blog(LOG_INFO, "VdoGuestSource: registered source type '%s' for guest %s (%s)",
         entry->typeId.c_str(), guestLabel.c_str(), streamId.c_str());
}

void VdoGuestSourceManager::removeGuestSourceData(const std::string& streamId) {
    std::lock_guard<std::mutex> lock(mutex);
    guests.erase(streamId);
}

// ---- OBS source callbacks (generic and per-guest types) ----

extern struct obs_source_info vdoninja_guest_source_info;

static const char* guestSourceGetName(void* unused) {
    UNUSED_PARAMETER(unused);
    return guestText("VdoGuestSource.Name", "vdo.guest.feed");
}

static const char* guestTypeGetName(void* type_data) {
    auto* entry = static_cast<VdoGuestSourceTypeEntry*>(type_data);
    if (!entry) {
        return guestText("VdoGuestSource.Name", "Guest Video Feed");
    }
    return entry->displayName.c_str();
}

static void* guestSourceCreate(obs_data_t* settings, obs_source_t* source) {
    return vdo_guest_source_manager.createInstance(settings, source);
}

static void guestSourceDestroy(void* data) {
    vdo_guest_source_manager.destroyInstance(static_cast<VdoGuestSourceInstance*>(data));
}

static uint32_t guestSourceGetWidth(void* data) {
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->videoBrowser) {
        return 0;
    }
    return obs_source_get_width(instance->videoBrowser);
}

static uint32_t guestSourceGetHeight(void* data) {
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->videoBrowser) {
        return 0;
    }
    return obs_source_get_height(instance->videoBrowser);
}

static void guestSourceVideoRender(void* data, gs_effect_t* effect) {
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->videoBrowser) {
        return;
    }
    obs_source_video_render(instance->videoBrowser);
    UNUSED_PARAMETER(effect);
}

static bool guestSourceAudioRender(void* data, uint64_t* ts_out,
                                   struct obs_source_audio_mix* audio_output,
                                   uint32_t mixers, size_t channels, size_t sample_rate) {
    UNUSED_PARAMETER(sample_rate);
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->audioBrowser || !ts_out || !audio_output) {
        return false;
    }
    obs_source_t* child = instance->audioBrowser;
    if (obs_source_audio_pending(child)) {
        return false;
    }
    uint64_t childTs = obs_source_get_audio_timestamp(child);
    if (!childTs) {
        return false;
    }
    struct obs_source_audio_mix childAudio;
    obs_source_get_audio_mix(child, &childAudio);
    for (size_t mix = 0; mix < MAX_AUDIO_MIXES; mix++) {
        if ((mixers & (1u << mix)) == 0) {
            continue;
        }
        for (size_t ch = 0; ch < channels && ch < MAX_AUDIO_CHANNELS; ch++) {
            float* out = audio_output->output[mix].data[ch];
            float* in = childAudio.output[mix].data[ch];
            if (out && in) {
                memcpy(out, in, AUDIO_OUTPUT_FRAMES * sizeof(float));
            }
        }
    }
    *ts_out = childTs;
    return true;
}

static void guestSourceEnumActiveSources(void* data, obs_source_enum_proc_t enum_callback,
                                         void* param) {
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !enum_callback) {
        return;
    }
    if (instance->videoBrowser) {
        enum_callback(instance->source, instance->videoBrowser, param);
    }
    if (instance->audioBrowser && instance->audioBrowser != instance->videoBrowser) {
        enum_callback(instance->source, instance->audioBrowser, param);
    }
}

static void guestSourceUpdate(void* data, obs_data_t* settings) {
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (instance) {
        vdo_guest_source_manager.updateInstance(instance, settings);
    }
}

static void guestSourceGetDefaults2(void* type_data, obs_data_t* settings) {
    if (!settings) {
        return;
    }
    obs_data_set_string(settings, "codec", "h264");
    obs_data_set_int(settings, "bitrate", 4000);

    auto* entry = static_cast<VdoGuestSourceTypeEntry*>(type_data);
    if (entry) {
        obs_data_set_string(settings, "videoStreamId", entry->streamId.c_str());
        obs_data_set_string(settings, "audioStreamId", entry->streamId.c_str());
        obs_data_set_string(settings, "label", entry->label.c_str());
    }
}

static obs_properties_t* guestSourceGetProperties2(void* data, void* type_data) {
    UNUSED_PARAMETER(data);
    auto* entry = static_cast<VdoGuestSourceTypeEntry*>(type_data);
    if (!entry) {
        return vdo_guest_source_manager.buildGuestProperties();
    }
    return vdo_guest_source_manager.buildGuestProperties(entry->streamId, entry->label);
}

static void fillGuestSourceInfo() {
    vdoninja_guest_source_info.id = "vdoninja_guest_source";
    vdoninja_guest_source_info.type = OBS_SOURCE_TYPE_INPUT;
    vdoninja_guest_source_info.output_flags =
        OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW |
        OBS_SOURCE_DO_NOT_DUPLICATE;
    vdoninja_guest_source_info.get_name = guestSourceGetName;
    vdoninja_guest_source_info.create = guestSourceCreate;
    vdoninja_guest_source_info.destroy = guestSourceDestroy;
    vdoninja_guest_source_info.get_width = guestSourceGetWidth;
    vdoninja_guest_source_info.get_height = guestSourceGetHeight;
    vdoninja_guest_source_info.video_render = guestSourceVideoRender;
    vdoninja_guest_source_info.audio_render = guestSourceAudioRender;
    vdoninja_guest_source_info.enum_active_sources = guestSourceEnumActiveSources;
    vdoninja_guest_source_info.get_properties2 = guestSourceGetProperties2;
    vdoninja_guest_source_info.get_defaults2 = guestSourceGetDefaults2;
    vdoninja_guest_source_info.update = guestSourceUpdate;
}

// Callback order: createInstance() uses the helper functions defined above.

extern "C" void vdoninja_guest_source_init(RoomStateManager* roomState, VdoBridge* vdoBridge) {
    vdo_guest_source_manager.init(roomState, vdoBridge);
    fillGuestSourceInfo();
    obs_register_source(&vdoninja_guest_source_info);
}

struct obs_source_info vdoninja_guest_source_info;
