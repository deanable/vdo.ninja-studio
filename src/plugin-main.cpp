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
#include <util/dstr.h>

#include <QtWidgets/QWidget>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>

#include "core/RoomStateManager.hpp"
#include "core/VdoBridge.hpp"
#include "ui/DirectorDock.hpp"
#include "sources/VdoGuestSource.hpp"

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

} // namespace

static const char* vdoninja_guest_source_get_name(void* unused)
{
    UNUSED_PARAMETER(unused);
    return obs_module_text("VdoGuestSource.Name");
}

static void* vdoninja_guest_source_create(obs_data_t* settings, obs_source_t* source)
{
    // The manager extracts the streamId from settings or the source name.
    // It returns the instance data, which OBS keeps until destroy().
    return vdo_guest_source_manager.createInstance(settings, source);
}

static void vdoninja_guest_source_destroy(void* data)
{
    vdo_guest_source_manager.destroyInstance(static_cast<VdoGuestSourceInstance*>(data));
}

static uint32_t vdoninja_guest_source_get_width(void* data)
{
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->browser) {
        return 0;
    }
    return obs_source_get_width(instance->browser);
}

static uint32_t vdoninja_guest_source_get_height(void* data)
{
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->browser) {
        return 0;
    }
    return obs_source_get_height(instance->browser);
}

static void vdoninja_guest_source_video_render(void* data, gs_effect_t* effect)
{
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->browser) {
        return;
    }
    // Draw the picture of the private browser_source. libobs runs destroy()
    // after the last render, so the pointer stays valid here.
    obs_source_video_render(instance->browser);
    UNUSED_PARAMETER(effect);
}

// Zero-initialized at namespace scope; fields are set in
// fillGuestSourceInfo() before obs_register_source().
struct obs_source_info vdoninja_guest_source_info;

static void fillGuestSourceInfo()
{
    vdoninja_guest_source_info.id = "vdoninja_guest_source";
    vdoninja_guest_source_info.type = OBS_SOURCE_TYPE_INPUT;
    vdoninja_guest_source_info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_DO_NOT_DUPLICATE;
    vdoninja_guest_source_info.get_name = vdoninja_guest_source_get_name;
    vdoninja_guest_source_info.create = vdoninja_guest_source_create;
    vdoninja_guest_source_info.destroy = vdoninja_guest_source_destroy;
    vdoninja_guest_source_info.get_width = vdoninja_guest_source_get_width;
    vdoninja_guest_source_info.get_height = vdoninja_guest_source_get_height;
    vdoninja_guest_source_info.video_render = vdoninja_guest_source_video_render;
}

// Handle scene changed events: refresh guest tally lights based on
// whether the guest's browser source is showing.
static void onSceneChanged(enum obs_frontend_event event, void* /*param*/) {
    if (event != OBS_FRONTEND_EVENT_SCENE_CHANGED) {
        return;
    }

    // Read the showing state inside the visit, then update outside it, so the
    // manager lock is never held while calling back into the manager.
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
    obs_frontend_add_dock_by_id("vdoninja_director_dock", "VDO.Ninja Director",
                                 g_director_dock);

    // Initialize VdoBridge with RoomStateManager for state mutations
    g_vdo_bridge = new VdoBridge(g_room_state);

    // The manager is a single global instance (defined in VdoGuestSource.cpp).
    vdo_guest_source_manager.init(g_room_state, g_vdo_bridge);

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
        // Connect Start Room button to VdoBridge startDirector
        QObject::connect(g_director_dock, &DirectorDock::guestJoined,
            [=](const std::string& streamId, const std::string& label) {
                UNUSED_PARAMETER(label);
                // Guest joined - could send initial config if needed
            });

        QObject::connect(g_director_dock, &DirectorDock::guestLeft,
            [=](const std::string& streamId) {
                // Guest left - cleanup handled by RoomStateManager
                UNUSED_PARAMETER(streamId);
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

    }

    // Register the guest source type
    fillGuestSourceInfo();
    obs_register_source(&vdoninja_guest_source_info);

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

    // Clean up dock
    if (g_director_dock) {
        obs_frontend_remove_dock("vdoninja_director_dock");
        delete g_director_dock;
        g_director_dock = nullptr;
    }
}