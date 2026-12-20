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

#pragma once

#include <obs-frontend-api.h>
#include <shared_mutex>
#include <unordered_map>
#include <string>
#include <vector>
#include <optional>
#include <functional>
#include <cstdint>

/// @brief Information about a connected guest in the VDO.Ninja room
struct GuestInfo {
    std::string streamId;       ///< Ephemeral WebRTC stream ID (<=64 chars)
    std::string label;          ///< Human-readable label (push ID fallback)
    bool isConnected = false;   ///< Connection state
    bool isMuted = false;       ///< Audio mute state
    bool isBlinded = false;     ///< Video blind/mute state
    bool isInProgram = false;   ///< Tally: true = live (red), false = preview (green)
    int slot = 0;               ///< VDO.Ninja layout slot (0 = no slot)
    bool isFeatured = false;    ///< Highlighted (solo video) for everyone
    bool isHidden = false;      ///< Hidden from the room video (director hide)
    int bitrateKbps = 0;        ///< Current bitrate in kbps
    float packetLossPct = 0.0f; ///< Packet loss percentage
    std::string resolution;     ///< Video resolution string (e.g. "1280x720")
};

/// @brief Thread-safe guest registry with OBS persistence and event dispatch
class RoomStateManager {
public:
    using GuestMap = std::unordered_map<std::string, GuestInfo>;

    RoomStateManager();
    ~RoomStateManager();

    RoomStateManager(const RoomStateManager&) = delete;
    RoomStateManager& operator=(const RoomStateManager&) = delete;

    // ===== Thread-safe accessors (read-heavy optimization) =====

    /// @brief Get guest info by stream ID (shared_lock for read)
    /// @param streamId The guest's stream ID
    /// @return Copy of GuestInfo if found, std::nullopt otherwise
    std::optional<GuestInfo> getGuest(const std::string& streamId) const;

    /// @brief Get all guests (shared_lock for read)
    /// @return Copy of entire guest map
    GuestMap getAllGuests() const;

    /// @brief Check if guest exists (shared_lock for read)
    /// @param streamId The guest's stream ID
    /// @return true if guest is registered
    bool hasGuest(const std::string& streamId) const;

    // ===== Mutation methods (called from iframe event callbacks via VdoBridge) =====

    /// @brief Guest joined the room (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param label Human-readable label (push ID)
    void onGuestJoined(const std::string& streamId, const std::string& label);

    /// @brief Guest left the room (unique_lock for write)
    /// @param streamId The guest's stream ID
    void onGuestLeft(const std::string& streamId);

    /// @brief Guest audio mute state changed (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param muted True if muted
    void onGuestMuteChanged(const std::string& streamId, bool muted);

    /// @brief Guest video blind state changed (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param blinded True if video is blinded
    void onGuestVideoMuteChanged(const std::string& streamId, bool blinded);

    /// @brief Guest connection stats updated (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param bitrateKbps Current bitrate in kbps
    /// @param packetLossPct Packet loss percentage
    /// @param resolution Video resolution string
    void onGuestStatsUpdated(const std::string& streamId, int bitrateKbps,
                              float packetLossPct, const std::string& resolution);

    /// @brief Guest program/tally state changed (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param inProgram True if in program (red tally), false if preview (green)
    void onGuestProgramStateChanged(const std::string& streamId, bool inProgram);

    /// @brief Guest layout slot changed (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param slot Slot number (0 = no slot)
    void onGuestSlotChanged(const std::string& streamId, int slot);

    /// @brief Guest highlight (solo video) state changed (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param featured True if the guest is highlighted
    void onGuestFeaturedChanged(const std::string& streamId, bool featured);

    /// @brief Guest hide state changed (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param hidden True if the guest is hidden from the room video
    void onGuestHiddenChanged(const std::string& streamId, bool hidden);

    /// @brief Guest label changed (unique_lock for write)
    /// @param streamId The guest's stream ID
    /// @param label New label (cut to 100 characters)
    void onGuestLabelChanged(const std::string& streamId, const std::string& label);

    // ===== Room settings persistence =====

    /// @brief Set room name (unique_lock for write)
    /// @param name Room name
    void setRoomName(const std::string& name);

    /// @brief Set room password (unique_lock for write)
    /// @param password Room password
    void setPassword(const std::string& password);

    /// @brief Get room name (shared_lock for read)
    /// @return Room name
    std::string getRoomName() const;

    /// @brief Get room password (shared_lock for read)
    /// @return Room password
    std::string getPassword() const;

    // ===== Event callbacks for UI/bridge listeners =====

    /// @brief Callback fired when a guest joins
    std::function<void(const std::string& streamId, const std::string& label)> onGuestJoinedCallback;

    /// @brief Callback fired when a guest leaves
    std::function<void(const std::string& streamId)> onGuestLeftCallback;

    /// @brief Callback fired when any guest state changes
    std::function<void(const std::string& streamId, const GuestInfo&)> onGuestStateChangedCallback;

    // ===== OBS Frontend save callback registration =====

    /// @brief Register the OBS frontend save callback for persistence
    void registerSaveCallback();

    /// @brief Unregister the OBS frontend save callback
    void unregisterSaveCallback();

private:
    // ===== Internal state =====
    mutable std::shared_mutex mutex_;       ///< shared_lock for reads, unique_lock for writes
    GuestMap guests_;                       ///< Guest registry keyed by streamId
    std::string roomName_;                  ///< Room name for persistence
    std::string password_;                  ///< Room password for persistence

    // ===== OBS Frontend save callback =====

    /// @brief Static trampoline for obs_frontend_save_cb signature
    /// @param save_data OBS data object for save/load
    /// @param saving true when saving, false when loading
    /// @param private_data Pointer to RoomStateManager instance
    static void saveCallback(obs_data_t* save_data, bool saving, void* private_data);

    /// @brief Internal save implementation (called under appropriate lock)
    /// @param save_data OBS data object to save into
    void doSave(obs_data_t* save_data) const;

    /// @brief Internal load implementation (called under appropriate lock)
    /// @param save_data OBS data object to load from
    void doLoad(obs_data_t* save_data);

    // ===== Helper methods =====

    /// @brief Invoke guest joined callback outside of lock
    /// @param streamId The guest's stream ID
    /// @param label The guest's label
    void invokeGuestJoined(const std::string& streamId, const std::string& label);

    /// @brief Invoke guest left callback outside of lock
    /// @param streamId The guest's stream ID
    void invokeGuestLeft(const std::string& streamId);

    /// @brief Invoke guest state changed callback outside of lock
    /// @param streamId The guest's stream ID
    /// @param info Updated guest info
    void invokeGuestStateChanged(const std::string& streamId, const GuestInfo& info);
};