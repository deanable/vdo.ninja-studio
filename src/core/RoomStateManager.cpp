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

#include "core/RoomStateManager.hpp"
#include <obs-frontend-api.h>
#include <util/dstr.h>
#include <shared_mutex>

namespace {

constexpr size_t MAX_GUESTS = 20;
constexpr size_t MAX_ROOM_NAME_LEN = 256;

} // namespace

RoomStateManager::RoomStateManager()
    : roomName_(""), password_("") {
    // Constructor - save callback registered via registerSaveCallback() from plugin-main.cpp
}

RoomStateManager::~RoomStateManager() {
    unregisterSaveCallback();
}

// ===== Thread-safe accessors =====

std::optional<GuestInfo> RoomStateManager::getGuest(const std::string& streamId) const {
    std::shared_lock lock(mutex_);
    auto it = guests_.find(streamId);
    if (it != guests_.end()) {
        return it->second;
    }
    return std::nullopt;
}

RoomStateManager::GuestMap RoomStateManager::getAllGuests() const {
    std::shared_lock lock(mutex_);
    return guests_;
}

bool RoomStateManager::hasGuest(const std::string& streamId) const {
    std::shared_lock lock(mutex_);
    return guests_.find(streamId) != guests_.end();
}

// ===== Mutation methods =====

void RoomStateManager::onGuestJoined(const std::string& streamId, const std::string& label) {
    GuestInfo info;
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        // Enforce max guests (T-02-03 mitigation)
        if (guests_.size() >= MAX_GUESTS) {
            blog(LOG_WARNING, "[RoomStateManager] Max guests (%zu) reached, rejecting %s",
                 MAX_GUESTS, streamId.c_str());
            return;
        }

        auto [it, inserted] = guests_.emplace(streamId, GuestInfo());
        if (inserted) {
            it->second.streamId = streamId;
            it->second.label = label;
            it->second.isConnected = true;
            info = it->second;
            shouldNotify = true;
            blog(LOG_DEBUG, "[RoomStateManager] Guest joined: %s (%s)", streamId.c_str(), label.c_str());
        }
    }

    if (shouldNotify) {
        invokeGuestJoined(streamId, label);
        invokeGuestStateChanged(streamId, info);
    }
}

void RoomStateManager::onGuestLeft(const std::string& streamId) {
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end()) {
            guests_.erase(it);
            shouldNotify = true;
            blog(LOG_DEBUG, "[RoomStateManager] Guest left: %s", streamId.c_str());
        }
    }

    if (shouldNotify) {
        invokeGuestLeft(streamId);
    }
}

void RoomStateManager::onGuestMuteChanged(const std::string& streamId, bool muted) {
    GuestInfo info;
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end()) {
            it->second.isMuted = muted;
            info = it->second;
            shouldNotify = true;
            blog(LOG_DEBUG, "[RoomStateManager] Guest mute changed: %s = %d", streamId.c_str(), muted);
        }
    }

    if (shouldNotify) {
        invokeGuestStateChanged(streamId, info);
    }
}

void RoomStateManager::onGuestVideoMuteChanged(const std::string& streamId, bool blinded) {
    GuestInfo info;
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end()) {
            it->second.isBlinded = blinded;
            info = it->second;
            shouldNotify = true;
            blog(LOG_DEBUG, "[RoomStateManager] Guest blind changed: %s = %d", streamId.c_str(), blinded);
        }
    }

    if (shouldNotify) {
        invokeGuestStateChanged(streamId, info);
    }
}

void RoomStateManager::onGuestStatsUpdated(const std::string& streamId, int bitrateKbps,
                                            float packetLossPct, const std::string& resolution) {
    GuestInfo info;
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end()) {
            // Bounds check numeric fields (T-02-01 mitigation)
            it->second.bitrateKbps = std::max(0, std::min(bitrateKbps, 50000)); // Cap at 50 Mbps
            it->second.packetLossPct = std::max(0.0f, std::min(packetLossPct, 100.0f));
            it->second.resolution = resolution;
            info = it->second;
            shouldNotify = true;
            blog(LOG_DEBUG, "[RoomStateManager] Guest stats updated: %s bitrate=%dkbps loss=%.1f%% res=%s",
                 streamId.c_str(), it->second.bitrateKbps, it->second.packetLossPct, resolution.c_str());
        }
    }

    if (shouldNotify) {
        invokeGuestStateChanged(streamId, info);
    }
}

void RoomStateManager::onGuestProgramStateChanged(const std::string& streamId, bool inProgram) {
    GuestInfo info;
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end()) {
            it->second.isInProgram = inProgram;
            info = it->second;
            shouldNotify = true;
            blog(LOG_DEBUG, "[RoomStateManager] Guest program state changed: %s = %d", streamId.c_str(), inProgram);
        }
    }

    if (shouldNotify) {
        invokeGuestStateChanged(streamId, info);
    }
}

void RoomStateManager::onGuestSlotChanged(const std::string& streamId, int slot) {
    GuestInfo info;
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end() && it->second.slot != slot) {
            it->second.slot = slot;
            info = it->second;
            shouldNotify = true;
        }
    }

    if (shouldNotify) {
        invokeGuestStateChanged(streamId, info);
    }
}

void RoomStateManager::onGuestFeaturedChanged(const std::string& streamId, bool featured) {
    GuestInfo info;
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end() && it->second.isFeatured != featured) {
            it->second.isFeatured = featured;
            info = it->second;
            shouldNotify = true;
        }
    }

    if (shouldNotify) {
        invokeGuestStateChanged(streamId, info);
    }
}

void RoomStateManager::onGuestHiddenChanged(const std::string& streamId, bool hidden) {
    GuestInfo info;
    bool shouldNotify = false;

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end() && it->second.isHidden != hidden) {
            it->second.isHidden = hidden;
            info = it->second;
            shouldNotify = true;
        }
    }

    if (shouldNotify) {
        invokeGuestStateChanged(streamId, info);
    }
}

void RoomStateManager::onGuestLabelChanged(const std::string& streamId, const std::string& label) {
    GuestInfo info;
    bool shouldNotify = false;
    std::string safe = label;
    if (safe.size() > 100) {
        safe.resize(100);
    }

    {
        std::unique_lock lock(mutex_);
        auto it = guests_.find(streamId);
        if (it != guests_.end() && !safe.empty() && it->second.label != safe) {
            it->second.label = safe;
            info = it->second;
            shouldNotify = true;
        }
    }

    if (shouldNotify) {
        invokeGuestStateChanged(streamId, info);
    }
}

// ===== Room settings persistence =====

void RoomStateManager::setRoomName(const std::string& name) {
    {
        std::unique_lock lock(mutex_);
        // Validate length (T-02-01 mitigation)
        roomName_ = name.substr(0, MAX_ROOM_NAME_LEN);
        blog(LOG_DEBUG, "[RoomStateManager] Room name set: %s", roomName_.c_str());
    }
    // No callback for room name changes - only persisted
}

void RoomStateManager::setPassword(const std::string& password) {
    {
        std::unique_lock lock(mutex_);
        // Validate length (T-02-01 mitigation)
        password_ = password.substr(0, MAX_ROOM_NAME_LEN);
        blog(LOG_DEBUG, "[RoomStateManager] Room password set (length=%zu)", password_.length());
    }
    // No callback for password changes - only persisted
}

std::string RoomStateManager::getRoomName() const {
    std::shared_lock lock(mutex_);
    return roomName_;
}

std::string RoomStateManager::getPassword() const {
    std::shared_lock lock(mutex_);
    return password_;
}

// ===== OBS Frontend save callback registration =====

void RoomStateManager::registerSaveCallback() {
    obs_frontend_add_save_callback(&RoomStateManager::saveCallback, this);
    blog(LOG_DEBUG, "[RoomStateManager] save callback registered");
}

void RoomStateManager::unregisterSaveCallback() {
    obs_frontend_remove_save_callback(&RoomStateManager::saveCallback, this);
    blog(LOG_DEBUG, "[RoomStateManager] save callback unregistered");
}

// ===== OBS Frontend save callback implementation =====

void RoomStateManager::saveCallback(obs_data_t* save_data, bool saving, void* private_data) {
    auto* self = static_cast<RoomStateManager*>(private_data);
    if (!self) {
        blog(LOG_ERROR, "[RoomStateManager::saveCallback] null private_data");
        return;
    }

    if (saving) {
        // Saving: use shared_lock (read-only access to room settings)
        std::shared_lock lock(self->mutex_);
        self->doSave(save_data);
        blog(LOG_DEBUG, "[RoomStateManager] saved room state");
    } else {
        // Loading: use unique_lock (write access to restore settings)
        std::unique_lock lock(self->mutex_);
        self->doLoad(save_data);
        blog(LOG_DEBUG, "[RoomStateManager] loaded room state");
    }
}

void RoomStateManager::doSave(obs_data_t* save_data) const {
    // Create room data object
    obs_data_t* roomData = obs_data_create();
    if (!roomData) {
        blog(LOG_ERROR, "[RoomStateManager::doSave] failed to create roomData");
        return;
    }

    // Validate and set room name (reject empty on save - T-02-01 mitigation)
    if (!roomName_.empty()) {
        obs_data_set_string(roomData, "room_name", roomName_.c_str());
    } else {
        // Don't persist empty room name - will use default on load
        blog(LOG_DEBUG, "[RoomStateManager::doSave] room_name empty, not persisting");
    }

    // Persist password (may be empty - that's valid for no-password rooms)
    if (!password_.empty()) {
        obs_data_set_string(roomData, "room_password", password_.c_str());
    }

    // Set as vdoninja_room object on save_data
    obs_data_set_obj(save_data, "vdoninja_room", roomData);
    obs_data_release(roomData);
}

void RoomStateManager::doLoad(obs_data_t* save_data) {
    // Get vdoninja_room object from save_data
    obs_data_t* roomData = obs_data_get_obj(save_data, "vdoninja_room");
    if (!roomData) {
        blog(LOG_DEBUG, "[RoomStateManager::doLoad] no vdoninja_room data found");
        return;
    }

    // Restore room name (validate length - T-02-01 mitigation)
    const char* roomName = obs_data_get_string(roomData, "room_name");
    if (roomName && roomName[0] != '\0') {
        roomName_ = roomName;
        if (roomName_.length() > MAX_ROOM_NAME_LEN) {
            roomName_ = roomName_.substr(0, MAX_ROOM_NAME_LEN);
        }
        blog(LOG_DEBUG, "[RoomStateManager::doLoad] restored room_name");
    }

    // Restore password (validate length - T-02-01 mitigation)
    const char* password = obs_data_get_string(roomData, "room_password");
    if (password && password[0] != '\0') {
        password_ = password;
        if (password_.length() > MAX_ROOM_NAME_LEN) {
            password_ = password_.substr(0, MAX_ROOM_NAME_LEN);
        }
        blog(LOG_DEBUG, "[RoomStateManager::doLoad] restored room_password");
    }

    obs_data_release(roomData);
}

// ===== Helper methods for callback invocation (outside of lock) =====

void RoomStateManager::invokeGuestJoined(const std::string& streamId, const std::string& label) {
    if (onGuestJoinedCallback) {
        try {
            onGuestJoinedCallback(streamId, label);
        } catch (const std::exception& e) {
            blog(LOG_ERROR, "[RoomStateManager] onGuestJoinedCallback threw: %s", e.what());
        } catch (...) {
            blog(LOG_ERROR, "[RoomStateManager] onGuestJoinedCallback threw unknown exception");
        }
    }
}

void RoomStateManager::invokeGuestLeft(const std::string& streamId) {
    if (onGuestLeftCallback) {
        try {
            onGuestLeftCallback(streamId);
        } catch (const std::exception& e) {
            blog(LOG_ERROR, "[RoomStateManager] onGuestLeftCallback threw: %s", e.what());
        } catch (...) {
            blog(LOG_ERROR, "[RoomStateManager] onGuestLeftCallback threw unknown exception");
        }
    }
}

void RoomStateManager::invokeGuestStateChanged(const std::string& streamId, const GuestInfo& info) {
    if (onGuestStateChangedCallback) {
        try {
            onGuestStateChangedCallback(streamId, info);
        } catch (const std::exception& e) {
            blog(LOG_ERROR, "[RoomStateManager] onGuestStateChangedCallback threw: %s", e.what());
        } catch (...) {
            blog(LOG_ERROR, "[RoomStateManager] onGuestStateChangedCallback threw unknown exception");
        }
    }
}