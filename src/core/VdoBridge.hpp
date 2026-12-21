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

#include <QObject>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <nlohmann/json.hpp>

class QTimer;
class RoomStateManager;
class LocalBridgeServer;

/// @brief Configuration for the VDO.Ninja Director bridge
struct DirectorConfig {
    std::string roomName;           ///< Room name (required)
    std::string password;           ///< Room password (optional)
    std::string customHostUrl;      ///< Optional custom host URL, defaults to "https://vdo.ninja"
    int defaultBitrateKbps = 4000;  ///< Default bitrate in kbps for outbound commands
    bool returnFeedEnabled = false;  ///< Return Feed toggle: routes OBS program to guests

    DirectorConfig() = default;
    DirectorConfig(const std::string& room, const std::string& pass)
        : roomName(room), password(pass), customHostUrl("https://vdo.ninja"), defaultBitrateKbps(4000), returnFeedEnabled(false) {}
};

/// @brief Bridge to the VDO.Ninja Director page.
///
/// The Director page runs in a private browser_source. Control uses the
/// documented VDO.Ninja remote API (https://api.vdo.ninja), not injected
/// JavaScript:
///   - outbound: GET https://api.vdo.ninja/<apiKey>/<action>/<target>/<value>
///   - inbound:  poll GET https://api.vdo.ninja/<apiKey>/getDetails every 2.5 s
///   - inbound:  poll GET https://api.vdo.ninja/<apiKey>/getStats every 2.5 s
///
/// The page connects to the same API server over its own websocket when the
/// URL carries &api=<key>, so a top-level page works without an iframe.
class VdoBridge : public QObject {
    Q_OBJECT

public:
    /// @param roomState Non-owning pointer to RoomStateManager for state mutations
    /// @param parent Optional QObject parent
    explicit VdoBridge(RoomStateManager* roomState, QObject* parent = nullptr);

    ~VdoBridge() override;

    VdoBridge(const VdoBridge&) = delete;
    VdoBridge& operator=(const VdoBridge&) = delete;
    VdoBridge(VdoBridge&&) = delete;
    VdoBridge& operator=(VdoBridge&&) = delete;

    /// @brief Start the Director bridge with given configuration
    /// @return true on success, false on failure (e.g. browser_source type not found)
    bool startDirector(const DirectorConfig& config);

    /// @brief Stop the Director bridge and release browser_source
    void stopDirector();

    /// @brief Check if Director bridge is currently active
    bool isDirectorActive() const;

    /// @brief The private Director browser_source, or nullptr when stopped.
    /// @note Not owned by the caller. Take your own reference before keeping it,
    ///       and drop it when directorStopping() fires.
    obs_source_t* directorSource() const { return directorSource_; }

    /// @brief Show or hide the Director page picture.
    /// While hidden the page still runs, but its picture is blank.
    void setPreviewVisible(bool visible);

    /// @brief Enable or disable Return Feed (OBS program -> guests).
    /// When enabled, the Director URL gets &noaudio to prevent local mic
    /// capture, and OBS virtual audio routing is activated.
    /// The URL is reloaded only when the state changes and the bridge is active.
    /// @param enabled true = Return Feed active
    void setReturnFeedEnabled(bool enabled);

signals:
    /// Emitted just before the Director source is released.
    void directorStopping();

    /// Emitted when the Director page reports an incoming chat message.
    /// @param sender Guest name or stream ID ("Guest" when unknown)
    /// @param message Chat text
    void chatReceived(const QString& sender, const QString& message);

    /// Emitted when the Director page reports a raised or lowered hand.
    /// @param sender Guest name or stream ID
    /// @param raised true = hand up, false = hand down
    void handRaised(const QString& sender, bool raised);

public:

    // ===== Outbound commands (VDO.Ninja remote API) =====

    /// @brief Mute, unmute or toggle a guest microphone
    /// @param target Guest stream ID
    /// @param value "true" (mute), "false" (unmute), or "toggle"
    void sendMicCommand(const std::string& target, const std::string& value);

    /// @brief Turn a guest camera off or on ("blind")
    /// @param target Guest stream ID
    /// @param blind true = camera off, false = camera on
    void sendCameraCommand(const std::string& target, bool blind);

    /// @brief Hang up (kick) a guest
    /// @param target Guest stream ID
    void sendHangupCommand(const std::string& target);

    /// @brief Toggle a guest in or out of a director scene (1-8)
    /// @param target Guest stream ID
    /// @param scene Scene number (1-8)
    void sendAddSceneCommand(const std::string& target, int scene);

    /// @brief Put a guest in a director scene, or take the guest out
    /// @param target Guest stream ID
    /// @param scene Scene number (0 to 8)
    /// @param enabled true = in the scene (the output), false = out
    void sendSceneMembershipCommand(const std::string& target, int scene, bool enabled);

    /// @brief Put a guest in a layout slot, or clear the slot
    /// @param target Guest stream ID
    /// @param slot Slot number (1-99), 0 = no slot
    void sendSetSlotCommand(const std::string& target, int slot);

    /// @brief Toggle the highlight (solo video) of a guest for everyone
    /// @param target Guest stream ID
    void sendSoloVideoCommand(const std::string& target);

    /// @brief Switch the layout of the scene (output) viewers
    /// @param layout 0 = automatic layout, 1-8 = a default mixer layout
    void sendLayoutCommand(int layout);

    /// @brief Change the display label of a guest
    /// @param target Guest stream ID
    /// @param label New label (empty value ignored)
    /// @note Uses the "label" action added to the self-hosted VDO.Ninja page.
    void sendRenameCommand(const std::string& target, const std::string& label);

    /// @brief Hide or unhide a guest in the room video
    /// @param target Guest stream ID
    /// @param hide true = hide the guest
    /// @note Uses the "hide" action added to the self-hosted VDO.Ninja page.
    void sendHideCommand(const std::string& target, bool hide);

    /// @brief Limit the incoming bitrate of the whole room
    /// @note The VDO.Ninja API has no per-guest bitrate command. A per-guest
    ///       target is rejected with a log message instead of changing every
    ///       stream by accident.
    /// @param target Stream ID or "*"; only "*" and empty are accepted
    /// @param bitrateKbps Bitrate limit in kbps; 0 removes the limit
    void sendBitrateCommand(const std::string& target, int bitrateKbps);

    /// @brief Send a chat message to everyone in the room.
    /// @param message Chat text (sent as the command value).
    /// @note Incoming chat comes from the embedded Director page when the
    ///       loopback iframe bridge is active (chatReceived signal).
    void sendChatCommand(const std::string& message);

    /// @brief Send a director chat overlay to one guest.
    /// @param target Guest stream ID.
    /// @param message Chat text (shows on the guest screen for a few moments).
    void sendDirectorChatCommand(const std::string& target, const std::string& message);

    /// @brief Send the room-wide tally/visibility state
    /// @param visibility true = live
    /// @note Uses the iframe command "sceneState". It is sent only when the
    ///       loopback iframe bridge is active; the HTTP API has no tally call.
    void sendSceneStateCommand(bool visibility);

    /// @brief Send a tally light state to one guest through the Director iframe.
    /// @param target Guest stream ID
    /// @param tally 2 = live (onair), 1 = preview (standby), 0 = off
    /// @note Uses the iframe action "tallylight". No effect when the loopback
    ///       iframe bridge is not active (log only).
    void sendGuestTallyCommand(const std::string& target, int tally);

    /// @brief True while the Director page runs inside the loopback iframe wrapper.
    bool hasIframeBridge() const;

private:
    /// State shared with the HTTP worker threads.
    ///
    /// Qt in OBS has no TLS backend, so requests run on short-lived worker
    /// threads through WinHTTP (src/core/WinHttpGet.hpp). Those threads must
    /// never touch this QObject: they only read this shared state under the
    /// lock, and stop as soon as `alive` turns false.
    struct HttpState {
        std::mutex lock;                       ///< Guards roomState, alive and warnedAboutTimeout
        RoomStateManager* roomState = nullptr;  ///< Non-owning; valid while alive
        bool alive = true;                     ///< False once the bridge is destroyed
        bool warnedAboutTimeout = false;       ///< Log "page not connected" only once
        std::atomic<bool> detailsInFlight{false}; ///< A getDetails request is open
        std::atomic<bool> statsInFlight{false};   ///< A getStats request is open
    };

    RoomStateManager* roomState_ = nullptr;   ///< Non-owning pointer to room state manager
    obs_source_t* directorSource_ = nullptr;  ///< Private browser_source for Director page
    std::string bridgeApiKey_;                ///< Unique API key for this bridge session
    DirectorConfig currentConfig_;            ///< Current Director configuration
    std::shared_ptr<HttpState> http_;         ///< Shared state for the HTTP workers
    std::unique_ptr<LocalBridgeServer> server_; ///< Loopback wrapper for iframe events/commands

    QTimer* pollTimer_ = nullptr;             ///< Timer for getDetails/getStats polling
    QTimer* eventTimer_ = nullptr;            ///< Timer for iframe events from the wrapper

    /// @brief Build Director URL with room name, password and API key
    std::string buildDirectorUrl(const DirectorConfig& config, const std::string& apiKey) const;

    /// @brief Generate 32-character random hex API key
    std::string generateApiKey();

    /// @brief Base URL of the remote API for this session, e.g.
    ///        "https://api.vdo.ninja/<apiKey>" (empty when stopped)
    std::string apiBaseUrl() const;

    /// @brief Start the loopback iframe wrapper for a Director URL.
    /// @return Browser URL to load: the wrapper page, or the Director URL when
    ///         the loopback server cannot start.
    std::string prepareBrowserUrl(const std::string& directorUrl);

    /// @brief Send one command to the remote API
    /// @param action API action name, e.g. "mic"
    /// @param target Guest stream ID, or "null" for the local director
    /// @param value Command value, or "null" when the action takes none
    void sendApiCommand(const std::string& action,
                        const std::string& target,
                        const std::string& value);

    /// @brief Request getDetails and apply the result to RoomStateManager
    void pollDetails();

    /// @brief Apply one getDetails JSON object to RoomStateManager
    void applyDetails(const nlohmann::json& details);

    /// @brief Request getStats and apply the result to RoomStateManager
    void pollStats();

    /// @brief Queue one postMessage command for the Director iframe
    void sendIframeCommand(const nlohmann::json& command);

    /// @brief Drain events posted by the wrapper page and emit signals
    void pollServerEvents();

    /// @brief Parse one iframe event (chat / hand) and emit the matching signal
    void handleIframeEvent(const nlohmann::json& event);

    /// @brief Apply the "inbound" part of a getStats answer to RoomStateManager
    /// @param inbound Object keyed by stream ID, each with resolution and bitrate
    void applyStats(const nlohmann::json& inbound);
};
