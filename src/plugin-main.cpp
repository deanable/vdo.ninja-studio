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

#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QtWidgets/QWidget>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QSpinBox>

#include "core/RoomStateManager.hpp"
#include "core/VdoBridge.hpp"
#include "ui/DirectorDock.hpp"
#include "sources/VdoGuestSource.hpp"
#include "sources/VdoOutputSource.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <QMetaType>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("vdoninja-studio", "en-US")

extern "C" bool obs_module_load(void);
extern "C" void obs_module_unload(void);

namespace {

// Module-level state (owned by plugin lifecycle)
static DirectorDock* g_director_dock = nullptr;
static VdoBridge* g_vdo_bridge = nullptr;
static RoomStateManager* g_room_state = nullptr;
// True when OBS accepted the dock. OBS then owns the wrapper and the widget.
static bool g_director_dock_added = false;

} // namespace

// Handle scene changed events: refresh guest tally lights based on
// whether the guest's browser source is showing.
static void onSceneChanged(enum obs_frontend_event event, void* /*param*/) {
    if (event != OBS_FRONTEND_EVENT_SCENE_CHANGED &&
        event != OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED) {
        return;
    }

    // Program scene change: keep the cached showing state for guest sources.
    if (event == OBS_FRONTEND_EVENT_SCENE_CHANGED) {
        // Read the showing state inside the visit, then update outside it, so
        // the manager lock is never held while calling back into the manager.
        std::vector<std::pair<std::string, bool>> states;
        vdo_guest_source_manager.forEachInstance(
            [&states](const std::string& streamId, obs_source_t* browser) {
                states.emplace_back(streamId, browser ? obs_source_showing(browser) : false);
            });

        for (const auto& state : states) {
            VdoGuestSourceData data = vdo_guest_source_manager.getGuestData(state.first);
            if (data.streamId.empty()) {
                continue;
            }
            const int tally = state.second ? 1 : 0;
            if (data.tally == tally) {
                continue;
            }
            data.tally = tally;
            vdo_guest_source_manager.updateGuestData(data);
        }
    }

    // Send tally lights to the guests for the new program/preview scene.
    if (g_director_dock) {
        g_director_dock->refreshTallies();
    }
}

/* ---- OBS Module entry points ---- */
bool obs_module_load(void)
{
    // obs-browser is required for browser source functionality.
    if (!obs_get_module("obs-browser")) {
        blog(LOG_ERROR, "[vdoninja-studio] obs-browser module not found. "
            "VDO.Ninja requires obs-browser plugin for browser source functionality.");
        return false; // MODULE_FAILURE
    }

    // Register queued-connection meta types (T-02-09)
    qRegisterMetaType<std::string>();
    qRegisterMetaType<GuestInfo>();

    // Initialize RoomStateManager (persistence, event registry)
    g_room_state = new RoomStateManager();
    g_room_state->registerSaveCallback();

    // Create and register DirectorDock (QWidget subclass)
    g_director_dock = new DirectorDock();
    g_director_dock_added = obs_frontend_add_dock_by_id(
        "vdoninja_director_dock", "VDO.Ninja Director", g_director_dock);

    // Initialize VdoBridge with RoomStateManager for state mutations
    g_vdo_bridge = new VdoBridge(g_room_state);

    // Wire DirectorDock to RoomStateManager for state synchronization
    // (queued-connection wiring lives inside setRoomStateManager)
    if (g_director_dock && g_room_state) {
        g_director_dock->setRoomStateManager(g_room_state);
    }

    // Give the dock's toolbar direct access to the bridge
    if (g_director_dock && g_vdo_bridge) {
        g_director_dock->setVdoBridge(g_vdo_bridge);
    }

    // Wire DirectorDock signals to VdoBridge outbound commands
    if (g_director_dock && g_vdo_bridge) {
        // A detected guest gets its own source type in the OBS Add Source
        // menu. The dock emits this on the UI thread, which libobs needs for
        // source type registration.
        QObject::connect(g_director_dock, &DirectorDock::guestJoined,
            [=](const std::string& streamId, const std::string& label) {
                vdo_guest_source_manager.registerGuestSourceType(streamId, label);
            });

        QObject::connect(g_director_dock, &DirectorDock::guestLeft,
            [=](const std::string& streamId) {
                vdo_guest_source_manager.removeGuestSourceData(streamId);
            });

        QObject::connect(g_director_dock, &DirectorDock::tallyChanged,
            [=](const std::string& streamId, int tally) {
                // Tally changed - send scene state for this guest
                UNUSED_PARAMETER(streamId);
                UNUSED_PARAMETER(tally);
            });

        QObject::connect(g_director_dock, &DirectorDock::micToggled,
            [=](const std::string& streamId, bool mute) {
                if (g_vdo_bridge) {
                    g_vdo_bridge->sendMicCommand(streamId, mute ? "true" : "false");
                }
            });

        QObject::connect(g_director_dock, &DirectorDock::blindToggled,
            [=](const std::string& streamId, bool blind) {
                if (g_vdo_bridge) {
                    g_vdo_bridge->sendCameraCommand(streamId, blind);
                }
            });

        QObject::connect(g_director_dock, &DirectorDock::guestKicked,
            [=](const std::string& streamId) {
                if (g_vdo_bridge) {
                    g_vdo_bridge->sendHangupCommand(streamId);
                }
            });

        QObject::connect(g_director_dock, &DirectorDock::guestOnAirToggled,
            [=](const std::string& streamId, bool onAir) {
                if (g_vdo_bridge && g_director_dock) {
                    auto* spin = g_director_dock->findChild<QSpinBox*>("sceneSelectorSpin");
                    if (spin) {
                        g_vdo_bridge->sendAddSceneCommand(streamId, spin->value());
                    }
                }
            });

    }

    // Register the guest source type. This also sets the manager
    // dependencies.
    vdoninja_guest_source_init(g_room_state, g_vdo_bridge);

    // Register the output source type and the all-guests source type
    vdoninja_output_source_init(g_room_state, g_vdo_bridge);

    // Subscribe to OBS scene changed events for automatic tally lights.
    obs_frontend_add_event_callback(onSceneChanged, nullptr);

    return true;
}

void obs_module_unload(void)
{
    // Remove the scene callback first so it cannot fire during teardown.
    obs_frontend_remove_event_callback(onSceneChanged, nullptr);

    // Drop cached guest state. The browser sources belong to the OBS guest
    // sources, and OBS frees those before the module unloads.
    vdo_guest_source_manager.clearState();

    // Remove the dock first. OBS owns the QDockWidget wrapper, and the wrapper
    // owns the DirectorDock widget. obs_frontend_remove_dock deletes both, so
    // do not delete the widget again. The dock may still use the bridge and
    // the room state in its destructor, so keep those alive until now.
    if (g_director_dock) {
        if (g_director_dock_added) {
            obs_frontend_remove_dock("vdoninja_director_dock");
        } else {
            delete g_director_dock;
        }
        g_director_dock = nullptr;
        g_director_dock_added = false;
    }

    // Clean up VdoBridge
    if (g_vdo_bridge) {
        g_vdo_bridge->stopDirector();
        delete g_vdo_bridge;
        g_vdo_bridge = nullptr;
    }

    // Clean up RoomStateManager (unregister save callback first)
    if (g_room_state) {
        g_room_state->unregisterSaveCallback();
        delete g_room_state;
        g_room_state = nullptr;
    }
}
