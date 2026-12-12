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

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("vdoninja-studio", "en-US")

extern "C" bool obs_module_load(void);
extern "C" void obs_module_unload(void);

static QWidget *g_director_dock = nullptr;

/* ---- DirectorDock placeholder (QWidget, not QDockWidget) ---- */
class DirectorDock : public QWidget {
public:
    explicit DirectorDock(QWidget *parent = nullptr) : QWidget(parent) {
        setWindowTitle(QObject::tr("VDO.Ninja Director"));
        auto *layout = new QVBoxLayout(this);
        auto *label = new QLabel("VDO.Ninja Director Dock - Placeholder", this);
        label->setAlignment(Qt::AlignCenter);
        layout->addWidget(label);
        setLayout(layout);
    }
};

/* ---- vdoninja_guest_source placeholder ---- */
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
    return new int(0);
}

static void vdoninja_guest_source_destroy(void *data)
{
    if (data) {
        delete static_cast<int *>(data);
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

    return true;
}

void obs_module_unload(void)
{
    // Clean up dock (obs_frontend_remove_dock takes the dock id, not the widget)
    if (g_director_dock) {
        obs_frontend_remove_dock("vdoninja_director_dock");
        delete g_director_dock;
        g_director_dock = nullptr;
    }
}