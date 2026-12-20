// bench: render CPU of a preset PLAYING, through the plugins' own render
// path (OxoDrumsDocumentEngine + kernel: sequencers, 64 slots, send FX,
// track EQ, master), 44.1 kHz, 256-frame blocks, 16 outputs (MASTER + the
// 7 OUTs, like a VST3 host), 120 BPM. Prints % of one core (best and median
// of the runs) and the MASTER level (same audio = same numbers across
// builds; an IEEE build vs a fast-math one may differ in the last digits)
// and a hash of every output sample's bits: an optimization that keeps the
// audio bit-exact keeps the hash (`--seconds 10 --runs 1` per preset).
//   make -C tools/bench            (-O2, the shipping flags)
//   make -C tools/bench compare    (-O2 / -Os iPad before / -O1 fast-math mac before)
//   tools/bench/build/bench_O2 [preset.oxd] [--seconds S] [--runs N] [--block FRAMES]
// Default preset: the Oxo Factory's Demo 01.
#include "../../OxoDrumsAudioUnit/DSP/OxoDrumsDocumentEngine.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#ifndef OXO_BENCH_FLAGS
#define OXO_BENCH_FLAGS "?"
#endif

static constexpr double kRate = 44100.0, kTempo = 120.0;
static int kBlock = 256;
static constexpr int kChannels = oxo::sampler::kOutputBusCount * 2;

struct Result {
    double cpu = 0.0, peak = 0.0, sumSquares = 0.0;
    long long frames = 0;
    double voiceBlocks = 0.0; // sum over blocks of the sounding note voices (VoicePlayheadPosition >= 0)
    std::uint64_t hash = 1469598103934665603ull; // FNV-1a over every output sample
};

static Result Run(const std::vector<std::uint8_t> &bytes, const std::string &folder, const std::string &factory,
                  double seconds) {
    auto kernel = std::make_unique<OxoDrumsAudioUnitDSPKernel>();
    OxoDrumsDocumentEngine document(kernel.get());
    kernel->setMaximumFramesToRender(kBlock);
    kernel->initialize(2, kRate);
    document.SetSampleFactoryFolder(factory.c_str());
    if (document.LoadDocumentBytes(bytes.data(), (int)bytes.size(), folder.c_str()) != 0) {
        std::fprintf(stderr, "bench: the preset does not load\n");
        std::exit(1);
    }

    std::vector<float> buffers((std::size_t)kChannels * (std::size_t)kBlock);
    float *outputs[kChannels];
    for (int c = 0; c < kChannels; ++c) outputs[c] = buffers.data() + (std::size_t)c * kBlock;
    int32_t *moving = kernel->transportMovingSlot();
    OxoHostMusicalTime *time = kernel->hostMusicalTimeSlot();
    auto block = [&](bool playing, double beat) {
        *moving = playing ? 1 : 0;
        time->valid = playing ? 1 : 0;
        time->beat = beat;
        time->tempo = kTempo;
        time->barBeats = 4.0;
        time->barStartBeat = 0.0;
        time->newBuffer = 1;
        kernel->process(std::span<const float *>(), std::span<float *>(outputs, kChannels), 0, kBlock);
    };
    // Stopped first: the load's mailboxes (samples, config, patterns) are
    // consumed outside the timing.
    for (int b = 0; b < 64; ++b) block(false, 0.0);

    Result result;
    const long long blocks = (long long)(seconds * kRate / kBlock);
    const double beatsPerBlock = kBlock * kTempo / 60.0 / kRate;
    for (long long b = 0; b < blocks; ++b) {
        const auto t0 = std::chrono::steady_clock::now();
        block(true, (double)b * beatsPerBlock);
        result.cpu += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        for (int slot = 0; slot < oxo::sampler::kSlotCount; ++slot)
            for (int v = 0; v < oxo::sampler::kVoicesPerSlot; ++v)
                result.voiceBlocks += kernel->play().Sampler().VoicePlayheadPosition(slot, v) >= 0.0 ? 1.0 : 0.0;
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < kBlock; ++i) {
                const double v = outputs[c][i];
                result.peak = std::max(result.peak, std::fabs(v));
                result.sumSquares += v * v;
            }
        for (int c = 0; c < kChannels; ++c)
            for (int i = 0; i < kBlock; ++i) {
                std::uint32_t bits;
                std::memcpy(&bits, &outputs[c][i], sizeof bits);
                result.hash = (result.hash ^ bits) * 1099511628211ull;
            }
    }
    result.frames = blocks * kBlock * 2;
    return result;
}

int main(int argc, char **argv) {
    const std::string root = OXO_BENCH_ROOT;
    std::string preset = root + "/Shared/Resources/Oxo Factory/Demos/Demo 01.oxd";
    double seconds = 20.0;
    int runs = 5;
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = std::atof(argv[++i]);
        else if (!std::strcmp(argv[i], "--block") && i + 1 < argc) kBlock = std::max(16, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--runs") && i + 1 < argc) runs = std::max(1, std::atoi(argv[++i]));
        else preset = argv[i];
    }
    std::ifstream in(preset, std::ios::binary);
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty()) {
        std::fprintf(stderr, "bench: cannot read %s\n", preset.c_str());
        return 1;
    }
    const std::string folder = preset.substr(0, preset.find_last_of('/'));

    std::vector<double> loads;
    Result last;
    for (int r = 0; r < runs; ++r) {
        last = Run(bytes, folder, root + "/Shared/Resources/Oxo Factory", seconds);
        loads.push_back(100.0 * last.cpu / seconds);
    }
    std::sort(loads.begin(), loads.end());
    const double rms = std::sqrt(last.sumSquares / (double)std::max(1LL, last.frames));
    std::printf("%-28s %s: %.2f%% of one core (best), %.2f%% (median of %d x %.0f s, block %d); master peak %.2f dBFS, rms %.2f dBFS, hash %016llx, %.1f voices\n",
                OXO_BENCH_FLAGS, preset.substr(preset.find_last_of('/') + 1).c_str(), loads.front(),
                loads[loads.size() / 2], runs, seconds, kBlock, 20.0 * std::log10(std::max(last.peak, 1e-12)),
                20.0 * std::log10(std::max(rms, 1e-12)), (unsigned long long)last.hash,
                last.voiceBlocks / (double)std::max(1LL, last.frames / 2 / kBlock));
    return 0;
}
