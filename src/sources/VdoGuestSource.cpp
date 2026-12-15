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
#include <new>

// Single global manager instance (no static singleton).
VdoGuestSourceManager vdo_guest_source_manager;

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
                                          const std::string& codec) {
    QSettings appSettings("VDO.Ninja", "Studio");
    QString serverUrl = appSettings.value("serverUrl", "https://vdo.ninja").toString();
    return vdoUrl::buildSoloViewUrl(serverUrl.toStdString(), streamId, label, room, password,
                                    bitrateKbps, codec);
}

static obs_source_t* createPrivateBrowserSource(const std::string& name,
                                                 const std::string& url,
                                                 bool rerouteAudio) {
    obs_data_t* props = obs_data_create();
    obs_data_set_string(props, "url", url.c_str());
    obs_data_set_bool(props, "reroute_audio", rerouteAudio);
    obs_data_set_int(props, "width", 1920);
    obs_data_set_int(props, "height", 1080);
    obs_source_t* browser = obs_source_create_private("browser_source", name.c_str(), props);
    obs_data_release(props);
    return browser;
}

VdoGuestSourceInstance* VdoGuestSourceManager::createInstance(obs_data_t* settings, obs_source_t* source) {
    // Read video and audio stream IDs from settings.
    // Fallback: if only videoStreamId is set, use it for both (backward compat).
    std::string videoStreamId;
    std::string audioStreamId;

    if (settings) {
        const char* videoSid = obs_data_get_string(settings, "videoStreamId");
        if (videoSid && *videoSid) {
            videoStreamId = videoSid;
        }
        const char* audioSid = obs_data_get_string(settings, "audioStreamId");
        if (audioSid && *audioSid) {
            audioStreamId = audioSid;
        }
    }
    // Backward compat: if no videoStreamId but legacy "streamId" exists, use it for both.
    if (videoStreamId.empty() && settings) {
        const char* legacySid = obs_data_get_string(settings, "streamId");
        if (legacySid && *legacySid) {
            videoStreamId = legacySid;
        }
    }
    if (videoStreamId.empty() && source) {
        videoStreamId = obs_source_get_name(source);
    }
    if (videoStreamId.empty()) {
        blog(LOG_WARNING, "VdoGuestSource: create called without videoStreamId");
        return nullptr;
    }
    // If audioStreamId is empty, default to videoStreamId (same guest for both).
    if (audioStreamId.empty()) {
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
        if (audioStreamId != videoStreamId) {
            auto audioGuestInfo = roomState_->getGuest(audioStreamId);
            if (audioGuestInfo.has_value() && !audioGuestInfo.value().label.empty()) {
                audioLabel = audioGuestInfo.value().label;
            }
        } else {
            audioLabel = videoLabel;
        }
    }
    if (settings) {
        const char* c = obs_data_get_string(settings, "codec");
        if (c && *c) {
            codec = c;
        }
        long long b = obs_data_get_int(settings, "bitrate");
        if (b > 0) {
            bitrateKbps = static_cast<int>(b);
        }
    }

    // Build URLs for video and audio sources.
    std::string videoUrl = buildSoloUrlForStream(videoStreamId, videoLabel, room, password, bitrateKbps, codec);
    std::string audioUrl = buildSoloUrlForStream(audioStreamId, audioLabel, room, password, bitrateKbps, codec);

    // Create video browser_source.
    const std::string videoBrowserName = "vdo_guest_video_" + videoStreamId;
    obs_source_t* videoBrowser = createPrivateBrowserSource(videoBrowserName, videoUrl, false);
    if (!videoBrowser) {
        blog(LOG_WARNING, "VdoGuestSource: video browser_source not available for stream %s",
             videoStreamId.c_str());
        return nullptr;
    }

    // Create audio browser_source (always separate, even if same guest).
    // This avoids reference counting issues and gives independent control.
    const std::string audioBrowserName = "vdo_guest_audio_" + audioStreamId;
    obs_source_t* audioBrowser = createPrivateBrowserSource(audioBrowserName, audioUrl, true);
    if (!audioBrowser) {
        blog(LOG_WARNING, "VdoGuestSource: audio browser_source not available for stream %s",
             audioStreamId.c_str());
        obs_source_release(videoBrowser);
        return nullptr;
    }

    // Allocate instance.
    VdoGuestSourceInstance* instance = new (std::nothrow) VdoGuestSourceInstance();
    if (!instance) {
        obs_source_release(videoBrowser);
        if (audioBrowser != videoBrowser) {
            obs_source_release(audioBrowser);
        }
        blog(LOG_ERROR, "VdoGuestSource: out of memory for guest %s", videoStreamId.c_str());
        return nullptr;
    }
    instance->videoStreamId = videoStreamId;
    instance->audioStreamId = audioStreamId;
    instance->videoBrowser = videoBrowser;
    instance->audioBrowser = audioBrowser;

    {
        std::lock_guard<std::mutex> lock(mutex);
        // Keep state that the polls already stored for this guest.
        if (guests.find(videoStreamId) == guests.end()) {
            VdoGuestSourceData data;
            data.streamId = videoStreamId;
            data.label = videoLabel;
            guests[videoStreamId] = data;
        }
        if (audioStreamId != videoStreamId && guests.find(audioStreamId) == guests.end()) {
            VdoGuestSourceData data;
            data.streamId = audioStreamId;
            data.label = audioLabel;
            guests[audioStreamId] = data;
        }
        instances.push_back(instance);
    }

    blog(LOG_INFO, "VdoGuestSource: created guest source video=%s audio=%s",
         videoStreamId.c_str(), audioStreamId.c_str());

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
        // Ask the page to stop before the reference is dropped.
        obs_data_t* settings = obs_data_create();
        obs_data_set_bool(settings, "shutdown", true);
        obs_source_update(instance->videoBrowser, settings);
        obs_data_release(settings);

        obs_source_release(instance->videoBrowser);
        instance->videoBrowser = nullptr;
    }

    if (instance->audioBrowser && instance->audioBrowser != instance->videoBrowser) {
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
    std::string newVideoStreamId;
    std::string newAudioStreamId;

    const char* videoSid = obs_data_get_string(settings, "videoStreamId");
    if (videoSid && *videoSid) {
        newVideoStreamId = videoSid;
    }
    const char* audioSid = obs_data_get_string(settings, "audioStreamId");
    if (audioSid && *audioSid) {
        newAudioStreamId = audioSid;
    }

    // Check if anything actually changed
    if (newVideoStreamId == instance->videoStreamId && newAudioStreamId == instance->audioStreamId) {
        // No change to stream IDs - check if codec/bitrate changed
        const char* codec = obs_data_get_string(settings, "codec");
        long long bitrate = obs_data_get_int(settings, "bitrate");
        // For now, we only recreate when stream IDs change.
        // Codec/bitrate changes would require URL rebuild, so we fall through to recreate.
        return true; // Indicate recreate needed
    }

    // Destroy old browsers and create new ones
    // First remove from instances list temporarily
    {
        std::lock_guard<std::mutex> lock(mutex);
        instances.erase(std::remove(instances.begin(), instances.end(), instance), instances.end());
    }

    // Shutdown old browsers
    if (instance->videoBrowser) {
        obs_data_t* shutdownSettings = obs_data_create();
        obs_data_set_bool(shutdownSettings, "shutdown", true);
        obs_source_update(instance->videoBrowser, shutdownSettings);
        obs_data_release(shutdownSettings);
        obs_source_release(instance->videoBrowser);
        instance->videoBrowser = nullptr;
    }

    if (instance->audioBrowser && instance->audioBrowser != instance->videoBrowser) {
        obs_data_t* shutdownSettings = obs_data_create();
        obs_data_set_bool(shutdownSettings, "shutdown", true);
        obs_source_update(instance->audioBrowser, shutdownSettings);
        obs_data_release(shutdownSettings);
        obs_source_release(instance->audioBrowser);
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
        if (newAudioStreamId != newVideoStreamId && !newAudioStreamId.empty()) {
            auto audioGuestInfo = roomState_->getGuest(newAudioStreamId);
            if (audioGuestInfo.has_value() && !audioGuestInfo.value().label.empty()) {
                audioLabel = audioGuestInfo.value().label;
            }
        } else {
            audioLabel = videoLabel;
        }
    }
    if (settings) {
        const char* c = obs_data_get_string(settings, "codec");
        if (c && *c) {
            codec = c;
        }
        long long b = obs_data_get_int(settings, "bitrate");
        if (b > 0) {
            bitrateKbps = static_cast<int>(b);
        }
    }

    // Build URLs for video and audio sources
    QSettings appSettings("VDO.Ninja", "Studio");
    QString serverUrl = appSettings.value("serverUrl", "https://vdo.ninja").toString();

    std::string videoUrl = vdoUrl::buildSoloViewUrl(serverUrl.toStdString(), newVideoStreamId, videoLabel, room, password,
                                                    bitrateKbps, codec);
    std::string audioUrl = vdoUrl::buildSoloViewUrl(serverUrl.toStdString(), newAudioStreamId, audioLabel, room, password,
                                                    bitrateKbps, codec);

    // Create video browser_source
    const std::string videoBrowserName = "vdo_guest_video_" + newVideoStreamId;
    obs_source_t* videoBrowser = createPrivateBrowserSource(videoBrowserName, videoUrl, false);
    if (!videoBrowser) {
        blog(LOG_WARNING, "VdoGuestSource: video browser_source not available for stream %s",
             newVideoStreamId.c_str());
        return false;
    }

    // Create audio browser_source (always separate, even if same guest)
    const std::string audioBrowserName = "vdo_guest_audio_" + newAudioStreamId;
    obs_source_t* audioBrowser = createPrivateBrowserSource(audioBrowserName, audioUrl, true);
    if (!audioBrowser) {
        blog(LOG_WARNING, "VdoGuestSource: audio browser_source not available for stream %s",
             newAudioStreamId.c_str());
        obs_source_release(videoBrowser);
        return false;
    }

    // Update instance
    instance->videoStreamId = newVideoStreamId;
    instance->audioStreamId = newAudioStreamId;
    instance->videoBrowser = videoBrowser;
    instance->audioBrowser = audioBrowser;

    {
        std::lock_guard<std::mutex> lock(mutex);
        // Keep state that the polls already stored for this guest
        if (guests.find(newVideoStreamId) == guests.end()) {
            VdoGuestSourceData data;
            data.streamId = newVideoStreamId;
            data.label = videoLabel;
            guests[newVideoStreamId] = data;
        }
        if (newAudioStreamId != newVideoStreamId && !newAudioStreamId.empty() && guests.find(newAudioStreamId) == guests.end()) {
            VdoGuestSourceData data;
            data.streamId = newAudioStreamId;
            data.label = audioLabel;
            guests[newAudioStreamId] = data;
        }
        instances.push_back(instance);
    }

    blog(LOG_INFO, "VdoGuestSource: updated guest source video=%s audio=%s",
         newVideoStreamId.c_str(), newAudioStreamId.c_str());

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
