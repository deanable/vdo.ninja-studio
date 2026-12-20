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

/// Minimal HTTPS GET on top of WinHTTP.
///
/// OBS ships a Qt build with no TLS backend, so every QNetworkAccessManager
/// request fails with "No functional TLS backend was found". WinHTTP uses the
/// Windows TLS stack and needs no extra DLLs.

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
// Keep std::min/std::max usable in this file and in every file that includes it.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <string>

namespace vdoHttp {

/// Convert UTF-8 text to UTF-16.
inline std::wstring toWide(const std::string& text)
{
    if (text.empty()) {
        return std::wstring();
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0) {
        return std::wstring();
    }
    std::wstring wide(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), wide.data(), size);
    return wide;
}

/// Convert UTF-16 text to UTF-8.
inline std::string toNarrow(const std::wstring& text)
{
    if (text.empty()) {
        return std::string();
    }
    const int size =
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) {
        return std::string();
    }
    std::string narrow(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), narrow.data(), size, nullptr, nullptr);
    return narrow;
}

/// Owns one WinHTTP handle and closes it on scope exit.
class Handle {
public:
    explicit Handle(HINTERNET handle = nullptr) : handle_(handle) {}
    ~Handle() { reset(); }

    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    operator HINTERNET() const { return handle_; }
    bool valid() const { return handle_ != nullptr; }

private:
    void reset()
    {
        if (handle_) {
            WinHttpCloseHandle(handle_);
            handle_ = nullptr;
        }
    }

    HINTERNET handle_ = nullptr;
};

/// Send one HTTPS (or HTTP) GET request and read the whole answer.
/// @param url Absolute URL
/// @param body Answer body on success
/// @param error Short reason on failure
/// @param timeoutMs Connect/send/receive timeout
/// @return true when the server answered with a 2xx status
inline bool httpRequest(const wchar_t* method, const std::string& payload, const std::string& url,
                        std::string& body, std::string& error, int timeoutMs)
{
    body.clear();
    error.clear();

    const std::wstring wideUrl = toWide(url);
    if (wideUrl.empty()) {
        error = "empty URL";
        return false;
    }

    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwSchemeLength = static_cast<DWORD>(-1);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(wideUrl.c_str(), static_cast<DWORD>(wideUrl.size()), 0, &parts)) {
        error = "invalid URL";
        return false;
    }

    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    if (parts.dwExtraInfoLength > 0 && parts.lpszExtraInfo != nullptr) {
        path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    }
    const bool secure = (parts.nScheme == INTERNET_SCHEME_HTTPS);

    Handle session(WinHttpOpen(L"vdoninja-studio/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                               WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!session.valid()) {
        error = "WinHttpOpen failed";
        return false;
    }
    WinHttpSetTimeouts(session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);

    Handle connection(WinHttpConnect(session, host.c_str(), parts.nPort, 0));
    if (!connection.valid()) {
        error = "cannot reach " + toNarrow(host);
        return false;
    }

    Handle request(WinHttpOpenRequest(connection, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     secure ? WINHTTP_FLAG_SECURE : 0));
    if (!request.valid()) {
        error = "WinHttpOpenRequest failed";
        return false;
    }

    const wchar_t* headers = payload.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : L"Content-Type: application/json";
    const DWORD headersLength = payload.empty() ? 0 : static_cast<DWORD>(-1);
    LPVOID data = payload.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(payload.data());
    const DWORD dataLength = static_cast<DWORD>(payload.size());
    if (!WinHttpSendRequest(request, headers, headersLength, data, dataLength, dataLength, 0) ||
        !WinHttpReceiveResponse(request, nullptr)) {
        error = "request failed, error " + std::to_string(GetLastError());
        return false;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300) {
        error = "HTTP " + std::to_string(status);
        return false;
    }

    char buffer[4096];
    DWORD read = 0;
    while (WinHttpReadData(request, buffer, sizeof(buffer), &read) && read > 0) {
        body.append(buffer, read);
    }
    return true;
}

/// Send one HTTPS (or HTTP) GET request and read the whole answer.
inline bool httpGet(const std::string& url, std::string& body, std::string& error, int timeoutMs = 5000)
{
    return httpRequest(L"GET", std::string(), url, body, error, timeoutMs);
}

/// Send one POST request with a JSON body and read the whole answer.
inline bool httpPostJson(const std::string& url, const std::string& json, std::string& body,
                         std::string& error, int timeoutMs = 5000)
{
    return httpRequest(L"POST", json, url, body, error, timeoutMs);
}

} // namespace vdoHttp

#endif // _WIN32
