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

#include "VdoOutputSource.hpp"
#include "core/RoomStateManager.hpp"
#include "core/VdoUrlBuilder.hpp"

#include <obs-module.h>
#include <QtCore/QSettings>

/// @brief Manager for vdoninja_output_source instances.

void VdoOutputSourceManager::init(RoomStateManager* roomState, VdoBridge* vdoBridge) {
    roomState_ = roomState;
    vdoBridge_ = vdoBridge;
}

VdoOutputSourceInstance* VdoOutputSourceManager::createInstance(obs_data_t* settings, obs_source_t* source) {
    UNUSED_PARAMETER(source);

    // Build the clean director URL
    std::string url = buildDirectorUrl(settings);
    if (url.empty()) {
        blog(LOG_WARNING, "VdoOutputSource: could not build director URL");
        return nullptr;
    }

    // Create private browser_source
    const std::string browserName = "vdo_output_browser";
    obs_source_t* browser = createPrivateBrowserSource(browserName, url, false);
    if (!browser) {
        blog(LOG_WARNING, "VdoOutputSource: browser_source not available");
        return nullptr;
    }

    auto* instance = new VdoOutputSourceInstance();
    instance->roomUrl = url;
    instance->browser = browser;

    blog(LOG_INFO, "VdoOutputSource: created output source with URL %s", url.c_str());
    return instance;
}

void VdoOutputSourceManager::destroyInstance(VdoOutputSourceInstance* instance) {
    if (!instance) return;

    if (instance->browser) {
        obs_data_t* shutdownSettings = obs_data_create();
        obs_data_set_bool(shutdownSettings, "shutdown", true);
        obs_source_update(instance->browser, shutdownSettings);
        obs_data_release(shutdownSettings);
        obs_source_release(instance->browser);
        instance->browser = nullptr;
    }

    blog(LOG_INFO, "VdoOutputSource: destroyed output source");
    delete instance;
}

bool VdoOutputSourceManager::updateInstance(VdoOutputSourceInstance* instance, obs_data_t* settings) {
    if (!instance || !settings) {
        return false;
    }

    std::string newUrl = buildDirectorUrl(settings);
    if (newUrl.empty() || newUrl == instance->roomUrl) {
        return true; // No change needed
    }

    // Shutdown old browser
    if (instance->browser) {
        obs_data_t* shutdownSettings = obs_data_create();
        obs_data_set_bool(shutdownSettings, "shutdown", true);
        obs_source_update(instance->browser, shutdownSettings);
        obs_data_release(shutdownSettings);
        obs_source_release(instance->browser);
        instance->browser = nullptr;
    }

    // Create new browser
    const std::string browserName = "vdo_output_browser";
    obs_source_t* browser = createPrivateBrowserSource(browserName, newUrl, false);
    if (!browser) {
        blog(LOG_WARNING, "VdoOutputSource: browser_source not available");
        return false;
    }

    instance->roomUrl = newUrl;
    instance->browser = browser;

    blog(LOG_INFO, "VdoOutputSource: updated output source URL %s", newUrl.c_str());
    return true;
}

std::string VdoOutputSourceManager::buildDirectorUrl(obs_data_t* settings) {
    QSettings appSettings("VDO.Ninja", "Studio");
    QString serverUrl = appSettings.value("serverUrl", "https://vdo.ninja").toString();

    // Get room name and password from settings or RoomStateManager
    std::string room;
    std::string password;

    const char* roomSetting = obs_data_get_string(settings, "room");
    if (roomSetting && *roomSetting) {
        room = roomSetting;
    } else if (roomState_) {
        room = roomState_->getRoomName();
    }

    const char* passwordSetting = obs_data_get_string(settings, "password");
    if (passwordSetting && *passwordSetting) {
        password = passwordSetting;
    } else if (roomState_) {
        password = roomState_->getPassword();
    }

    if (room.empty()) {
        return "";
    }

    // Get codec and bitrate settings
    std::string codec = "h264";
    int bitrateKbps = 4000;

    const char* c = obs_data_get_string(settings, "codec");
    if (c && *c) {
        codec = c;
    }

    long long b = obs_data_get_int(settings, "bitrate");
    if (b > 0) {
        bitrateKbps = static_cast<int>(b);
    }

    // Build director URL with cleanoutput flag (no :s solo suffix)
    std::string url = vdoUrl::buildDirectorUrl(serverUrl.toStdString(), room, password,
                                               bitrateKbps, codec, true /*cleanOutput*/);
    return url;
}

obs_source_t* VdoOutputSourceManager::createPrivateBrowserSource(const std::string& name, const std::string& url, bool rerouteAudio) {
    obs_data_t* props = obs_data_create();
    obs_data_set_string(props, "url", url.c_str());
    obs_data_set_bool(props, "is_local_file", false);
    obs_data_set_bool(props, "reroute_audio", rerouteAudio);
    obs_data_set_bool(props, "shutdown", false);

    obs_source_t* browser = obs_source_create_private("browser_source", name.c_str(), props);
    obs_data_release(props);

    return browser;
}

// Single global instance
static VdoOutputSourceManager vdo_output_source_manager;

// OBS source info - registered in plugin-main.cpp
extern struct obs_source_info vdoninja_output_source_info;

static const char* vdoninja_output_source_get_name(void* unused) {
    UNUSED_PARAMETER(unused);
    return obs_module_text("VdoOutputSource.Name");
}

static void* vdoninja_output_source_create(obs_data_t* settings, obs_source_t* source) {
    return vdo_output_source_manager.createInstance(settings, source);
}

static void vdoninja_output_source_destroy(void* data) {
    vdo_output_source_manager.destroyInstance(static_cast<VdoOutputSourceInstance*>(data));
}

static uint32_t vdoninja_output_source_get_width(void* data) {
    auto* instance = static_cast<VdoOutputSourceInstance*>(data);
    if (!instance || !instance->browser) {
        return 0;
    }
    return obs_source_get_width(instance->browser);
}

static uint32_t vdoninja_output_source_get_height(void* data) {
    auto* instance = static_cast<VdoOutputSourceInstance*>(data);
    if (!instance || !instance->browser) {
        return 0;
    }
    return obs_source_get_height(instance->browser);
}

static void vdoninja_output_source_video_render(void* data, gs_effect_t* effect) {
    auto* instance = static_cast<VdoOutputSourceInstance*>(data);
    if (!instance || !instance->browser) {
        return;
    }
    obs_source_video_render(instance->browser);
    UNUSED_PARAMETER(effect);
}

static bool vdoninja_output_source_audio_render(void* data, uint64_t* ts_out, struct obs_source_audio_mix* audio_output, uint32_t mixers, size_t channels, size_t sample_rate)
{
    auto* instance = static_cast<VdoOutputSourceInstance*>(data);
    if (!instance || !instance->browser) {
        return false;
    }
    obs_source_get_audio_mix(instance->browser, audio_output);
    return true;
}

static obs_properties_t* vdoninja_output_source_properties(void* unused) {
    UNUSED_PARAMETER(unused);
    obs_properties_t* props = obs_properties_create();

    // Room name
    obs_properties_add_text(props, "room",
        obs_module_text("VdoOutputSource.Room"),
        OBS_TEXT_DEFAULT);

    // Password
    obs_properties_add_text(props, "password",
        obs_module_text("VdoOutputSource.Password"),
        OBS_TEXT_PASSWORD);

    // Codec selector
    obs_properties_add_list(props, "codec",
        obs_module_text("VdoOutputSource.Codec"),
        OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
    obs_property_list_add_string(obs_properties_get(props, "codec"), "h264", "h264");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "vp8", "vp8");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "vp9", "vp9");
    obs_property_list_add_string(obs_properties_get(props, "codec"), "av1", "av1");

    // Bitrate
    obs_properties_add_int(props, "bitrate",
        obs_module_text("VdoOutputSource.Bitrate"),
        500, 20000, 250);

    return props;
}

static void vdoninja_output_source_update(void* data, obs_data_t* settings) {
    auto* instance = static_cast<VdoOutputSourceInstance*>(data);
    if (instance) {
        vdo_output_source_manager.updateInstance(instance, settings);
    }
}

static void fillOutputSourceInfo() {
    vdoninja_output_source_info.id = "vdoninja_output_source";
    vdoninja_output_source_info.type = OBS_SOURCE_TYPE_INPUT;
    vdoninja_output_source_info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
    vdoninja_output_source_info.get_name = vdoninja_output_source_get_name;
    vdoninja_output_source_info.create = vdoninja_output_source_create;
    vdoninja_output_source_info.destroy = vdoninja_output_source_destroy;
    vdoninja_output_source_info.get_width = vdoninja_output_source_get_width;
    vdoninja_output_source_info.get_height = vdoninja_output_source_get_height;
    vdoninja_output_source_info.video_render = vdoninja_output_source_video_render;
    vdoninja_output_source_info.audio_render = vdoninja_output_source_audio_render;
    vdoninja_output_source_info.get_properties = vdoninja_output_source_properties;
    vdoninja_output_source_info.update = vdoninja_output_source_update;
}

// Expose the fill function and manager for plugin-main.cpp
extern "C" void vdoninja_output_source_init(RoomStateManager* roomState, VdoBridge* vdoBridge) {
    vdo_output_source_manager.init(roomState, vdoBridge);
    fillOutputSourceInfo();
    obs_register_source(&vdoninja_output_source_info);
}

struct obs_source_info vdoninja_output_source_info;