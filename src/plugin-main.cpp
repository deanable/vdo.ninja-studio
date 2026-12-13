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

/* ---- vdoninja_guest_source placeholder ---- */
static const char* vdoninja_guest_source_get_name(void* unused)
{
    UNUSED_PARAMETER(unused);
    return obs_module_text("VdoGuestSource.Name");
}

static void* vdoninja_guest_source_create(obs_data_t* settings, obs_source_t* source)
{
    UNUSED_PARAMETER(settings);
    UNUSED_PARAMETER(source);
    // Opaque placeholder state — Phase 3 will replace with real implementation
    return new int(0);
}

static void vdoninja_guest_source_destroy(void* data)
{
    if (data) {
        delete static_cast<int*>(data);
    }
}

static struct obs_source_info vdoninja_guest_source_info = {
    .id = "vdoninja_guest_source",
    .type = OBS_SOURCE_TYPE_INPUT,
    .output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO |
                    OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DO_NOT_DUPLICATE,
    .get_name = vdoninja_guest_source_get_name,
    .create = vdoninja_guest_source_create,
    .destroy = vdoninja_guest_source_destroy,
    .video_tick = nullptr,
    .video_render = nullptr,
};

/* ---- OBS Module entry points ---- */
bool obs_module_load(void)
{
    // Initialize RoomStateManager (persistence, event registry)
    g_room_state = new RoomStateManager();
    g_room_state->registerSaveCallback();

    // Create and register DirectorDock (QWidget subclass)
    g_director_dock = new DirectorDock();
    obs_frontend_add_dock_by_id("vdoninja_director_dock", "VDO.Ninja Director",
                                 g_director_dock);

    // Register the guest source type
    obs_register_source(&vdoninja_guest_source_info);

    // Graceful obs-browser detection (D-11)
    if (!obs_get_module("obs-browser")) {
        blog(LOG_WARNING, "[vdoninja-studio] obs-browser module not found. "
            "VDO.Ninja requires obs-browser plugin for browser source functionality. "
            "Plugin will load but guest sources will not function until obs-browser is installed.");
    }

    // Initialize VdoBridge with RoomStateManager for state mutations
    g_vdo_bridge = new VdoBridge(g_room_state);

    // Wire RoomStateManager callbacks to DirectorDock slots for UI updates
    if (g_director_dock && g_room_state) {
        g_room_state->onGuestJoinedCallback = [](const std::string& streamId, const std::string& label) {
            if (g_director_dock) {
                QMetaObject::invokeMethod(g_director_dock, "onGuestJoined",
                    Q_ARG(QString, QString::fromStdString(streamId)),
                    Q_ARG(QString, QString::fromStdString(label)));
            }
        };

        g_room_state->onGuestLeftCallback = [](const std::string& streamId) {
            if (g_director_dock) {
                QMetaObject::invokeMethod(g_director_dock, "onGuestLeft",
                    Q_ARG(QString, QString::fromStdString(streamId)));
            }
        };

        g_room_state->onGuestStateChangedCallback = [](const std::string& streamId, const GuestInfo& info) {
            if (g_director_dock) {
                // Update UI based on state changes
                QMetaObject::invokeMethod(g_director_dock, "onTallyChanged",
                    Q_ARG(QString, QString::fromStdString(streamId)),
                    Q_ARG(int, info.isInProgram ? 2 : 0));

                QMetaObject::invokeMethod(g_director_dock, "onMicToggled",
                    Q_ARG(QString, QString::fromStdString(streamId)),
                    Q_ARG(bool, info.isMuted));

                QMetaObject::invokeMethod(g_director_dock, "onBlindToggled",
                    Q_ARG(QString, QString::fromStdString(streamId)),
                    Q_ARG(bool, info.isBlinded));
            }
        };
    }

    // Wire DirectorDock button clicks to VdoBridge commands
    // These would be triggered by DirectorDock UI actions
    // For now, the DirectorDock.cpp has TODO comments for these connections
    // In a full implementation, we'd connect the DirectorDock's button clicks to VdoBridge methods

    // Subscribe to OBS scene changed events for automatic tally lights
    if (g_vdo_bridge) {
        // TODO: Use proper OBS frontend API for scene changed
        // obs_frontend_add_scene_changed_callback not available in this SDK version
    }

    return true;
}

void obs_module_unload(void)
{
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