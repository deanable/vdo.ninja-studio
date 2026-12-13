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

#include "sources/VdoGuestSource.hpp"
#include "core/RoomStateManager.hpp"
#include "core/VdoBridge.hpp"

VdoGuestSourceManager& VdoGuestSourceManager::getInstance() {
    static VdoGuestSourceManager instance;
    return instance;
}

VdoGuestSourceManager::VdoGuestSourceManager() {
}

VdoGuestSourceManager::~VdoGuestSourceManager() {
    // Clean up all private browser_sources
    std::lock_guard<std::mutex> lock(mutex);
    for (auto& pair : guests) {
        if (pair.second.privateSource) {
            obs_source_release(pair.second.privateSource);
            pair.second.privateSource = nullptr;
        }
    }
    guests.clear();
}

void VdoGuestSourceManager::createGuestSource(obs_data_t* settings, obs_source_t* source) {
    UNUSED_PARAMETER(settings);
    UNUSED_PARAMETER(source);

    // Get the stream ID from the guest source properties
    // In Phase 3, this comes from the guest dropdown selection
    std::string streamId = "";  // Will be set from property
    std::string label = obs_module_text("VdoGuestSource.Name");

    // Create private browser_source for this guest
    // Uses obs-browser's internal browser_source with reroute_audio
    obs_source_t* privateSource = obs_get_source_by_name("browser_source");
    if (privateSource) {
        // Create a copy/instance for this guest
        obs_data_t* props = obs_source_get_settings(privateSource);
        // Set solo-view URL: ?view=<streamId>&room=<room>&password=<pass>&solo&cleanoutput&bitrate=<bitrate>&codec=h264
        std::string soloUrl = "?view=" + streamId + "&cleanoutput&bitrate=128&codec=h264";
        obs_data_set_string(props, "solo_url", soloUrl.c_str());
        obs_data_set_bool(props, "reroute_audio", true);

        privateSource = obs_source_create("browser_source", "vdoninja_guest_", props, nullptr);
        obs_data_release(props);

        if (privateSource) {
            // TODO: obs_source_add_update_listener doesn't exist in OBS API
            // Handle source updates via other mechanism
        }
    }

    // Register in our manager
    std::lock_guard<std::mutex> lock(mutex);
    VdoGuestSourceData data;
    data.streamId = streamId;
    data.label = label;
    data.mute = false;
    data.blind = false;
    data.tally = 0;
    data.bitrate = 128;
    data.packetLoss = 0.0f;
    data.resolution = "1280x720";
    data.hasPrivateSource = (privateSource != nullptr);
    data.privateSource = privateSource;

    guests[streamId] = data;
}

void VdoGuestSourceManager::destroyGuestSource(obs_source_t* source) {
    std::lock_guard<std::mutex> lock(mutex);
    // Find and remove this guest
    for (auto it = guests.begin(); it != guests.end(); ++it) {
        if (it->second.privateSource == source) {
            if (it->second.privateSource) {
                obs_source_release(it->second.privateSource);
                it->second.privateSource = nullptr;
            }
            guests.erase(it);
            break;
        }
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
    for (const auto& pair : guests) {
        result.push_back(pair.second);
    }
    return result;
}

void VdoGuestSourceManager::updateGuestData(const VdoGuestSourceData& data) {
    std::lock_guard<std::mutex> lock(mutex);
    guests[data.streamId] = data;
}

obs_source_t* VdoGuestSourceManager::getPrivateSource(const std::string& streamId) {
    std::lock_guard<std::mutex> lock(mutex);
    auto it = guests.find(streamId);
    if (it != guests.end()) {
        return it->second.privateSource;
    }
    return nullptr;
}