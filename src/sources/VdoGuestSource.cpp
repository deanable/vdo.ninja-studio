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

#include "sources/VdoGuestSource.hpp"

struct VdoGuestSourceData {
    int dummy = 0;
};

static const char *vdoninja_guest_source_get_name(void *unused)
{
    UNUSED_PARAMETER(unused);
    return obs_module_text("VdoGuestSource.Name");
}

static void *vdoninja_guest_source_create(obs_data_t *settings, obs_source_t *source)
{
    UNUSED_PARAMETER(settings);
    UNUSED_PARAMETER(source);
    // Opaque placeholder state — Phase 3 will replace with real implementation
    return new VdoGuestSourceData();
}

static void vdoninja_guest_source_destroy(void *data)
{
    if (data) {
        delete static_cast<VdoGuestSourceData *>(data);
    }
}

struct obs_source_info vdoninja_guest_source_info = {
    .id = "vdoninja_guest_source",
    .type = OBS_SOURCE_TYPE_INPUT,
    .output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO |
                    OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DO_NOT_DUPLICATE,
    .get_name = vdoninja_guest_source_get_name,
    .create = vdoninja_guest_source_create,
    .destroy = vdoninja_guest_source_destroy,
    .get_properties = nullptr,
    .video_render = nullptr,
    .video_tick = nullptr,
    .audio_render = nullptr,
    .enum_active_sources = nullptr,
    .source_audio_mixers = nullptr,
};