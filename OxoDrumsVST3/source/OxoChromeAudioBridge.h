#pragma once

// Copy of Oxo Simple's file (only the hello's product name differs).
//
// INPUT CHROME (desktop VST3 / AUv2): a browser tab's audio, streamed by the
// open-source "Oxo Bridge" Chrome extension, replaces the sidechain as the
// sampling source.
//
// Transport: ONE process-wide WebSocket server on 127.0.0.1:kPort (the
// extension cannot listen, so the plugin is the server). Every engine in
// CHROME mode subscribes its own StereoRing; the network thread writes each
// audio message into every subscriber whose host rate matches the message's,
// the audio thread reads its ring lock-free. The server runs only while the
// user preference allows it (`SetAllowed`, OFF by default) AND at least one
// instance is in CHROME mode: otherwise no thread, no socket, no CPU.
//
// Wire protocol v1 (the extension's README documents the same thing):
//   handshake  GET /oxo-audio, Origin must be chrome-extension://...
//   server ->  text {"type":"hello","product":"Oxo Drums","protocol":1,"sampleRate":N}
//              (sent again with the new rate when the host rate changes)
//   client ->  binary: 16-byte little-endian header
//                [u32 magic 'OXPC'][u32 sampleRate][u16 channels][u16 0][u32 frames]
//              then frames x channels float32, interleaved
//   client ->  text {"type":"source","title":..,"artist":..} (sent after the hello)

#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace oxo {
namespace chromebridge {

inline constexpr int kPort = 47390;
inline constexpr std::uint32_t kAudioMagic = 0x4350584F; // "OXPC" little-endian

// Hook `chromeInputStatus` values.
enum Status : std::int32_t {
    kStatusOff = 0,        // no instance in CHROME mode
    kStatusPortBusy = 1,   // another process holds the port (retried)
    kStatusWaiting = 2,    // listening, no extension connected
    kStatusConnected = 3,  // extension connected, no audio right now
    kStatusStreaming = 4,  // audio arrived within the last half second
    kStatusDisabled = 5,   // the user preference is OFF (another instance turned it off)
};

// Single producer (network thread) / single consumer (audio thread), stereo
// float frames. Two clocks feed it (the browser's audio device and the host's
// interface), so the reader keeps a small jitter cushion: it waits for
// kTargetFrames before playing, pads with silence on an underrun (and primes
// again), and skips back to the cushion when a backlog builds up.
class StereoRing {
public:
    static constexpr std::uint32_t kCapacityFrames = 1u << 16;
    static constexpr std::uint32_t kTargetFrames = 2048;
    static constexpr std::uint32_t kBacklogFrames = kTargetFrames * 4;

    // Main thread, before the ring is subscribed / read.
    void Allocate() {
        if (data_.empty()) data_.assign((std::size_t)kCapacityFrames * 2, 0.0f);
    }
    // Any thread: the READER drops whatever is buffered on its next Read.
    void RequestReset() { resetRequested_.store(true, std::memory_order_release); }

    // Network thread.
    void Write(const float *interleaved, std::uint32_t frames, int channels) {
        if (data_.empty() || interleaved == nullptr || frames == 0) return;
        const std::uint32_t w = write_.load(std::memory_order_relaxed);
        const std::uint32_t r = read_.load(std::memory_order_acquire);
        const std::uint32_t space = kCapacityFrames - (w - r);
        const std::uint32_t n = frames < space ? frames : space;
        for (std::uint32_t i = 0; i < n; ++i) {
            const std::size_t at = (std::size_t)((w + i) & (kCapacityFrames - 1)) * 2;
            const float left = interleaved[(std::size_t)i * (std::size_t)channels];
            data_[at] = left;
            data_[at + 1] = channels > 1 ? interleaved[(std::size_t)i * (std::size_t)channels + 1] : left;
        }
        write_.store(w + n, std::memory_order_release);
    }

    // Audio thread: always fills `frames` values per channel.
    void Read(float *left, float *right, std::uint32_t frames) {
        std::uint32_t r = read_.load(std::memory_order_relaxed);
        const std::uint32_t w = write_.load(std::memory_order_acquire);
        if (resetRequested_.exchange(false, std::memory_order_acq_rel)) {
            r = w;
            priming_ = true;
        }
        std::uint32_t available = w - r;
        if (priming_ && available < kTargetFrames) {
            std::memset(left, 0, sizeof(float) * frames);
            std::memset(right, 0, sizeof(float) * frames);
            read_.store(r, std::memory_order_release);
            return;
        }
        priming_ = false;
        if (available > kBacklogFrames + frames) {
            r = w - kTargetFrames;
            available = kTargetFrames;
        }
        const std::uint32_t n = frames < available ? frames : available;
        for (std::uint32_t i = 0; i < n; ++i) {
            const std::size_t at = (std::size_t)((r + i) & (kCapacityFrames - 1)) * 2;
            left[i] = data_[at];
            right[i] = data_[at + 1];
        }
        if (n < frames) {
            std::memset(left + n, 0, sizeof(float) * (frames - n));
            std::memset(right + n, 0, sizeof(float) * (frames - n));
            priming_ = true;
        }
        read_.store(r + n, std::memory_order_release);
    }

private:
    std::vector<float> data_;
    std::atomic<std::uint32_t> write_{0};
    std::atomic<std::uint32_t> read_{0};
    std::atomic<bool> resetRequested_{false};
    bool priming_ = true; // audio thread only
};

// Process-wide server, main thread. Subscribe starts it (when allowed), the
// last Unsubscribe stops it (joins the network thread: after Unsubscribe
// returns, the ring is never touched again).
//
// SetAllowed = the user preference "Enable recording from Chrome extension"
// (default OFF), pushed by the editors and the headless restore. OFF stops
// the server at once for every instance of the process; ON starts it if an
// instance is already in CHROME mode.
void SetAllowed(bool allowed);
void Subscribe(StereoRing *ring, double hostSampleRate);
void UpdateSampleRate(StereoRing *ring, double hostSampleRate);
void Unsubscribe(StereoRing *ring);

// Any thread.
std::int32_t CurrentStatus();
// The streamed page's title ("artist - title" when the page publishes Media
// Session metadata), UTF-8, NUL-terminated. Returns the bytes written, 0 = none.
std::int32_t CopySourceTitle(char *out, std::int32_t capacity);

} // namespace chromebridge
} // namespace oxo
