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

#pragma once

#include <obs-module.h>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

/// @brief Shared state for one guest.
///
/// The Director Dock and the polls in VdoBridge use this state. It holds no
/// OBS pointers, so it is safe to copy and store.
struct VdoGuestSourceData {
    std::string streamId;    ///< VDO.Ninja stream ID
    std::string label;       ///< Guest label
    bool mute = false;       ///< Mic mute state
    bool blind = false;      ///< Video blind state
    int tally = 0;           ///< Tally light (0=off, 1=green, 2=red)
    float bitrate = 0.0f;    ///< Current bitrate (kbps); 0 = no data yet
    float packetLoss = 0.0f; ///< Packet loss %
    std::string resolution;  ///< Video resolution
};

/// @brief Instance data for one vdoninja_guest_source.
///
/// OBS owns this struct: create() returns it and destroy() frees it. The struct
/// owns up to two private browser_sources (one for video, one for audio).
/// video_render() forwards the picture of the video browser_source.
/// audio_render() forwards the audio of the audio browser_source (or video if same).
struct VdoGuestSourceInstance {
    std::string videoStreamId;          ///< Video source stream ID
    std::string audioStreamId;          ///< Audio source stream ID
    obs_source_t* source = nullptr;         ///< Parent source that owns this instance
    obs_source_t* videoBrowser = nullptr;   ///< Owned video browser_source, or nullptr
    obs_source_t* audioBrowser = nullptr;   ///< Owned audio browser_source, or nullptr
};

/// @brief OBS source type registered for one detected guest.
///
/// libobs keeps a copy of the info struct and the type_data pointer, so the
/// entry is kept for the lifetime of the process once it is registered.
struct VdoGuestSourceTypeEntry {
    std::string typeId;       ///< OBS source type id (vdoninja_guest_<label>)
    std::string streamId;     ///< Current stream ID of this guest
    std::string label;        ///< Guest label
    std::string displayName;  ///< Name shown in the OBS Add Source menu
    struct obs_source_info info {}; ///< Registered type definition
};

class RoomStateManager;
class VdoBridge;

class VdoGuestSourceManager {
public:
    VdoGuestSourceManager();
    ~VdoGuestSourceManager();

    VdoGuestSourceManager(const VdoGuestSourceManager&) = delete;
    VdoGuestSourceManager& operator=(const VdoGuestSourceManager&) = delete;

    /// @brief Set the dependencies. Call once from obs_module_load().
    void init(RoomStateManager* roomState, VdoBridge* vdoBridge);

    /// @brief Register an OBS source type for one detected guest.
    ///
    /// The type shows up in the OBS Add Source menu with the guest label.
    /// A new source gets the guest's video stream, audio stream and text set.
    /// Must run on the OBS UI thread. Unknown guests are added to the list.
    void registerGuestSourceType(const std::string& streamId, const std::string& label);

    /// @brief Drop the cached data for a guest that left.
    ///
    /// The registered source type stays, so sources already in scenes keep
    /// their type. The guest disappears from the source property lists.
    void removeGuestSourceData(const std::string& streamId);

    /// @brief Build the source properties: text, video, audio, codec, bitrate.
    /// @param presetStreamId Optional guest stream ID to always list.
    /// @param presetLabel Optional label for that guest.
    obs_properties_t* buildGuestProperties(const std::string& presetStreamId = std::string(),
                                           const std::string& presetLabel = std::string());

    /// @brief Create the instance data for one guest source.
    ///
    /// The stream ID comes from the "streamId" setting, or from the source name.
    /// @return Owned instance data, or nullptr when no stream ID is found or the
    ///         browser_source cannot be created.
    VdoGuestSourceInstance* createInstance(obs_data_t* settings, obs_source_t* source);

    /// @brief Release the browser_source and free the instance data.
    /// @param instance Pointer from createInstance(); nullptr is accepted.
    void destroyInstance(VdoGuestSourceInstance* instance);

    /// @brief Update an existing instance with new settings.
    /// @param instance Pointer from createInstance().
    /// @param settings New settings to apply.
    /// @return true if instance was recreated, false if update failed.
    bool updateInstance(VdoGuestSourceInstance* instance, obs_data_t* settings);

    /// @brief Drop all cached guest state. Call on disconnect and on unload.
    void clearState();

    /// @brief Copy of the state for one guest. Empty streamId when unknown.
    VdoGuestSourceData getGuestData(const std::string& streamId) const;

    /// @brief Copy of the state for every known guest.
    std::vector<VdoGuestSourceData> getAllGuestData() const;

    /// @brief Update one known guest. Unknown stream IDs are ignored.
    void updateGuestData(const VdoGuestSourceData& data);

    /// @brief Visit every live guest source instance.
    ///
    /// The callback runs while the internal lock is held, and the browser
    /// pointer stays valid for that time. Do not call back into this manager
    /// from the callback.
    void forEachInstance(
        const std::function<void(const std::string& streamId, obs_source_t* browser)>& visit) const;

    // ===== Local OBS audio control for one guest =====
    //
    // The VDO.Ninja API has no per-guest playback volume. These helpers act on
    // the OBS guest source (the "Guest Video Feed" source the user put in a
    // scene), so they change the OBS mixer, not the guest's microphone.

    /// @brief Non-owning OBS source for a guest, or nullptr when it has no source.
    /// @note valid until the OBS source is destroyed; use it right away.
    obs_source_t* getGuestSource(const std::string& streamId) const;

    /// @brief Audio state of the first OBS guest source for a guest.
    struct GuestSourceAudioState {
        bool found = false;       ///< True when an OBS guest source exists
        float volumePercent = 100; ///< Linear volume as a percent (100 = 0 dB)
        bool muted = false;       ///< OBS mute state
        bool monitorOnly = false; ///< OBS monitoring set to Monitor Only
    };

    /// @brief Read volume, mute and monitor state for one guest (first source).
    GuestSourceAudioState getGuestSourceAudioState(const std::string& streamId) const;

    /// @brief Set the OBS volume of every guest source for this guest.
    /// @param volumePercent 0-100 (linear, 100 = 0 dB)
    /// @return true when at least one OBS guest source matched
    bool setGuestSourceVolumePercent(const std::string& streamId, int volumePercent);

    /// @brief Mute or unmute the OBS guest source (local mute only).
    bool setGuestSourceMuted(const std::string& streamId, bool muted);

    /// @brief Turn OBS audio monitoring on or off for one guest source.
    bool setGuestSourceMonitorOnly(const std::string& streamId, bool monitorOnly);

    /// @brief Turn monitoring off on every guest source except keepStreamId.
    void clearOtherGuestMonitors(const std::string& keepStreamId);

    /// @brief Check if a guest's OBS source is showing (in the program scene).
    bool isGuestSourceShowing(const std::string& streamId) const;

    /// @brief Check if a guest's OBS source is in a scene (program or preview).
    bool isGuestSourceInScene(const std::string& streamId, obs_source_t* scene) const;

private:
    mutable std::mutex mutex;
    std::map<std::string, VdoGuestSourceData> guests;
    std::vector<VdoGuestSourceInstance*> instances;

    /// Dynamic per-guest source types (entries are kept for process lifetime).
    std::map<std::string, VdoGuestSourceTypeEntry*> guestTypesByLabel;
    std::vector<std::string> usedGuestTypeIds;

    /// Dependency references (set via init)
    RoomStateManager* roomState_ = nullptr;
    VdoBridge* vdoBridge_ = nullptr;
};

// Single global instance (defined in VdoGuestSource.cpp)
extern VdoGuestSourceManager vdo_guest_source_manager;

// OBS source info - registered by vdoninja_guest_source_init()
extern struct obs_source_info vdoninja_guest_source_info;

// Set dependencies and register the guest source type.
extern "C" void vdoninja_guest_source_init(RoomStateManager* roomState, VdoBridge* vdoBridge);
