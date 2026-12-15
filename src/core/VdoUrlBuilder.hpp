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

namespace vdoUrl {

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
/// VDO.Ninja solo-view links always tag the stream id with a literal `:s`
/// suffix (e.g. `view=<id>:s`); the web app strips it before matching the
/// active stream. Appending it here (after percent-encoding, so the colon
/// survives intact) keeps the URL in the same form the web app generates.
/// Example: https://vdo.ninja/?view=<streamId>:s&room=<room>&solo&label=<label>&cleanoutput&bitrate=<kbps>&codec=<codec>
inline std::string buildSoloViewUrl(const std::string& hostUrl,
                                    const std::string& streamId,
                                    const std::string& label,
                                    const std::string& room,
                                    const std::string& password,
                                    int bitrateKbps,
                                    const std::string& codec) {
    std::string url = normalizeHostUrl(hostUrl) + "/?view=" + encodeQueryValue(streamId) + ":s" +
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
