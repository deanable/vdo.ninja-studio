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

VdoGuestSourceInstance* VdoGuestSourceManager::createInstance(obs_data_t* settings, obs_source_t* source) {
    // streamId from settings, or from the source name.
    std::string streamId;
    if (settings) {
        const char* sid = obs_data_get_string(settings, "streamId");
        if (sid && *sid) {
            streamId = sid;
        }
    }
    if (streamId.empty() && source) {
        streamId = obs_source_get_name(source);
    }
    if (streamId.empty()) {
        blog(LOG_WARNING, "VdoGuestSource: create called without streamId");
        return nullptr;
    }

    // Resolve label, host, room, password, bitrate and codec.
    std::string label = "Guest";
    std::string room;
    std::string password;
    int bitrateKbps = 4000;
    std::string codec = "h264";

    if (roomState_) {
        room = roomState_->getRoomName();
        password = roomState_->getPassword();
        auto guestInfo = roomState_->getGuest(streamId);
        if (guestInfo.has_value() && !guestInfo.value().label.empty()) {
            label = guestInfo.value().label;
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

    // Build the solo view URL for this stream using the shared builder.
    // Host comes from the user's server selection (same key DirectorDock writes).
    QSettings appSettings("VDO.Ninja", "Studio");
    QString serverUrl = appSettings.value("serverUrl", "https://vdo.ninja").toString();
    std::string soloUrl = vdoUrl::buildSoloViewUrl(serverUrl.toStdString(), streamId, label, room, password,
                                                  bitrateKbps, codec);

    // Create the private browser_source that shows the guest view.
    obs_data_t* props = obs_data_create();
    obs_data_set_string(props, "url", soloUrl.c_str());
    obs_data_set_bool(props, "reroute_audio", true);
    obs_data_set_int(props, "width", 1920);
    obs_data_set_int(props, "height", 1080);
    const std::string browserName = "vdo_guest_" + streamId;
    obs_source_t* browser = obs_source_create_private("browser_source", browserName.c_str(), props);
    obs_data_release(props);

    if (!browser) {
        blog(LOG_WARNING, "VdoGuestSource: browser_source not available; guest %s shows no picture",
             streamId.c_str());
        return nullptr;
    }

    // obs_source_create_private returns one reference owned by the caller.
    // VdoGuestSourceInstance owns it and destroyInstance() releases it.
    VdoGuestSourceInstance* instance = new (std::nothrow) VdoGuestSourceInstance();
    if (!instance) {
        obs_source_release(browser);
        blog(LOG_ERROR, "VdoGuestSource: out of memory for guest %s", streamId.c_str());
        return nullptr;
    }
    instance->streamId = streamId;
    instance->browser = browser;

    {
        std::lock_guard<std::mutex> lock(mutex);
        // Keep state that the polls already stored for this guest.
        if (guests.find(streamId) == guests.end()) {
            VdoGuestSourceData data;
            data.streamId = streamId;
            data.label = label;
            guests[streamId] = data;
        }
        instances.push_back(instance);
    }

    blog(LOG_INFO, "VdoGuestSource: created guest source for stream %s, browser=%p",
         streamId.c_str(), (void*)browser);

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

    if (instance->browser) {
        // Ask the page to stop before the reference is dropped.
        obs_data_t* settings = obs_data_create();
        obs_data_set_bool(settings, "shutdown", true);
        obs_source_update(instance->browser, settings);
        obs_data_release(settings);

        obs_source_release(instance->browser);
        instance->browser = nullptr;
    }

    blog(LOG_INFO, "VdoGuestSource: destroyed guest source for %s", instance->streamId.c_str());
    delete instance;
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
        if (instance) {
            visit(instance->streamId, instance->browser);
        }
    }
}
