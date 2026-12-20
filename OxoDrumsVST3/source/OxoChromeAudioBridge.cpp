#include "OxoChromeAudioBridge.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#if defined(_MSC_VER)
#pragma comment(lib, "ws2_32.lib")
#endif
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>

namespace oxo {
namespace chromebridge {
namespace {

#if defined(_WIN32)
using Socket = SOCKET;
using PollFd = WSAPOLLFD;
const Socket kNoSocket = INVALID_SOCKET;
void CloseSocket(Socket s) { closesocket(s); }
int PollSockets(PollFd *fds, int count, int timeoutMs) { return WSAPoll(fds, (ULONG)count, timeoutMs); }
#else
using Socket = int;
using PollFd = pollfd;
const Socket kNoSocket = -1;
void CloseSocket(Socket s) { ::close(s); }
int PollSockets(PollFd *fds, int count, int timeoutMs) { return ::poll(fds, (nfds_t)count, timeoutMs); }
#endif

using Clock = std::chrono::steady_clock;

constexpr std::size_t kMaxHandshakeBytes = 16 * 1024;
constexpr std::size_t kMaxMessageBytes = 4 * 1024 * 1024;
constexpr std::int64_t kStreamingWindowMs = 500;
constexpr int kPollTimeoutMs = 100;
const char *const kWebSocketGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
const char *const kAllowedOriginPrefix = "chrome-extension://";
const char *const kPath = "/oxo-audio";

std::int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

// ---- SHA-1 + base64, only for Sec-WebSocket-Accept ------------------------

std::uint32_t Rotl(std::uint32_t v, int bits) { return (v << bits) | (v >> (32 - bits)); }

std::array<std::uint8_t, 20> Sha1(const std::string &text) {
    std::vector<std::uint8_t> msg(text.begin(), text.end());
    const std::uint64_t bitLength = (std::uint64_t)msg.size() * 8;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) msg.push_back(0);
    for (int i = 7; i >= 0; --i) msg.push_back((std::uint8_t)((bitLength >> (i * 8)) & 0xFF));

    std::uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            const std::uint8_t *p = &msg[chunk + (std::size_t)i * 4];
            w[i] = ((std::uint32_t)p[0] << 24) | ((std::uint32_t)p[1] << 16) | ((std::uint32_t)p[2] << 8) | p[3];
        }
        for (int i = 16; i < 80; ++i) w[i] = Rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            const std::uint32_t temp = Rotl(a, 5) + f + e + k + w[i];
            e = d; d = c; c = Rotl(b, 30); b = a; a = temp;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::array<std::uint8_t, 20> digest{};
    for (int i = 0; i < 5; ++i) {
        digest[(std::size_t)i * 4] = (std::uint8_t)(h[i] >> 24);
        digest[(std::size_t)i * 4 + 1] = (std::uint8_t)(h[i] >> 16);
        digest[(std::size_t)i * 4 + 2] = (std::uint8_t)(h[i] >> 8);
        digest[(std::size_t)i * 4 + 3] = (std::uint8_t)h[i];
    }
    return digest;
}

std::string Base64(const std::uint8_t *data, std::size_t length) {
    static const char *const kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < length; i += 3) {
        const std::uint32_t n = ((std::uint32_t)data[i] << 16)
            | (i + 1 < length ? (std::uint32_t)data[i + 1] << 8 : 0)
            | (i + 2 < length ? (std::uint32_t)data[i + 2] : 0);
        out += kAlphabet[(n >> 18) & 63];
        out += kAlphabet[(n >> 12) & 63];
        out += i + 1 < length ? kAlphabet[(n >> 6) & 63] : '=';
        out += i + 2 < length ? kAlphabet[n & 63] : '=';
    }
    return out;
}

std::string Lowercase(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

std::string Trim(const std::string &s) {
    std::size_t begin = 0, end = s.size();
    while (begin < end && (s[begin] == ' ' || s[begin] == '\t')) ++begin;
    while (end > begin && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r')) --end;
    return s.substr(begin, end - begin);
}

std::uint32_t ReadLE32(const std::uint8_t *p) {
    return (std::uint32_t)p[0] | ((std::uint32_t)p[1] << 8) | ((std::uint32_t)p[2] << 16) | ((std::uint32_t)p[3] << 24);
}

// ---- server -----------------------------------------------------------------

class Server {
public:
    static Server &Instance() {
        static Server server;
        return server;
    }

    ~Server() { StopThread(); }

    void SetAllowed(bool allowed) {
        std::lock_guard<std::mutex> lifecycle(lifecycleMutex_);
        allowed_.store(allowed, std::memory_order_release);
        if (!allowed) {
            StopThread();
            return;
        }
        bool anySubscriber = false;
        {
            std::lock_guard<std::mutex> lock(subscribersMutex_);
            anySubscriber = !subscribers_.empty();
        }
        if (anySubscriber) StartThread();
    }

    void Subscribe(StereoRing *ring, double rate) {
        std::lock_guard<std::mutex> lifecycle(lifecycleMutex_);
        {
            std::lock_guard<std::mutex> lock(subscribersMutex_);
            auto it = std::find_if(subscribers_.begin(), subscribers_.end(),
                                   [ring](const Subscriber &s) { return s.ring == ring; });
            if (it == subscribers_.end()) subscribers_.push_back({ring, RoundRate(rate)});
            else it->rate = RoundRate(rate);
        }
        AnnounceRate(rate);
        if (allowed_.load(std::memory_order_acquire)) StartThread();
    }

    void UpdateSampleRate(StereoRing *ring, double rate) {
        std::lock_guard<std::mutex> lock(subscribersMutex_);
        for (auto &s : subscribers_) {
            if (s.ring == ring) {
                s.rate = RoundRate(rate);
                AnnounceRate(rate);
            }
        }
    }

    void Unsubscribe(StereoRing *ring) {
        std::lock_guard<std::mutex> lifecycle(lifecycleMutex_);
        bool empty = false;
        {
            std::lock_guard<std::mutex> lock(subscribersMutex_);
            subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(),
                                              [ring](const Subscriber &s) { return s.ring == ring; }),
                               subscribers_.end());
            empty = subscribers_.empty();
        }
        if (empty) StopThread();
    }

    std::int32_t Status() const {
        if (!allowed_.load(std::memory_order_acquire)) return kStatusDisabled;
        if (!running_.load(std::memory_order_acquire)) return kStatusOff;
        if (bindFailed_.load(std::memory_order_acquire)) return kStatusPortBusy;
        if (!connected_.load(std::memory_order_acquire)) return kStatusWaiting;
        return NowMs() - lastAudioMs_.load(std::memory_order_acquire) < kStreamingWindowMs ? kStatusStreaming
                                                                                            : kStatusConnected;
    }

    std::int32_t CopySourceTitle(char *out, std::int32_t capacity) {
        if (out == nullptr || capacity <= 0) return 0;
        std::lock_guard<std::mutex> lock(titleMutex_);
        const std::size_t n = std::min(sourceTitle_.size(), (std::size_t)capacity - 1);
        std::memcpy(out, sourceTitle_.data(), n);
        out[n] = '\0';
        return (std::int32_t)n;
    }

private:
    struct Subscriber {
        StereoRing *ring;
        std::uint32_t rate;
    };

    static std::uint32_t RoundRate(double rate) { return rate > 0.0 ? (std::uint32_t)std::lround(rate) : 0; }

    void AnnounceRate(double rate) {
        const std::uint32_t rounded = RoundRate(rate);
        if (rounded == 0 || rounded == announcedRate_.load(std::memory_order_acquire)) return;
        announcedRate_.store(rounded, std::memory_order_release);
        rateGeneration_.fetch_add(1, std::memory_order_acq_rel);
    }

    // Callers hold lifecycleMutex_.
    void StartThread() {
        if (thread_.joinable()) return;
        running_.store(true, std::memory_order_release);
        thread_ = std::thread(&Server::Run, this);
    }

    void StopThread() {
        if (!thread_.joinable()) return;
        running_.store(false, std::memory_order_release);
        thread_.join();
    }

    // ---- network thread ----

    void Run() {
#if defined(_WIN32)
        WSADATA wsa;
        const bool wsaReady = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#endif
        Socket listener = kNoSocket;
        Clock::time_point nextBindAttempt{};
        while (running_.load(std::memory_order_acquire)) {
            if (listener == kNoSocket && Clock::now() >= nextBindAttempt) {
                listener = OpenListener();
                bindFailed_.store(listener == kNoSocket, std::memory_order_release);
                if (listener == kNoSocket) nextBindAttempt = Clock::now() + std::chrono::seconds(2);
            }
            if (client_ != kNoSocket && !handshakeDone_ && Clock::now() > handshakeDeadline_) CloseClient();

            PollFd fds[2] = {};
            int count = 0;
            int listenerIndex = -1, clientIndex = -1;
            if (listener != kNoSocket) {
                fds[count].fd = listener;
                fds[count].events = POLLIN;
                listenerIndex = count++;
            }
            if (client_ != kNoSocket) {
                fds[count].fd = client_;
                fds[count].events = POLLIN;
                clientIndex = count++;
            }
            if (count == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(kPollTimeoutMs));
                continue;
            }
            if (PollSockets(fds, count, kPollTimeoutMs) < 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(kPollTimeoutMs));
                continue;
            }
            const short readable = (short)(POLLIN | POLLHUP | POLLERR);
            if (listenerIndex >= 0 && (fds[listenerIndex].revents & readable) != 0) AcceptClient(listener);
            else if (clientIndex >= 0 && (fds[clientIndex].revents & readable) != 0) ReadClient();
            if (client_ != kNoSocket && handshakeDone_
                && rateGenerationSent_ != rateGeneration_.load(std::memory_order_acquire)) {
                SendHello();
            }
        }
        CloseClient();
        if (listener != kNoSocket) CloseSocket(listener);
        bindFailed_.store(false, std::memory_order_release);
#if defined(_WIN32)
        if (wsaReady) WSACleanup();
#endif
    }

    static void SetOption(Socket s, int level, int name, int value) {
        setsockopt(s, level, name, reinterpret_cast<const char *>(&value), sizeof(value));
    }

    static Socket OpenListener() {
        Socket s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == kNoSocket) return kNoSocket;
#if defined(_WIN32)
        // Never SO_REUSEADDR on Windows: it lets another process steal a bound port.
        SetOption(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
        // Rebind right after a restart (TIME_WAIT); two live listeners still conflict.
        SetOption(s, SOL_SOCKET, SO_REUSEADDR, 1);
        fcntl(s, F_SETFD, FD_CLOEXEC);
#endif
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons((std::uint16_t)kPort);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // loopback ONLY, never the network
        if (::bind(s, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 || ::listen(s, 4) != 0) {
            CloseSocket(s);
            return kNoSocket;
        }
        return s;
    }

    void AcceptClient(Socket listener) {
        Socket s = ::accept(listener, nullptr, nullptr);
        if (s == kNoSocket) return;
#if defined(SO_NOSIGPIPE)
        // A write to a closed peer must never SIGPIPE the host process.
        SetOption(s, SOL_SOCKET, SO_NOSIGPIPE, 1);
#endif
#if !defined(_WIN32)
        fcntl(s, F_SETFD, FD_CLOEXEC);
        timeval timeout{1, 0};
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
#else
        SetOption(s, SOL_SOCKET, SO_SNDTIMEO, 1000);
#endif
        SetOption(s, IPPROTO_TCP, TCP_NODELAY, 1);
        // Latest connection wins (the extension reconnecting, a second browser).
        CloseClient();
        client_ = s;
        handshakeDeadline_ = Clock::now() + std::chrono::seconds(5);
    }

    void ReadClient() {
        std::uint8_t buffer[64 * 1024];
#if defined(_WIN32)
        const int n = ::recv(client_, reinterpret_cast<char *>(buffer), (int)sizeof(buffer), 0);
#else
        const ssize_t n = ::recv(client_, buffer, sizeof(buffer), 0);
#endif
        if (n <= 0) {
            CloseClient();
            return;
        }
        inbox_.insert(inbox_.end(), buffer, buffer + n);
        if (!handshakeDone_) {
            TryHandshake();
        } else if (inbox_.size() > kMaxMessageBytes * 2) {
            CloseClient();
        } else {
            ParseFrames();
        }
    }

    void TryHandshake() {
        static const char kEnd[] = "\r\n\r\n";
        auto end = std::search(inbox_.begin(), inbox_.end(), kEnd, kEnd + 4);
        if (end == inbox_.end()) {
            if (inbox_.size() > kMaxHandshakeBytes) CloseClient();
            return;
        }
        const std::string request(inbox_.begin(), end);
        inbox_.erase(inbox_.begin(), end + 4);

        std::string requestLine, key, origin, upgrade, version;
        std::size_t lineStart = 0;
        bool first = true;
        while (lineStart <= request.size()) {
            std::size_t lineEnd = request.find("\r\n", lineStart);
            if (lineEnd == std::string::npos) lineEnd = request.size();
            const std::string line = request.substr(lineStart, lineEnd - lineStart);
            lineStart = lineEnd + 2;
            if (first) {
                requestLine = line;
                first = false;
                continue;
            }
            const std::size_t colon = line.find(':');
            if (colon == std::string::npos) continue;
            const std::string name = Lowercase(Trim(line.substr(0, colon)));
            const std::string value = Trim(line.substr(colon + 1));
            if (name == "sec-websocket-key") key = value;
            else if (name == "origin") origin = value;
            else if (name == "upgrade") upgrade = Lowercase(value);
            else if (name == "sec-websocket-version") version = value;
        }

        const std::string expectedLine = std::string("GET ") + kPath + " ";
        // Browsers always send Origin on a WebSocket and pages cannot forge it:
        // only a browser EXTENSION may connect, never a web page.
        const bool accepted = requestLine.compare(0, expectedLine.size(), expectedLine) == 0
            && upgrade.find("websocket") != std::string::npos && version == "13" && !key.empty()
            && origin.compare(0, std::strlen(kAllowedOriginPrefix), kAllowedOriginPrefix) == 0;
        if (!accepted) {
            static const char kForbidden[] = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            SendAll(reinterpret_cast<const std::uint8_t *>(kForbidden), sizeof(kForbidden) - 1);
            CloseClient();
            return;
        }
        const auto digest = Sha1(key + kWebSocketGuid);
        const std::string response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                                     "Connection: Upgrade\r\nSec-WebSocket-Accept: "
            + Base64(digest.data(), digest.size()) + "\r\n\r\n";
        if (!SendAll(reinterpret_cast<const std::uint8_t *>(response.data()), response.size())) {
            CloseClient();
            return;
        }
        handshakeDone_ = true;
        {
            std::lock_guard<std::mutex> lock(titleMutex_);
            sourceTitle_.clear();
        }
        connected_.store(true, std::memory_order_release);
        SendHello();
        ParseFrames();
    }

    void ParseFrames() {
        std::size_t offset = 0;
        bool keepOpen = true;
        while (keepOpen) {
            const std::size_t available = inbox_.size() - offset;
            if (available < 2) break;
            const std::uint8_t *p = inbox_.data() + offset;
            const bool fin = (p[0] & 0x80) != 0;
            const int opcode = p[0] & 0x0F;
            const bool masked = (p[1] & 0x80) != 0;
            std::uint64_t length = p[1] & 0x7F;
            std::size_t header = 2;
            if (length == 126) {
                if (available < 4) break;
                length = ((std::uint64_t)p[2] << 8) | p[3];
                header = 4;
            } else if (length == 127) {
                if (available < 10) break;
                length = 0;
                for (int i = 0; i < 8; ++i) length = (length << 8) | p[2 + i];
                header = 10;
            }
            // Clients MUST mask (RFC 6455 5.1); oversized = not ours.
            if (!masked || length > kMaxMessageBytes) {
                keepOpen = false;
                break;
            }
            if (available < header + 4 + length) break;
            const std::uint8_t *mask = p + header;
            const std::uint8_t *data = mask + 4;
            payload_.resize((std::size_t)length);
            for (std::size_t i = 0; i < (std::size_t)length; ++i) payload_[i] = data[i] ^ mask[i & 3];
            offset += header + 4 + (std::size_t)length;
            keepOpen = HandleFrame(fin, opcode);
        }
        if (!keepOpen) {
            CloseClient();
            return;
        }
        inbox_.erase(inbox_.begin(), inbox_.begin() + (std::ptrdiff_t)offset);
    }

    bool HandleFrame(bool fin, int opcode) {
        switch (opcode) {
        case 0x8: // close: echo and drop
            SendFrame(0x8, payload_.data(), std::min<std::size_t>(payload_.size(), 2));
            return false;
        case 0x9: // ping
            SendFrame(0xA, payload_.data(), payload_.size());
            return true;
        case 0xA: // pong
            return true;
        case 0x0: // continuation
            if (fragmentOpcode_ == 0) return false;
            fragment_.insert(fragment_.end(), payload_.begin(), payload_.end());
            if (fragment_.size() > kMaxMessageBytes) return false;
            if (fin) {
                Dispatch(fragmentOpcode_, fragment_);
                fragmentOpcode_ = 0;
                fragment_.clear();
            }
            return true;
        case 0x1:
        case 0x2:
            if (fragmentOpcode_ != 0) return false;
            if (fin) {
                Dispatch(opcode, payload_);
            } else {
                fragmentOpcode_ = opcode;
                fragment_ = payload_;
            }
            return true;
        default:
            return false;
        }
    }

    void Dispatch(int opcode, const std::vector<std::uint8_t> &message) {
        if (opcode == 0x2) DispatchAudio(message);
        else DispatchText(message);
    }

    void DispatchAudio(const std::vector<std::uint8_t> &message) {
        if (message.size() < 16) return;
        const std::uint8_t *p = message.data();
        if (ReadLE32(p) != kAudioMagic) return;
        const std::uint32_t rate = ReadLE32(p + 4);
        const int channels = (int)(p[8] | (p[9] << 8));
        const std::uint32_t frames = ReadLE32(p + 12);
        if (channels < 1 || channels > 2 || frames == 0) return;
        if (message.size() != 16 + (std::size_t)frames * (std::size_t)channels * sizeof(float)) return;
        audio_.resize((std::size_t)frames * (std::size_t)channels);
        std::memcpy(audio_.data(), p + 16, audio_.size() * sizeof(float));
        for (float &sample : audio_) {
            if (!std::isfinite(sample)) sample = 0.0f;
        }
        lastAudioMs_.store(NowMs(), std::memory_order_release);
        std::lock_guard<std::mutex> lock(subscribersMutex_);
        for (const auto &s : subscribers_) {
            // A ring at another host rate gets nothing: the extension follows
            // the announced rate, the sampler never resamples.
            if (s.rate == rate) s.ring->Write(audio_.data(), frames, channels);
        }
    }

    void DispatchText(const std::vector<std::uint8_t> &message) {
        const auto json = nlohmann::json::parse(message.begin(), message.end(), nullptr, false);
        if (!json.is_object()) return;
        auto text = [&json](const char *key) {
            const auto it = json.find(key);
            return it != json.end() && it->is_string() ? Trim(it->get<std::string>()) : std::string();
        };
        if (text("type") != "source") return;
        const std::string title = text("title");
        const std::string artist = text("artist");
        std::string label = title;
        if (!artist.empty() && title.find(artist) == std::string::npos) {
            label = title.empty() ? artist : artist + " - " + title;
        }
        if (label.size() > 200) label.resize(200);
        std::lock_guard<std::mutex> lock(titleMutex_);
        sourceTitle_ = label;
    }

    void SendHello() {
        rateGenerationSent_ = rateGeneration_.load(std::memory_order_acquire);
        char text[160];
        const int n = std::snprintf(text, sizeof(text),
                                    "{\"type\":\"hello\",\"product\":\"Oxo Drums\",\"protocol\":1,\"sampleRate\":%u}",
                                    (unsigned)announcedRate_.load(std::memory_order_acquire));
        if (n > 0) SendFrame(0x1, reinterpret_cast<const std::uint8_t *>(text), (std::size_t)n);
    }

    bool SendFrame(int opcode, const std::uint8_t *data, std::size_t length) {
        std::uint8_t header[10];
        std::size_t headerLength = 2;
        header[0] = (std::uint8_t)(0x80 | opcode);
        if (length < 126) {
            header[1] = (std::uint8_t)length;
        } else if (length < 65536) {
            header[1] = 126;
            header[2] = (std::uint8_t)(length >> 8);
            header[3] = (std::uint8_t)length;
            headerLength = 4;
        } else {
            header[1] = 127;
            for (int i = 0; i < 8; ++i) header[2 + i] = (std::uint8_t)((std::uint64_t)length >> (56 - 8 * i));
            headerLength = 10;
        }
        return SendAll(header, headerLength) && (length == 0 || SendAll(data, length));
    }

    bool SendAll(const std::uint8_t *data, std::size_t length) {
        while (length > 0 && client_ != kNoSocket) {
#if defined(_WIN32)
            const int n = ::send(client_, reinterpret_cast<const char *>(data), (int)std::min<std::size_t>(length, 1 << 20), 0);
#elif defined(MSG_NOSIGNAL)
            const ssize_t n = ::send(client_, data, length, MSG_NOSIGNAL);
#else
            const ssize_t n = ::send(client_, data, length, 0);
#endif
            if (n <= 0) return false;
            data += n;
            length -= (std::size_t)n;
        }
        return length == 0;
    }

    void CloseClient() {
        if (client_ != kNoSocket) CloseSocket(client_);
        client_ = kNoSocket;
        handshakeDone_ = false;
        connected_.store(false, std::memory_order_release);
        inbox_.clear();
        fragment_.clear();
        fragmentOpcode_ = 0;
    }

    std::mutex lifecycleMutex_;
    std::mutex subscribersMutex_;
    std::vector<Subscriber> subscribers_;
    std::thread thread_;
    std::atomic<bool> allowed_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> bindFailed_{false};
    std::atomic<bool> connected_{false};
    std::atomic<std::int64_t> lastAudioMs_{0};
    std::atomic<std::uint32_t> announcedRate_{0};
    std::atomic<std::uint32_t> rateGeneration_{0};
    std::mutex titleMutex_;
    std::string sourceTitle_;

    // Network thread only.
    Socket client_ = kNoSocket;
    bool handshakeDone_ = false;
    Clock::time_point handshakeDeadline_{};
    std::uint32_t rateGenerationSent_ = 0;
    std::vector<std::uint8_t> inbox_;
    std::vector<std::uint8_t> payload_;
    std::vector<std::uint8_t> fragment_;
    int fragmentOpcode_ = 0;
    std::vector<float> audio_;
};

} // namespace

void SetAllowed(bool allowed) { Server::Instance().SetAllowed(allowed); }

void Subscribe(StereoRing *ring, double hostSampleRate) {
    if (ring == nullptr) return;
    ring->Allocate();
    ring->RequestReset();
    Server::Instance().Subscribe(ring, hostSampleRate);
}

void UpdateSampleRate(StereoRing *ring, double hostSampleRate) {
    if (ring != nullptr) Server::Instance().UpdateSampleRate(ring, hostSampleRate);
}

void Unsubscribe(StereoRing *ring) {
    if (ring != nullptr) Server::Instance().Unsubscribe(ring);
}

std::int32_t CurrentStatus() { return Server::Instance().Status(); }

std::int32_t CopySourceTitle(char *out, std::int32_t capacity) {
    return Server::Instance().CopySourceTitle(out, capacity);
}

} // namespace chromebridge
} // namespace oxo
