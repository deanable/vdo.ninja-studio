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
#include <mutex>
#include <string>
#include <map>
#include <vector>

struct VdoGuestSourceData {
    std::string streamId;        // VDO.Ninja stream ID
    std::string label;           // Guest label
    bool mute = false;           // Mic mute state
    bool blind = false;          // Video blind state
    int tally = 0;               // Tally light (0=off, 1=green, 2=red)
    float bitrate = 128.0f;      // Current bitrate (kbps)
    float packetLoss = 0.0f;     // Packet loss %
    std::string resolution;      // Video resolution
    bool hasPrivateSource = false; // Whether we have a private browser_source
    obs_source_t* privateSource = nullptr; // Private browser_source instance
};

class VdoGuestSourceManager {
    static VdoGuestSourceManager& getInstance();

public:
    ~VdoGuestSourceManager();
    void createGuestSource(obs_data_t* settings, obs_source_t* source);
    void destroyGuestSource(obs_source_t* source);
    VdoGuestSourceData getGuestData(const std::string& streamId) const;
    std::vector<VdoGuestSourceData> getAllGuestData() const;
    void updateGuestData(const VdoGuestSourceData& data);
    obs_source_t* getPrivateSource(const std::string& streamId);

private:
    VdoGuestSourceManager();
    mutable std::mutex mutex;
    std::map<std::string, VdoGuestSourceData> guests;
};

extern VdoGuestSourceManager& vdo_guest_source_manager;
extern struct obs_source_info vdoninja_guest_source_info;