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
#include <obs-frontend-api.h>
#include <util/dstr.h>
#include <string>
#include <sstream>
#include <iostream>
#include <mutex>

VdoBridge& VdoBridge::getInstance() {
    static VdoBridge instance;
    return instance;
}

VdoBridge::~VdoBridge() { cleanup(); }

bool VdoBridge::init(const std::string& url) {
    std::lock_guard<std::mutex> lock(mutex);
    if (initialized) return true;

    directorUrl = url;

    // TODO: Create QCefWidget instance and load directorUrl
    // For now, store the URL and mark as initialized
    // Actual CEF widget creation happens in Phase 3 when DirectorDock integrates
    initialized = true;
    return true;
}

void VdoBridge::cleanup() {
    std::lock_guard<std::mutex> lock(mutex);
    initialized = false;
    directorUrl.clear();
    cefWidgetHandle = nullptr;
    // Callbacks cleared when instance destroyed
}

void VdoBridge::setMicToggledCallback(MicToggledCallback cb) {
    std::lock_guard<std::mutex> lock(mutex);
    micToggledCb = std::move(cb);
}

void VdoBridge::setBlindToggledCallback(BlindToggledCallback cb) {
    std::lock_guard<std::mutex> lock(mutex);
    blindToggledCb = std::move(cb);
}

void VdoBridge::setGuestJoinedCallback(GuestJoinedCallback cb) {
    std::lock_guard<std::mutex> lock(mutex);
    guestJoinedCb = std::move(cb);
}

void VdoBridge::setGuestLeftCallback(GuestLeftCallback cb) {
    std::lock_guard<std::mutex> lock(mutex);
    guestLeftCb = std::move(cb);
}

void VdoBridge::setStatsUpdatedCallback(StatsUpdatedCallback cb) {
    std::lock_guard<std::mutex> lock(mutex);
    statsUpdatedCb = std::move(cb);
}

void VdoBridge::setRoomStateChangedCallback(RoomStateCallback cb) {
    std::lock_guard<std::mutex> lock(mutex);
    roomStateChangedCb = std::move(cb);
}

// New: Set tally callback
void VdoBridge::setTallyChangedCallback(TallyChangedCallback cb) {
    std::lock_guard<std::mutex> lock(mutex);
    tallyChangedCb = std::move(cb);
}

void VdoBridge::sendCommand(const VdoCommand& cmd) {
    std::lock_guard<std::mutex> lock(mutex);
    if (!initialized) return;

    // Construct JSON message for Director
    std::string json;
    switch (cmd.type) {
    case VdoCommandType::MicToggle:
        json = "{\"type\":\"mic_toggle\",\"streamId\":\"" + cmd.streamId + "\",\"mute\":" + (cmd.value ? "true" : "false") + "}";
        break;
    case VdoCommandType::BlindToggle:
        json = "{\"type\":\"blind_toggle\",\"streamId\":\"" + cmd.streamId + "\",\"blind\":" + (cmd.value ? "true" : "false") + "}";
        break;
    case VdoCommandType::Kick:
        json = "{\"type\":\"kick\",\"streamId\":\"" + cmd.streamId + "\"}";
        break;
    case VdoCommandType::SetBitrate:
        json = "{\"type\":\"set_bitrate\",\"streamId\":\"" + cmd.streamId + "\",\"bitrate\":" + std::to_string(cmd.bitrate) + "}";
        break;
    case VdoCommandType::SetTally:
        json = "{\"type\":\"set_tally\",\"streamId\":\"" + cmd.streamId + "\",\"tally\":" + std::to_string(cmd.tally) + "}";
        break;
    default: return;
    }

    // TODO: Send to CEF widget via appropriate IPC mechanism
    // For now, this is a placeholder - actual implementation sends to QCefWidget
    UNUSED_PARAMETER(json);
}

void VdoBridge::sendMicToggle(const std::string& streamId, bool mute) {
    VdoCommand cmd;
    cmd.type = VdoCommandType::MicToggle;
    cmd.streamId = streamId;
    cmd.value = mute;
    sendCommand(cmd);
}

void VdoBridge::sendBlindToggle(const std::string& streamId, bool blind) {
    VdoCommand cmd;
    cmd.type = VdoCommandType::BlindToggle;
    cmd.streamId = streamId;
    cmd.value = blind;
    sendCommand(cmd);
}

void VdoBridge::sendKick(const std::string& streamId) {
    VdoCommand cmd;
    cmd.type = VdoCommandType::Kick;
    cmd.streamId = streamId;
    sendCommand(cmd);
}

void VdoBridge::sendBitrate(const std::string& streamId, int bitrateKbps) {
    VdoCommand cmd;
    cmd.type = VdoCommandType::SetBitrate;
    cmd.streamId = streamId;
    cmd.bitrate = bitrateKbps;
    sendCommand(cmd);
}

void VdoBridge::sendTally(const std::string& streamId, int tally) {
    VdoCommand cmd;
    cmd.type = VdoCommandType::SetTally;
    cmd.streamId = streamId;
    cmd.tally = tally;
    sendCommand(cmd);
}

void VdoBridge::guestJoined(const std::string& streamId, const std::string& label) {
    std::lock_guard<std::mutex> lock(mutex);
    // RoomStateManager is no longer a singleton - handled externally
    if (guestJoinedCb) guestJoinedCb(streamId, label);
}

void VdoBridge::guestLeft(const std::string& streamId) {
    std::lock_guard<std::mutex> lock(mutex);
    // RoomStateManager is no longer a singleton - handled externally
    if (guestLeftCb) guestLeftCb(streamId);
}

void VdoBridge::handleInboundEvent(const VdoInboundEvent& event) {
    std::lock_guard<std::mutex> lock(mutex);
    switch (event.type) {
    case VdoEventType::GuestJoined:
        if (guestJoinedCb) guestJoinedCb(event.streamId, event.label);
        break;
    case VdoEventType::GuestLeft:
        if (guestLeftCb) guestLeftCb(event.streamId);
        break;
    case VdoEventType::MicToggled:
        if (micToggledCb) micToggledCb(event.streamId, event.mute);
        break;
    case VdoEventType::BlindToggled:
        if (blindToggledCb) blindToggledCb(event.streamId, event.blind);
        break;
    case VdoEventType::RemoteStats:
        if (statsUpdatedCb) statsUpdatedCb(event.streamId, event.bitrate, event.packetLoss, event.resolution);
        break;
    case VdoEventType::TallyChanged:
        if (roomStateChangedCb) roomStateChangedCb();
        break;
    default: break;
    }
}

void VdoBridge::onCefMessage(void* userData, const char* message) {
    auto* bridge = static_cast<VdoBridge*>(userData);
    if (!bridge || !message) return;

    std::string msg(message);
    bridge->processMessage(msg);
}

void VdoBridge::processMessage(const std::string& message) {
    // Parse JSON message from Director
    if (message.find("guest_joined") != std::string::npos) {
        // ... handle guest joined ...
    } else if (message.find("mic_toggled") != std::string::npos) {
        // ... handle mic toggle ...
    } else if (message.find("blind_toggled") != std::string::npos) {
        // ... handle blind toggle ...
    } else if (message.find("remote_stats") != std::string::npos) {
        // ... handle remote stats ...
    } else if (message.find("set_tally") != std::string::npos) {
        // ... handle tally ...
    }
}