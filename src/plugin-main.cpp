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
    if (!instance || !instance->videoBrowser) {
        return 0;
    }
    return obs_source_get_width(instance->videoBrowser);
}

static uint32_t vdoninja_guest_source_get_height(void* data)
{
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->videoBrowser) {
        return 0;
    }
    return obs_source_get_height(instance->videoBrowser);
}

static void vdoninja_guest_source_video_render(void* data, gs_effect_t* effect)
{
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->videoBrowser) {
        return;
    }
    // Draw the picture of the private browser_source. libobs runs destroy()
    // after the last render, so the pointer stays valid here.
    obs_source_video_render(instance->videoBrowser);
    UNUSED_PARAMETER(effect);
}

static bool vdoninja_guest_source_audio_render(void* data, uint64_t* ts_out, struct obs_source_audio_mix* audio_output, uint32_t mixers, size_t channels, size_t sample_rate)
{
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (!instance || !instance->audioBrowser) {
        return false;
    }
    // Forward audio from the audio browser_source
    obs_source_get_audio_mix(instance->audioBrowser, audio_output);
    return true;
}

// Zero-initialized at namespace scope; fields are set in
// fillGuestSourceInfo() before obs_register_source().
struct obs_source_info vdoninja_guest_source_info;

static obs_properties_t* vdoninja_guest_source_properties(void* unused)
{
    UNUSED_PARAMETER(unused);
    obs_properties_t* props = obs_properties_create();

    // Video stream selector
    obs_properties_add_list(props, "videoStreamId",
        obs_module_text("VdoGuestSource.VideoStream"),
        OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
    // Audio stream selector
    obs_properties_add_list(props, "audioStreamId",
        obs_module_text("VdoGuestSource.AudioStream"),
        OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);

    // Populate both lists from RoomStateManager
    auto guests = vdo_guest_source_manager.getAllGuestData();
    for (const auto& guest : guests) {
        if (!guest.streamId.empty() && !guest.label.empty()) {
            obs_property_list_add_string(obs_properties_get(props, "videoStreamId"),
                guest.label.c_str(), guest.streamId.c_str());
            obs_property_list_add_string(obs_properties_get(props, "audioStreamId"),
                guest.label.c_str(), guest.streamId.c_str());
        }
    }
    // Add "None" option for audio
    obs_property_list_add_string(obs_properties_get(props, "audioStreamId"),
        obs_module_text("VdoGuestSource.None"), "");

    // Codec and bitrate settings
    obs_properties_add_list(props, "codec",
        obs_module_text("VdoGuestSource.Codec"),
        OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
    obs_property_list_add_string(obs_properties_get(props, "codec"), "h264", "h264");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "vp8", "vp8");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "vp9", "vp9");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "av1", "av1");

    obs_properties_add_int(props, "bitrate",
        obs_module_text("VdoGuestSource.Bitrate"),
        500, 20000, 250);

    return props;
}

static void vdoninja_guest_source_update(void* data, obs_data_t* settings)
{
    // Update the existing instance with new settings.
    // The manager's updateInstance handles the browser_source lifecycle.
    auto* instance = static_cast<VdoGuestSourceInstance*>(data);
    if (instance) {
        vdo_guest_source_manager.updateInstance(instance, settings);
    }
}

static void fillGuestSourceInfo()
{
    vdoninja_guest_source_info.id = "vdoninja_guest_source";
    vdoninja_guest_source_info.type = OBS_SOURCE_TYPE_INPUT;
    vdoninja_guest_source_info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
    vdoninja_guest_source_info.get_name = vdoninja_guest_source_get_name;
    vdoninja_guest_source_info.create = vdoninja_guest_source_create;
    vdoninja_guest_source_info.destroy = vdoninja_guest_source_destroy;
    vdoninja_guest_source_info.get_width = vdoninja_guest_source_get_width;
    vdoninja_guest_source_info.get_height = vdoninja_guest_source_get_height;
    vdoninja_guest_source_info.video_render = vdoninja_guest_source_video_render;
    vdoninja_guest_source_info.audio_render = vdoninja_guest_source_audio_render;
    vdoninja_guest_source_info.get_properties = vdoninja_guest_source_properties;
    vdoninja_guest_source_info.update = vdoninja_guest_source_update;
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

    // Register the guest source type
    fillGuestSourceInfo();
    obs_register_source(&vdoninja_guest_source_info);

    // Register the output source type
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