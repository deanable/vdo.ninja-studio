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

#pragma once

#include <obs-module.h>
#include <obs-frontend-api.h>

#include <string>

/// @brief Instance data for the vdoninja_output_source.
///
/// Owns a single private browser_source showing the clean director output
/// (&cleanoutput, no :s solo suffix).
struct VdoOutputSourceInstance {
    std::string roomUrl;        ///< Full director URL with cleanoutput parameter
    std::string browserName;    ///< Private browser_source name
    obs_source_t* source = nullptr;   ///< Parent source that owns this instance
    obs_source_t* browser = nullptr;  ///< Owned browser_source
};

class RoomStateManager;
class VdoBridge;

/// @brief Manager for vdoninja_output_source instances.
class VdoOutputSourceManager {
public:
    VdoOutputSourceManager() = default;
    ~VdoOutputSourceManager() = default;

    VdoOutputSourceManager(const VdoOutputSourceManager&) = delete;
    VdoOutputSourceManager& operator=(const VdoOutputSourceManager&) = delete;

    /// @brief Set the dependencies. Call once from obs_module_load().
    void init(RoomStateManager* roomState, VdoBridge* vdoBridge);

    /// @brief Create the instance data for the output source.
    /// @return Owned instance data, or nullptr when URL cannot be built or browser_source cannot be created.
    VdoOutputSourceInstance* createInstance(obs_data_t* settings, obs_source_t* source);

    /// @brief Release the browser_source and free the instance data.
    /// @param instance Pointer from createInstance(); nullptr is accepted.
    void destroyInstance(VdoOutputSourceInstance* instance);

    /// @brief Update an existing instance with new settings.
    /// @param instance Pointer from createInstance().
    /// @param settings New settings to apply.
    /// @return true if instance was recreated, false if update failed.
    bool updateInstance(VdoOutputSourceInstance* instance, obs_data_t* settings);

private:
    std::string buildDirectorUrl(obs_data_t* settings);
    obs_source_t* createPrivateBrowserSource(const std::string& name, const std::string& url, bool rerouteAudio);

    RoomStateManager* roomState_ = nullptr;
    VdoBridge* vdoBridge_ = nullptr;
};

// Single global instance (defined in VdoOutputSource.cpp)
extern VdoOutputSourceManager vdo_output_source_manager;

// OBS source info - registered in VdoOutputSource.cpp
extern struct obs_source_info vdoninja_output_source_info;

// OBS source info for the amalgamated feed of all guests
extern struct obs_source_info vdoninja_all_guests_source_info;

// Initialize and register the output source type
extern "C" void vdoninja_output_source_init(RoomStateManager* roomState, VdoBridge* vdoBridge);

// Rebuild every output source from the current room and output scene
extern "C" void vdoninja_output_sources_refresh(void);