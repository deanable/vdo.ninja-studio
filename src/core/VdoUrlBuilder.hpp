/*
VDO.Ninja Studio
Copyright (C) 2025 Wednesday Solutions <hello@wednesday.is>

This program is free software; you can redistribute it and/or modify
it under the terms of the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program. If not, see <https://www.gnu.org/licenses/>.
*/

#pragma once

#include <string>
#include <vector>

namespace vdoUrl {

/// One element of a VDO.Ninja layout. Positions are percent of the canvas.
struct LayoutElement {
    double x = 0;        ///< Left edge, percent
    double y = 0;        ///< Top edge, percent
    double w = 100;      ///< Width, percent
    double h = 100;      ///< Height, percent
    int slot = 0;        ///< Zero-based guest slot
    int z = 0;           ///< Stack order (0 = bottom)
    bool cover = false;  ///< Crop the video to fill the box
};

/// The eight default layouts of the VDO.Ninja mixer, in order. Layout 0 is the
/// automatic layout and is not in this list.
inline const std::vector<std::vector<LayoutElement>>& defaultLayouts() {
    static const std::vector<std::vector<LayoutElement>> layouts = {
        // 1: single guest, slot 1
        {{0, 0, 100, 100, 0, 0, false}},
        // 2: single guest, slot 2
        {{0, 0, 100, 100, 1, 0, false}},
        // 3: single guest, slot 3
        {{0, 0, 100, 100, 2, 0, false}},
        // 4: single guest, slot 4
        {{0, 0, 100, 100, 3, 0, false}},
        // 5: two guests side by side
        {{0, 0, 50, 100, 0, 0, false}, {50, 0, 50, 100, 1, 0, false}},
        // 6: picture in picture
        {{0, 0, 100, 100, 1, 0, false}, {70, 70, 30, 30, 0, 1, true}},
        // 7: 2 x 2 grid
        {{0, 0, 50, 50, 0, 0, true}, {50, 0, 50, 50, 1, 0, true},
         {0, 50, 50, 50, 2, 0, true}, {50, 50, 50, 50, 3, 0, true}},
        // 8: one big guest, three small guests
        {{0, 16.667, 66.667, 66.667, 0, 0, true},
         {66.667, 0, 33.333, 33.333, 1, 0, true},
         {66.667, 33.333, 33.333, 33.333, 2, 0, true},
         {66.667, 66.667, 33.333, 33.333, 3, 0, true}},
    };
    return layouts;
}

/// Format a layout number without trailing zeros.
inline std::string formatLayoutNumber(double value) {
    std::string text = std::to_string(value);
    const size_t dot = text.find('.');
    if (dot != std::string::npos) {
        while (!text.empty() && text.back() == '0') {
            text.pop_back();
        }
        if (!text.empty() && text.back() == '.') {
            text.pop_back();
        }
    }
    return text.empty() ? "0" : text;
}

/// The default layouts as a JSON array, for the VDO.Ninja `layouts` parameter.
inline std::string defaultLayoutsJson() {
    std::string out = "[";
    const auto& layouts = defaultLayouts();
    for (size_t i = 0; i < layouts.size(); ++i) {
        if (i > 0) {
            out += ",";
        }
        out += "[";
        for (size_t j = 0; j < layouts[i].size(); ++j) {
            const LayoutElement& e = layouts[i][j];
            if (j > 0) {
                out += ",";
            }
            out += "{\"x\":" + formatLayoutNumber(e.x) +
                   ",\"y\":" + formatLayoutNumber(e.y) +
                   ",\"w\":" + formatLayoutNumber(e.w) +
                   ",\"h\":" + formatLayoutNumber(e.h) +
                   ",\"slot\":" + std::to_string(e.slot);
            if (e.z != 0) {
                out += ",\"z\":" + std::to_string(e.z);
            }
            if (e.cover) {
                out += ",\"c\":true";
            }
            out += "}";
        }
        out += "]";
    }
    out += "]";
    return out;
}

/// Percent-encode a query value (RFC 3986 query-safe subset).
inline std::string encodeQueryValue(const std::string& value) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : value) {
        bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                    c == '.' || c == '~';
        if (safe) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

/// Make a name safe for VDO.Ninja.
/// VDO.Ninja accepts only letters and digits in a room name or stream ID and
/// replaces every other character with an underscore. Doing the same here keeps
/// the guest link, the director link and the view URLs on one room name.
/// Example: "My Room!" -> "My_Room_"
inline std::string sanitizeRoomName(const std::string& name) {
    std::string out = name;
    for (char& c : out) {
        const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9');
        if (!safe) {
            c = '_';
        }
    }
    return out;
}

/// Normalize a host URL: strip trailing slashes, add a scheme if missing.
inline std::string normalizeHostUrl(const std::string& hostUrl) {
    std::string h = hostUrl;
    while (!h.empty() && h.back() == '/') {
        h.pop_back();
    }
    if (h.find("://") == std::string::npos) {
        h = "https://" + h;
    }
    return h;
}

/// Build the Director page URL (legacy overload without codec/bitrate).
/// Example: https://vdo.ninja/?director=<room>&password=<pass>&cleanoutput&api=<key>
/// When apiKey is empty the URL has no API parameter, so it opens a normal
/// Director page (a co-director link).
inline std::string buildDirectorUrl(const std::string& hostUrl,
                                    const std::string& roomName,
                                    const std::string& password,
                                    const std::string& apiKey) {
    std::string url = normalizeHostUrl(hostUrl) + "/?director=" +
                      encodeQueryValue(sanitizeRoomName(roomName));
    if (!password.empty()) {
        url += "&password=" + encodeQueryValue(password);
    }
    url += "&cleanoutput";
    if (!apiKey.empty()) {
        url += "&api=" + encodeQueryValue(apiKey);
    }
    // Slots give each guest a layout position, and the layouts parameter lets
    // the remote API switch between the default mixer layouts.
    url += "&slotmode=1&layouts=" + encodeQueryValue(defaultLayoutsJson());
    return url;
}

/// Build the Director page URL with codec, bitrate, and cleanoutput options.
/// Example: https://vdo.ninja/?director=<room>&password=<pass>&cleanoutput&bitrate=<kbps>&codec=<codec>
inline std::string buildDirectorUrl(const std::string& hostUrl,
                                    const std::string& roomName,
                                    const std::string& password,
                                    int bitrateKbps,
                                    const std::string& codec,
                                    bool cleanOutput = true) {
    std::string url = normalizeHostUrl(hostUrl) + "/?director=" +
                      encodeQueryValue(sanitizeRoomName(roomName));
    if (!password.empty()) {
        url += "&password=" + encodeQueryValue(password);
    }
    if (cleanOutput) {
        url += "&cleanoutput";
    }
    url += "&bitrate=" + std::to_string(bitrateKbps);
    if (!codec.empty()) {
        url += "&codec=" + encodeQueryValue(codec);
    }
    return url;
}

/// Build a room scene URL that shows every guest together as one video mix.
/// Use this for the output feed. The director URL opens the control room, so
/// it must not be used for the output feed.
/// `scene=0` adds every guest in the room automatically. `scene=1..8` shows only the
/// guests the director added to that scene.
/// Example: https://vdo.ninja/?scene=0&room=<room>&password=<pass>&cleanoutput&bitrate=<kbps>&codec=<codec>
inline std::string buildSceneUrl(const std::string& hostUrl,
                                 const std::string& roomName,
                                 const std::string& password,
                                 int bitrateKbps,
                                 const std::string& codec,
                                 bool cleanOutput = true,
                                 int scene = 0) {
    std::string url = normalizeHostUrl(hostUrl) + "/?scene=" + std::to_string(scene) + "&room=" +
                      encodeQueryValue(sanitizeRoomName(roomName));
    if (!password.empty()) {
        url += "&password=" + encodeQueryValue(password);
    }
    if (cleanOutput) {
        url += "&cleanoutput";
    }
    url += "&bitrate=" + std::to_string(bitrateKbps);
    if (!codec.empty()) {
        url += "&codec=" + encodeQueryValue(codec);
    }
    return url;
}

/// Build a guest (participant) invite URL for a room.
/// Example: https://vdo.ninja/?room=<room>&password=<pass>&label=<name>&push=<id>
/// @param name Optional display name for the guest
/// @param pushId Optional stream ID the guest must publish under. A fixed ID
///        lets a vdoninja_guest_source with view=<pushId> find the guest.
inline std::string buildGuestInviteUrl(const std::string& hostUrl,
                                       const std::string& roomName,
                                       const std::string& password,
                                       const std::string& name = std::string(),
                                       const std::string& pushId = std::string()) {
    std::string url = normalizeHostUrl(hostUrl) + "/?room=" +
                      encodeQueryValue(sanitizeRoomName(roomName));
    if (!password.empty()) {
        url += "&password=" + encodeQueryValue(password);
    }
    if (!name.empty()) {
        url += "&label=" + encodeQueryValue(name);
    }
    if (!pushId.empty()) {
        url += "&push=" + encodeQueryValue(sanitizeRoomName(pushId));
    }
    return url;
}

/// Build a solo (view) URL for a guest stream.
/// Do NOT add a suffix to the stream id: VDO.Ninja reads `:s` as "screen
/// share only" and then shows no camera video.
/// Example: https://vdo.ninja/?view=<streamId>&room=<room>&solo&label=<label>&cleanoutput&bitrate=<kbps>&codec=<codec>
inline std::string buildSoloViewUrl(const std::string& hostUrl,
                                    const std::string& streamId,
                                    const std::string& label,
                                    const std::string& room,
                                    const std::string& password,
                                    int bitrateKbps,
                                    const std::string& codec,
                                    bool includeAudio = true) {
    std::string url = normalizeHostUrl(hostUrl) + "/?view=" + encodeQueryValue(streamId) +
                      "&room=" + encodeQueryValue(sanitizeRoomName(room));
    if (!password.empty()) {
        url += "&password=" + encodeQueryValue(password);
    }
    url += "&solo";
    if (!label.empty()) {
        url += "&label=" + encodeQueryValue(label);
    }
    url += "&cleanoutput&bitrate=" + std::to_string(bitrateKbps);
    if (!codec.empty()) {
        url += "&codec=" + encodeQueryValue(codec);
    }
    if (!includeAudio) {
        url += "&noaudio";
    }
    return url;
}

/// Mask a URL for logging: replace password and api values with "***".
/// Works whether those parameters are the first, middle or last parameter.
inline std::string maskUrlForLog(const std::string& url) {
    std::string result = url;
    size_t pos = result.find("password=");
    if (pos != std::string::npos) {
        size_t start = pos + std::string("password=").size();
        size_t end = result.find('&', start);
        if (end == std::string::npos) {
            end = result.size();
        }
        result.replace(start, end - start, "***");
    }
    pos = result.find("api=");
    if (pos != std::string::npos) {
        size_t start = pos + std::string("api=").size();
        size_t end = result.find('&', start);
        if (end == std::string::npos) {
            end = result.size();
        }
        result.replace(start, end - start, "***");
    }
    return result;
}

} // namespace vdoUrl
