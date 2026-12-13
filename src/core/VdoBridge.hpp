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

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <string>
#include <functional>
#include <mutex>
#include <windows.h>

/// @brief Outbound command types sent from C++ to the Director JavaScript
enum class VdoCommandType {
    MicToggle,
    BlindToggle,
    Kick,
    SetBitrate,
    SetTally
};

/// @brief Outbound command structure
struct VdoCommand {
    VdoCommandType type;
    std::string streamId;  // target guest stream ID
    bool value = false;    // for mic/blind toggle
    int bitrate = 0;       // for set bitrate (kbps)
    int tally = 0;         // for set tally (0=off, 1=green, 2=red)
};

/// @brief Inbound event types from Director JavaScript
enum class VdoEventType {
    GuestJoined,
    GuestLeft,
    MicToggled,
    BlindToggled,
    KickOut,
    BitrateChanged,
    TallyChanged,
    RemoteStats,
    RoomState
};

/// @brief Inbound event structure from Director JavaScript
struct VdoInboundEvent {
    VdoEventType type;
    std::string streamId;
    std::string label;
    bool mute = false;
    bool blind = false;
    int bitrate = 0;
    float packetLoss = 0.0f;
    std::string resolution;
    int tally = 0;
};

// Callback types for inbound events from Director JS
using MicToggledCallback = std::function<void(const std::string& streamId, bool mute)>;
using BlindToggledCallback = std::function<void(const std::string& streamId, bool blind)>;
using GuestJoinedCallback = std::function<void(const std::string& streamId, const std::string& label)>;
using GuestLeftCallback = std::function<void(const std::string& streamId)>;
using StatsUpdatedCallback = std::function<void(const std::string& streamId, float bitrate, float packetLoss, const std::string& resolution)>;
using TallyChangedCallback = std::function<void(const std::string& streamId, int tally)>;
using RoomStateCallback = std::function<void()>;

/// @brief CEF bridge for VDO.Ninja Director page communication
class VdoBridge {
public:
    static VdoBridge& getInstance();

    ~VdoBridge();

    // Initialize CEF-based Director page
    bool init(const std::string& directorUrl);
    void cleanup();

    // Register callbacks
    void setMicToggledCallback(MicToggledCallback cb);
    void setBlindToggledCallback(BlindToggledCallback cb);
    void setGuestJoinedCallback(GuestJoinedCallback cb);
    void setGuestLeftCallback(GuestLeftCallback cb);
    void setStatsUpdatedCallback(StatsUpdatedCallback cb);
    void setRoomStateChangedCallback(RoomStateCallback cb);
    void setTallyChangedCallback(TallyChangedCallback cb);

    // Send outbound commands to Director
    void sendCommand(const VdoCommand& cmd);
    void sendMicToggle(const std::string& streamId, bool mute);
    void sendBlindToggle(const std::string& streamId, bool blind);
    void sendKick(const std::string& streamId);
    void sendBitrate(const std::string& streamId, int bitrateKbps);
    void sendTally(const std::string& streamId, int tally);

    // Guest management
    void guestJoined(const std::string& streamId, const std::string& label);
    void guestLeft(const std::string& streamId);

    // Room control
    void startRoom();
    void stopRoom();

private:
    VdoBridge() = default;
    VdoBridge(const VdoBridge&) = delete;
    VdoBridge& operator=(const VdoBridge&) = delete;

    std::mutex mutex;
    bool initialized = false;
    std::string directorUrl;
    HWND cefWidgetHandle = nullptr;

    // Callbacks
    MicToggledCallback micToggledCb;
    BlindToggledCallback blindToggledCb;
    GuestJoinedCallback guestJoinedCb;
    GuestLeftCallback guestLeftCb;
    StatsUpdatedCallback statsUpdatedCb;
    RoomStateCallback roomStateChangedCb;
    TallyChangedCallback tallyChangedCb;

    // Inbound event handling (called from CEF JS message listener)
    void handleInboundEvent(const VdoInboundEvent& event);
    static void onCefMessage(void* userData, const char* message);
    void processMessage(const std::string& message);
};