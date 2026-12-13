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
#include <memory>
#include <nlohmann/json.hpp>

/// Forward declaration
class RoomStateManager;

/// @brief Configuration for the VDO.Ninja Director bridge
struct DirectorConfig {
    std::string roomName;           ///< Room name (required)
    std::string password;           ///< Room password (optional)
    std::string customHostUrl;      ///< Optional custom host URL, defaults to "https://vdo.ninja"
    int defaultBitrateKbps = 4000;  ///< Default bitrate in kbps for outbound commands

    DirectorConfig() = default;
    DirectorConfig(const std::string& room, const std::string& pass)
        : roomName(room), password(pass), customHostUrl("https://vdo.ninja"), defaultBitrateKbps(4000) {}
};

/// @brief CEF bridge for VDO.Ninja Director page communication
/// Creates a private browser_source to load the Director page and communicates
/// via postMessage through obs-browser's execute_js proc handler.
class VdoBridge {
public:
    /// @brief Constructor
    /// @param roomState Non-owning pointer to RoomStateManager for state mutations
    explicit VdoBridge(RoomStateManager* roomState);

    /// @brief Destructor - ensures Director bridge is stopped
    ~VdoBridge();

    // Non-copyable, non-movable
    VdoBridge(const VdoBridge&) = delete;
    VdoBridge& operator=(const VdoBridge&) = delete;
    VdoBridge(VdoBridge&&) = delete;
    VdoBridge& operator=(VdoBridge&&) = delete;

    /// @brief Start the Director bridge with given configuration
    /// Creates private browser_source, loads Director URL, injects postMessage listener
    /// @param config Director configuration (room name, password, etc.)
    /// @return true on success, false on failure (e.g. browser_source type not found)
    bool startDirector(const DirectorConfig& config);

    /// @brief Stop the Director bridge and release browser_source
    void stopDirector();

    /// @brief Check if Director bridge is currently active
    /// @return true if bridge is running and browser_source exists
    bool isDirectorActive() const;

    // ===== Outbound Commands (sent to iframe via postMessage) =====

    /// @brief Send microphone mute/unmute/toggle command
    /// @param target Stream ID or "*" for all
    /// @param value "toggle", "true" (mute), or "false" (unmute)
    void sendMicCommand(const std::string& target, const std::string& value);

    /// @brief Send camera blind/unblind command
    /// @param target Stream ID or "*" for all
    /// @param blind true = blind (video off), false = unblind (video on)
    void sendCameraCommand(const std::string& target, bool blind);

    /// @brief Send hangup/kick command
    /// @param target Stream ID to kick
    void sendHangupCommand(const std::string& target);

    /// @brief Send bitrate limit command
    /// @param target Stream ID or "*" for all
    /// @param bitrateKbps Bitrate limit in kbps
    void sendBitrateCommand(const std::string& target, int bitrateKbps);

    /// @brief Send scene state / tally command
    /// @param visibility true = live (red tally), false = preview (green tally)
    void sendSceneStateCommand(bool visibility);

    // ===== Inbound Event Handlers (called from OBS frontend event callbacks) =====

    /// @brief Handle iframe event from postMessage listener
    /// @param eventData Parsed JSON event data from Director iframe
    void onIframeEvent(const nlohmann::json& eventData);

    /// @brief Called when iframe reports ready (vdoninja-iframe-ready event)
    void onIframeReady();

private:
    RoomStateManager* roomState_;           ///< Non-owning pointer to room state manager
    obs_source_t* directorSource_ = nullptr; ///< Private browser_source for Director page
    std::string bridgeApiKey_;               ///< Unique API key for this bridge session
    DirectorConfig currentConfig_;           ///< Current Director configuration

    /// @brief Build Director URL with room name, password, cleanoutput, and API key
    /// @param config Director configuration
    /// @param apiKey Unique bridge API key
    /// @return Complete Director URL
    std::string buildDirectorUrl(const DirectorConfig& config, const std::string& apiKey) const;

    /// @brief Generate 32-character random hex API key
    /// @return Random hex string
    std::string generateApiKey();

    /// @brief Inject postMessage listener JavaScript into browser_source
    /// Uses proc_handler_call with "execute_js" to inject the listener
    void injectPostMessageListener();

    /// @brief Send command JSON to iframe via execute_js
    /// @param command JSON command object
    void sendCommandToIframe(const nlohmann::json& command);

    /// @brief Parse and dispatch iframe event to RoomStateManager
    /// @param eventData Parsed JSON event from iframe
    void parseAndDispatchEvent(const nlohmann::json& eventData);
};