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
with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "core/LocalBridgeServer.hpp"

#include <obs-module.h>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace {

constexpr size_t kMaxHeaderBytes = 16 * 1024;
constexpr size_t kMaxBodyBytes = 16 * 1024;
constexpr size_t kMaxQueuedEvents = 100;
constexpr size_t kMaxQueuedCommands = 200;
constexpr uintptr_t kNoSocket = ~static_cast<uintptr_t>(0);
constexpr DWORD kSocketTimeoutMs = 500;
constexpr long kSelectTimeoutUs = 100 * 1000;

std::string lowerCopy(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

void sendAll(SOCKET socket, const std::string& text) {
    size_t sent = 0;
    while (sent < text.size()) {
        const int chunk = send(socket, text.data() + sent,
                               static_cast<int>(text.size() - sent), 0);
        if (chunk <= 0) {
            return;
        }
        sent += static_cast<size_t>(chunk);
    }
}

std::string makeResponse(int code, const char* status, const std::string& contentType,
                         const std::string& body) {
    return "HTTP/1.1 " + std::to_string(code) + " " + status + "\r\n" +
           "Content-Type: " + contentType + "\r\n" +
           "Content-Length: " + std::to_string(body.size()) + "\r\n" +
           "Cache-Control: no-store\r\n" +
           "Connection: close\r\n\r\n" + body;
}

std::string randomToken() {
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[16] = {};
    if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        // Fall back to a non-cryptographic value only to keep the bridge up.
        for (size_t i = 0; i < sizeof(bytes); ++i) {
            bytes[i] = static_cast<unsigned char>(rand() & 0xFF);
        }
    }
    std::string token;
    token.reserve(32);
    for (unsigned char b : bytes) {
        token += hex[b >> 4];
        token += hex[b & 0x0F];
    }
    return token;
}

// Find a query value in "key=value&key2=value2".
std::string queryValue(const std::string& query, const std::string& key) {
    size_t pos = 0;
    while (pos <= query.size()) {
        const size_t end = query.find('&', pos);
        const std::string pair = query.substr(pos, end == std::string::npos ? end : end - pos);
        const size_t eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == key) {
            return pair.substr(eq + 1);
        }
        if (end == std::string::npos) {
            break;
        }
        pos = end + 1;
    }
    return {};
}

} // namespace

LocalBridgeServer::~LocalBridgeServer() {
    stop();
}

std::string LocalBridgeServer::pageUrl() const {
    if (port_ == 0 || token_.empty()) {
        return {};
    }
    return "http://127.0.0.1:" + std::to_string(port_) + "/bridge?token=" + token_;
}

bool LocalBridgeServer::start(const std::string& iframeUrl) {
    stop();
    if (iframeUrl.empty()) {
        return false;
    }

    WSADATA wsa = {};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        blog(LOG_WARNING, "[LocalBridgeServer] WSAStartup failed");
        return false;
    }

    token_ = randomToken();

    const std::string urlJson = nlohmann::json(iframeUrl).dump();
    const std::string tokenJson = nlohmann::json(token_).dump();
    page_ =
        "<!doctype html><html><head><meta charset=\"utf-8\">"
        "<style>html,body{margin:0;padding:0;width:100%;height:100%;overflow:hidden;"
        "background:#000}iframe{width:100%;height:100%;border:0;display:block}</style>"
        "</head><body><iframe id=\"vdo\" allow=\"camera; microphone; autoplay; "
        "display-capture; fullscreen; clipboard-read; clipboard-write\"></iframe>"
        "<script>(function(){"
        "var token=" + tokenJson + ";"
        "var iframeUrl=" + urlJson + ";"
        "var frame=document.getElementById('vdo');"
        "var origin=new URL(iframeUrl).origin;"
        "frame.src=iframeUrl;"
        "function post(path, body){"
        "try{fetch(path+'?token='+encodeURIComponent(token),{method:'POST',"
        "headers:{'Content-Type':'text/plain'},body:JSON.stringify(body)}).catch(function(){});}"
        "catch(e){}}"
        "window.addEventListener('message',function(e){"
        "if(e.source!==frame.contentWindow)return;"
        "if(e.origin!==origin)return;"
        "var d=e.data;if(!d||typeof d!=='object')return;"
        "var keys=Object.keys(d).join(' ').toLowerCase();"
        "var action=String(d.action||'').toLowerCase();"
        "var isChat=('gotChat' in d)||('chat' in d)||keys.indexOf('chat')>=0||"
        "action.indexOf('chat')>=0;"
        "var isHand=('gotHand' in d)||keys.indexOf('hand')>=0||"
        "action.indexOf('hand')>=0;"
        "if(!isChat&&!isHand)return;"
        "post('/event',d);"
        "});"
        "var polling=false;"
        "setInterval(function(){if(polling)return;polling=true;"
        "fetch('/poll?token='+encodeURIComponent(token),{cache:'no-store'})"
        ".then(function(r){return r.ok?r.json():[];})"
        ".then(function(cmds){polling=false;if(!Array.isArray(cmds))return;"
        "for(var i=0;i<cmds.length;i++){"
        "try{frame.contentWindow.postMessage(cmds[i],origin);}"
        "catch(err){try{frame.contentWindow.postMessage(cmds[i],'*');}catch(e2){}}"
        "}}).catch(function(){polling=false;});"
        "},250);"
        "})();</script></body></html>";

    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        blog(LOG_WARNING, "[LocalBridgeServer] socket() failed: %d", WSAGetLastError());
        WSACleanup();
        return false;
    }

    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_port = htons(0);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    if (bind(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        blog(LOG_WARNING, "[LocalBridgeServer] bind() failed: %d", WSAGetLastError());
        closesocket(sock);
        WSACleanup();
        return false;
    }
    int addressLength = sizeof(address);
    if (getsockname(sock, reinterpret_cast<sockaddr*>(&address), &addressLength) != 0) {
        blog(LOG_WARNING, "[LocalBridgeServer] getsockname() failed: %d", WSAGetLastError());
        closesocket(sock);
        WSACleanup();
        return false;
    }
    port_ = ntohs(address.sin_port);
    if (listen(sock, 8) != 0) {
        blog(LOG_WARNING, "[LocalBridgeServer] listen() failed: %d", WSAGetLastError());
        closesocket(sock);
        WSACleanup();
        port_ = 0;
        token_.clear();
        page_.clear();
        return false;
    }

    {
        std::lock_guard<std::mutex> guard(lock_);
        commands_.clear();
        events_.clear();
    }
    listenSocket_ = static_cast<uintptr_t>(sock);
    running_ = true;
    thread_ = std::thread([this]() { run(); });
    blog(LOG_INFO, "[LocalBridgeServer] listening on 127.0.0.1:%u", static_cast<unsigned>(port_));
    return true;
}

void LocalBridgeServer::stop() {
    const bool wasRunning = running_.exchange(false);
    const bool hadSocket = listenSocket_ != kNoSocket;
    if (hadSocket) {
        closesocket(static_cast<SOCKET>(listenSocket_));
        listenSocket_ = kNoSocket;
    }
    if (wasRunning) {
        // Wake a request that is blocked in recv() so join() is quick.
        {
            std::lock_guard<std::mutex> guard(lock_);
            if (clientSocket_ != kNoSocket) {
                shutdown(static_cast<SOCKET>(clientSocket_), SD_BOTH);
            }
        }
        if (thread_.joinable()) {
            thread_.join();
        }
    }
    {
        std::lock_guard<std::mutex> guard(lock_);
        clientSocket_ = kNoSocket;
        commands_.clear();
        events_.clear();
    }
    port_ = 0;
    token_.clear();
    page_.clear();
    if (wasRunning || hadSocket) {
        WSACleanup();
    }
}

void LocalBridgeServer::run() {
    const SOCKET listenSock = static_cast<SOCKET>(listenSocket_);
    while (running_.load()) {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSock, &readSet);
        timeval timeout = {};
        timeout.tv_usec = kSelectTimeoutUs;
        const int ready = select(0, &readSet, nullptr, nullptr, &timeout);
        if (ready <= 0) {
            continue;
        }
        sockaddr_in clientAddress = {};
        int clientLength = sizeof(clientAddress);
        SOCKET client = accept(listenSock, reinterpret_cast<sockaddr*>(&clientAddress),
                               &clientLength);
        if (client == INVALID_SOCKET) {
            continue;
        }
        if (!running_.load()) {
            closesocket(client);
            break;
        }
        {
            std::lock_guard<std::mutex> guard(lock_);
            clientSocket_ = static_cast<uintptr_t>(client);
        }
        handleClient(static_cast<uintptr_t>(client));
        {
            std::lock_guard<std::mutex> guard(lock_);
            clientSocket_ = kNoSocket;
            closesocket(client);
        }
    }
}

void LocalBridgeServer::handleClient(uintptr_t clientSocket) {
    const SOCKET client = static_cast<SOCKET>(clientSocket);
    DWORD timeoutMs = kSocketTimeoutMs;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs),
               sizeof(timeoutMs));
    setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs),
               sizeof(timeoutMs));

    std::string request;
    request.reserve(2048);
    char buffer[4096];
    size_t headerEnd = std::string::npos;
    while (request.size() < kMaxHeaderBytes) {
        const int got = recv(client, buffer, sizeof(buffer), 0);
        if (got <= 0) {
            break;
        }
        request.append(buffer, static_cast<size_t>(got));
        headerEnd = request.find("\r\n\r\n");
        if (headerEnd != std::string::npos) {
            break;
        }
    }
    if (headerEnd == std::string::npos) {
        return;
    }

    const size_t lineEnd = request.find("\r\n");
    const std::string requestLine = request.substr(0, lineEnd);
    const size_t firstSpace = requestLine.find(' ');
    const size_t secondSpace = firstSpace == std::string::npos
                                   ? std::string::npos
                                   : requestLine.find(' ', firstSpace + 1);
    if (firstSpace == std::string::npos || secondSpace == std::string::npos) {
        return;
    }
    const std::string method = requestLine.substr(0, firstSpace);
    const std::string target = requestLine.substr(firstSpace + 1, secondSpace - firstSpace - 1);
    const std::string headers = request.substr(lineEnd + 2, headerEnd - (lineEnd + 2));

    size_t bodyStart = headerEnd + 4;
    size_t contentLength = 0;
    {
        const std::string lowerHeaders = lowerCopy(headers);
        const size_t pos = lowerHeaders.find("content-length:");
        if (pos != std::string::npos) {
            size_t valueStart = pos + std::strlen("content-length:");
            while (valueStart < lowerHeaders.size() &&
                   (lowerHeaders[valueStart] == ' ' || lowerHeaders[valueStart] == '\t')) {
                ++valueStart;
            }
            size_t valueEnd = valueStart;
            while (valueEnd < lowerHeaders.size() &&
                   std::isdigit(static_cast<unsigned char>(lowerHeaders[valueEnd]))) {
                ++valueEnd;
            }
            try {
                contentLength = static_cast<size_t>(
                    std::stoul(lowerHeaders.substr(valueStart, valueEnd - valueStart)));
            } catch (...) {
                contentLength = 0;
            }
        }
    }
    if (contentLength > kMaxBodyBytes) {
        sendAll(client, makeResponse(413, "Payload Too Large", "text/plain", "too large"));
        return;
    }
    while (request.size() < bodyStart + contentLength) {
        const int got = recv(client, buffer, sizeof(buffer), 0);
        if (got <= 0) {
            break;
        }
        request.append(buffer, static_cast<size_t>(got));
        if (request.size() > bodyStart + kMaxBodyBytes + kMaxHeaderBytes) {
            break;
        }
    }
    const std::string body =
        request.size() >= bodyStart
            ? request.substr(bodyStart, std::min(contentLength, request.size() - bodyStart))
            : std::string();

    const size_t question = target.find('?');
    const std::string path = target.substr(0, question);
    const std::string query = question == std::string::npos ? std::string()
                                                            : target.substr(question + 1);
    if (queryValue(query, "token") != token_) {
        sendAll(client, makeResponse(403, "Forbidden", "text/plain", "forbidden"));
        return;
    }

    if (method == "GET" && path == "/bridge") {
        sendAll(client, makeResponse(200, "OK", "text/html; charset=utf-8", page_));
        return;
    }
    if (method == "GET" && path == "/poll") {
        nlohmann::json list = nlohmann::json::array();
        {
            std::lock_guard<std::mutex> guard(lock_);
            while (!commands_.empty()) {
                list.push_back(std::move(commands_.front()));
                commands_.pop_front();
            }
        }
        sendAll(client, makeResponse(200, "OK", "application/json", list.dump()));
        return;
    }
    if (method == "POST" && path == "/event") {
        nlohmann::json event = nlohmann::json::parse(body, nullptr, false);
        if (!event.is_discarded() && event.is_object()) {
            std::lock_guard<std::mutex> guard(lock_);
            if (events_.size() >= kMaxQueuedEvents) {
                events_.erase(events_.begin());
            }
            events_.push_back(std::move(event));
        }
        sendAll(client, makeResponse(200, "OK", "text/plain", "ok"));
        return;
    }
    sendAll(client, makeResponse(404, "Not Found", "text/plain", "not found"));
}

void LocalBridgeServer::enqueueCommand(const nlohmann::json& command) {
    if (!command.is_object()) {
        return;
    }
    std::lock_guard<std::mutex> guard(lock_);
    if (commands_.size() >= kMaxQueuedCommands) {
        commands_.pop_front();
    }
    commands_.push_back(command);
}

std::vector<nlohmann::json> LocalBridgeServer::takeEvents() {
    std::vector<nlohmann::json> result;
    std::lock_guard<std::mutex> guard(lock_);
    result.swap(events_);
    return result;
}
