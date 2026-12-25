#pragma once

// Menu "Check for updates..." on Windows: the C++ mirror of
// Shared/DrumsUpdateCheck.swift (same rules, same texts: change both or
// neither). The answer comes from https://oxo-music.com/releases.json (the
// site's config/releases.yml): { products: { <slug>: { page, mac: { version,
// build, url }, win: … } } }. Newer = a higher BUILD for this platform
// (always increasing, never reset), the version is only shown. No entry for
// the product / platform = up to date.

#include <nlohmann/json.hpp>

#include <string>
#include <string_view>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include <iterator>
#include <mutex>
#include <optional>
#include <thread>
#elif defined(__linux__)
#include "OxoLinuxPlatform.h"
#endif

namespace oxo::update {

inline constexpr const char *kProduct = "oxo_drums";
inline constexpr const char *kSite = "https://oxo-music.com";
inline constexpr const char *kSiteName = "oxo-music.com";
inline constexpr const char *kEmail = "contact@oxo-music.com";
inline constexpr const char *kTitle = "Check for updates";

enum class Kind { Checking, Latest, Available, Unavailable };

struct State {
    Kind kind = Kind::Unavailable;
    std::string latest;    // Available: "V1.2" (+ " (build N)" when the versions match)
    std::string installed; // Latest / Available: "V1.1"
    std::string page;      // Available: the download page
};

// "V1.31", plus the build when the other side has the same version.
inline std::string Label(const std::string &version, int build, const std::string &other) {
    return "V" + version + (version == other ? " (build " + std::to_string(build) + ")" : "");
}

// Not our JSON (an HTML error page, …) = Unavailable.
inline State Evaluate(std::string_view text, const std::string &platform, const std::string &version, int build) {
    const nlohmann::json root = nlohmann::json::parse(text, nullptr, false);
    if (!root.is_object() || !root.contains("products") || !root["products"].is_object()) return {};
    const nlohmann::json &products = root["products"];
    const auto entry = products.find(kProduct);
    const nlohmann::json *release = nullptr;
    if (entry != products.end() && entry->is_object() && entry->contains(platform)) release = &(*entry)[platform];
    // Swift: `as? String`, `as? Int`
    if (!release || !release->is_object() || !release->contains("version") || !(*release)["version"].is_string() ||
        !release->contains("build") || !(*release)["build"].is_number_integer() ||
        (*release)["build"].get<long long>() <= build)
        return {Kind::Latest, {}, "V" + version, {}};
    const std::string latestVersion = (*release)["version"].get<std::string>();
    const int latestBuild = int((*release)["build"].get<long long>());
    const bool hasPage = entry->contains("page") && (*entry)["page"].is_string();
    return {Kind::Available, Label(latestVersion, latestBuild, version), Label(version, build, latestVersion),
            hasPage ? (*entry)["page"].get<std::string>() : std::string(kSite) + "/products/" + kProduct};
}

inline std::string Message(const State &s) {
    switch (s.kind) {
    case Kind::Checking: return std::string("Checking ") + kSiteName + "\xE2\x80\xA6";
    case Kind::Latest: return "You're using the latest version (" + s.installed + ").";
    case Kind::Available:
        return "A new version " + s.latest + " is available on " + s.page + "\n\nYour version is " + s.installed + ".";
    case Kind::Unavailable: break;
    }
    return std::string(kSiteName) + " is not available. Please try again later, or contact " + kEmail +
           " if the problem persists.";
}

#if defined(_WIN32)
// One background HTTP GET (WinHTTP), polled from the editor's idle timer
// (Done(), then Take()). NO THREAD OUTLIVES ITS OWNER: Cancel() (also the
// destructor) closes the WinHTTP handles, which ends a blocked call at once,
// and joins; the host may unload the plugin right after closing the editor.
// Timeouts bound the worst case anyway.
class HttpGet {
public:
    HttpGet() = default;
    HttpGet(const HttpGet &) = delete;
    HttpGet &operator=(const HttpGet &) = delete;
    ~HttpGet() { Cancel(); }

    // false = a request is still running.
    bool Start(const std::wstring &url) {
        if (Running()) return false;
        Cancel(); // joins a finished one
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_ = done_ = false;
        body_.reset();
        worker_ = std::thread([this, url] { Run(url); });
        return true;
    }
    bool Running() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return worker_.joinable() && !done_;
    }
    // Finished and not taken yet.
    bool Done() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return worker_.joinable() && done_;
    }
    // After Done(): the body of a 200 answer, nullopt = failed.
    std::optional<std::string> Take() {
        if (worker_.joinable()) worker_.join();
        std::lock_guard<std::mutex> lock(mutex_);
        return std::move(body_);
    }
    void Cancel() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cancelled_ = true;
            CloseAll();
        }
        if (worker_.joinable()) worker_.join();
    }

private:
    void CloseAll() { // under the mutex
        for (HINTERNET *h : {&request_, &connect_, &session_})
            if (*h) {
                WinHttpCloseHandle(*h);
                *h = nullptr;
            }
    }
    // Keeps a new handle where Cancel() can close it; false = cancelled.
    bool Keep(HINTERNET &slot, HINTERNET h) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!h) return false;
        if (cancelled_) {
            WinHttpCloseHandle(h);
            return false;
        }
        slot = h;
        return true;
    }
    HINTERNET Handle(HINTERNET &slot) {
        std::lock_guard<std::mutex> lock(mutex_);
        return cancelled_ ? nullptr : slot;
    }

    void Run(const std::wstring &url) {
        std::optional<std::string> body = Fetch(url);
        std::lock_guard<std::mutex> lock(mutex_);
        CloseAll();
        done_ = true;
        if (!cancelled_) body_ = std::move(body);
    }

    std::optional<std::string> Fetch(const std::wstring &url) {
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        wchar_t host[256] = {}, path[2048] = {};
        parts.lpszHostName = host;
        parts.dwHostNameLength = DWORD(std::size(host));
        parts.lpszUrlPath = path;
        parts.dwUrlPathLength = DWORD(std::size(path));
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) return std::nullopt;
#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
        const DWORD access = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY; // the system's proxy settings (8.1+)
#else
        const DWORD access = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
#endif
        if (!Keep(session_, WinHttpOpen(L"Oxo Drums", access, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)))
            return std::nullopt;
        HINTERNET session = Handle(session_);
        if (!session) return std::nullopt;
        WinHttpSetTimeouts(session, 5000, 5000, 5000, 10000); // resolve, connect, send, receive
        if (!Keep(connect_, WinHttpConnect(session, host, parts.nPort, 0))) return std::nullopt;
        HINTERNET connect = Handle(connect_);
        if (!connect) return std::nullopt;
        const DWORD secure = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
        if (!Keep(request_, WinHttpOpenRequest(connect, L"GET", path, nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, secure | WINHTTP_FLAG_REFRESH)))
            return std::nullopt;
        HINTERNET request = Handle(request_);
        if (!request ||
            !WinHttpSendRequest(request, L"Accept: application/json\r\nCache-Control: no-cache\r\n", DWORD(-1),
                                WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request, nullptr))
            return std::nullopt;
        DWORD status = 0, size = sizeof(status);
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) ||
            status != 200)
            return std::nullopt;
        std::string body;
        for (;;) {
            char buffer[8192];
            DWORD read = 0;
            if (!WinHttpReadData(request, buffer, DWORD(sizeof(buffer)), &read)) return std::nullopt;
            if (read == 0) break;
            body.append(buffer, read);
            if (body.size() > (1u << 20)) return std::nullopt; // not a releases.json
        }
        return body;
    }

    mutable std::mutex mutex_;
    std::thread worker_;
    HINTERNET session_ = nullptr, connect_ = nullptr, request_ = nullptr;
    bool cancelled_ = false, done_ = false;
    std::optional<std::string> body_;
};
#elif defined(__linux__)
using HttpGet = oxo::lx::HttpGet;
#endif

} // namespace oxo::update
