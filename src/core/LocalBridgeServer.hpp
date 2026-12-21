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
with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/// @brief Small loopback HTTP server for the Director iframe bridge.
///
/// The plugin cannot inject JavaScript into a browser_source. Instead it serves
/// a small wrapper page from http://127.0.0.1:<port>/bridge. That page embeds
/// the VDO.Ninja Director page in an iframe and relays two things:
///   - iframe events (incoming chat, hand raised) -> POST /event
///   - queued commands (tally, etc.) <- GET /poll (the page polls every 250 ms)
///
/// Only the loopback address is bound, and every request must carry the random
/// token that is part of the page URL. The server thread never touches Qt or
/// libobs objects; VdoBridge polls takeEvents() on the UI thread.
/// stop() cuts the active request so it returns quickly on the UI thread.
class LocalBridgeServer {
public:
    LocalBridgeServer() = default;
    ~LocalBridgeServer();

    LocalBridgeServer(const LocalBridgeServer&) = delete;
    LocalBridgeServer& operator=(const LocalBridgeServer&) = delete;

    /// @brief Start the server and prepare the wrapper page.
    /// @param iframeUrl Full VDO.Ninja Director URL to embed in the iframe.
    /// @return true when the socket is listening and the page is ready.
    bool start(const std::string& iframeUrl);
    void stop();
    bool running() const { return running_.load(); }

    /// @brief URL of the wrapper page to load in the hidden browser_source.
    std::string pageUrl() const;

    /// @brief Queue one postMessage command for the iframe.
    void enqueueCommand(const nlohmann::json& command);

    /// @brief Take all events received since the last call (UI thread).
    std::vector<nlohmann::json> takeEvents();

private:
    void run();
    void handleClient(uintptr_t clientSocket);

    uintptr_t listenSocket_ = ~static_cast<uintptr_t>(0);
    uint16_t port_ = 0;
    std::string token_;
    std::string page_;
    std::atomic<bool> running_{false};
    std::thread thread_;

    mutable std::mutex lock_;
    uintptr_t clientSocket_ = ~static_cast<uintptr_t>(0); ///< Active request, guarded by lock_
    std::deque<nlohmann::json> commands_;
    std::vector<nlohmann::json> events_;
};
