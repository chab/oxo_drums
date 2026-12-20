#pragma once

// MIDI FILE EXPORT: one pattern -> a Standard MIDI File (SMF 0, 960 PPQ) =
// WHAT YOU HEAR (the pattern menu's "Export MIDI file...", a PATTERNS chip
// dragged out of the window). The notes come from the steps core itself
// (BuildPatternSnapshot + GenerateTrackEvents, as the sequencer plays them),
// so swing, SHIFT, REPEATS, NOTE LENGTH + LENGTH %, direction and the
// polymetric lanes are baked in; PROBABILITY is ignored (every note out:
// a MIDI file has no per-note chance). HOLD / LEGATO = until the pad's next
// note (around the loop). Pitch / octave / modulation lanes are not MIDI.
//
//   - note = the pad's `slot.key` (a re-import lands on the same pads),
//     channel = the track's (omni -> 1), velocity = the VELOCITY lane;
//   - LENGTH = one full CYCLE: the LCM of every sounding pad's note lanes
//     (gate, velocity, length, hold, shift, repeats; ping-pong = its
//     period) and of the swing's period, capped at kMidiExportMaxBeats (16
//     bars of 4/4; past it = the longest gate row). End of track = the
//     cycle's end, notes cut there; no note = the longest gate row;
//   - meta: track name, 4/4.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

#include "DrumsDocument.hpp"

namespace oxo {
namespace drums {

inline constexpr int kMidiExportTicksPerQuarter = 960;
inline constexpr double kMidiExportMaxBeats = 64.0;

namespace midi_export_detail {

// A lane of `count` steps read in `direction`: the steps after which it
// repeats (random: its window).
inline long long LanePeriod(int count, int direction) {
    count = std::max(count, 1);
    switch (oxo::engine::ClampPatternDirection(direction)) {
        case oxo::engine::kPatternDirectionPingPong: return count < 2 ? 1 : 2 * count - 2;
        case oxo::engine::kPatternDirectionPingPong2: return 2 * count;
        default: return count;
    }
}

inline void Vlq(std::vector<std::uint8_t> &out, std::uint32_t value) {
    std::uint8_t buffer[5];
    int count = 0;
    do {
        buffer[count++] = value & 0x7F;
        value >>= 7;
    } while (value != 0);
    while (count-- > 0) out.push_back((std::uint8_t)(buffer[count] | (count > 0 ? 0x80 : 0)));
}

inline void Be(std::vector<std::uint8_t> &out, std::uint32_t value, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) out.push_back((std::uint8_t)(value >> (8 * i)));
}

} // namespace midi_export_detail

// The pattern's cycle in steps (see the header).
inline int MidiExportCycleSteps(const oxo::engine::ConfigSnapshot &config, const std::vector<bool> &sounding) {
    using namespace oxo::engine;
    const int resolution = config.tracks[0].resolution;
    const int direction = config.tracks[0].direction;
    const double stepBeats = StepLengthBeatsForResolution(resolution);
    long long longest = 1;
    long long cycle = 1;
    bool any = false;
    for (int pad = 0; pad < kPadsPerEngine; ++pad) {
        const TrackConfig &track = config.tracks[pad];
        longest = std::max<long long>(longest, std::max(track.stepCount, 1));
        if (!sounding[(std::size_t)pad]) continue;
        any = true;
        for (int count : {track.stepCount, track.velocityStepCount, track.lengthStepCount, track.tieStepCount,
                          track.shiftStepCount, track.repeatsStepCount}) {
            cycle = std::lcm(cycle, midi_export_detail::LanePeriod(count, direction));
            if ((double)cycle * stepBeats > kMidiExportMaxBeats) return (int)longest;
        }
    }
    if (!any) return (int)longest;
    // Swing delays every other 1/32 pair: an odd cycle would break the loop.
    if (config.swingPercent > 50 && ResolutionModifier(resolution) == 0 && 32 % ResolutionBaseDivision(resolution) == 0) {
        const int ticksPerStep = 32 / ResolutionBaseDivision(resolution);
        if (ticksPerStep < 4) cycle = std::lcm(cycle, (long long)(4 / ticksPerStep));
        if ((double)cycle * stepBeats > kMidiExportMaxBeats) return (int)longest;
    }
    return (int)cycle;
}

inline std::vector<std::uint8_t> ExportMidiPattern(const PatternDoc &pattern, int swingPercent,
                                                   const std::array<int, kPadsPerEngine> &padKeys, int channel,
                                                   const std::string &trackName) {
    using namespace oxo::engine;
    auto config = NewPatternSnapshot(pattern, swingPercent);
    std::vector<bool> sounding((std::size_t)kPadsPerEngine, false);
    for (int pad = 0; pad < kPadsPerEngine; ++pad) {
        TrackConfig &track = config->tracks[pad];
        std::fill(std::begin(track.probabilitySteps), std::end(track.probabilitySteps), 0);
        const int count = oxo::sampler::ClampInt(track.stepCount, 1, kStepCount);
        sounding[(std::size_t)pad] = std::any_of(track.gateSteps, track.gateSteps + count, [](int v) { return v > 0; });
    }
    const int cycleSteps = MidiExportCycleSteps(*config, sounding);
    const double stepBeats = StepLengthBeatsForResolution(config->tracks[0].resolution);
    const double endBeat = (double)cycleSteps * stepBeats;
    const long long endTick = std::llround(endBeat * kMidiExportTicksPerQuarter);

    struct Event {
        long long tick;
        bool on;
        int note;
        int velocity;
    };
    std::vector<Event> events;
    auto generated = std::make_unique<GeneratedEvents>();
    for (int pad = 0; pad < kPadsPerEngine; ++pad) {
        const int key = padKeys[(std::size_t)pad];
        if (!sounding[(std::size_t)pad] || key < 0 || key > 127) continue;
        // Contiguous one-step ranges over the cycle: every hit whose beat
        // falls in it, once (an early step 1 comes from the next cycle, a
        // late last step from the previous one: the loop closes).
        std::vector<StepIntent> hits;
        for (int step = 0; step < cycleSteps; ++step) {
            generated->Clear();
            GenerateTrackEvents(*config, pad, 0.0, step * stepBeats, (step + 1) * stepBeats, false, *generated);
            hits.insert(hits.end(), generated->stepIntents, generated->stepIntents + generated->stepIntentCount);
        }
        for (std::size_t i = 0; i < hits.size(); ++i) {
            const StepIntent &hit = hits[i];
            double length = hit.durationBeats;
            if (hit.tieMode > 0) {
                const double next = i + 1 < hits.size() ? hits[i + 1].startBeat : hits.front().startBeat + endBeat;
                length = next - hit.startBeat;
            }
            const long long on = std::llround(hit.startBeat * kMidiExportTicksPerQuarter);
            const long long off = std::min(endTick, std::max(on + 1, std::llround((hit.startBeat + length) *
                                                                                  kMidiExportTicksPerQuarter)));
            if (on < 0 || on >= endTick) continue;
            events.push_back({on, true, key, std::max(1, (int)hit.velocity)});
            events.push_back({off, false, key, 64});
        }
    }
    // Note-offs first on a shared tick: a retrigger never cuts itself.
    std::stable_sort(events.begin(), events.end(), [](const Event &a, const Event &b) {
        return a.tick != b.tick ? a.tick < b.tick : (!a.on && b.on);
    });

    using midi_export_detail::Be;
    using midi_export_detail::Vlq;
    std::vector<std::uint8_t> body;
    const std::uint8_t status = (std::uint8_t)(oxo::sampler::ClampInt(channel, 1, 16) - 1);
    if (!trackName.empty()) {
        body.insert(body.end(), {0x00, 0xFF, 0x03});
        Vlq(body, (std::uint32_t)trackName.size());
        body.insert(body.end(), trackName.begin(), trackName.end());
    }
    body.insert(body.end(), {0x00, 0xFF, 0x58, 0x04, 0x04, 0x02, 0x18, 0x08});
    long long tick = 0;
    for (const Event &event : events) {
        Vlq(body, (std::uint32_t)(event.tick - tick));
        tick = event.tick;
        body.push_back((std::uint8_t)((event.on ? 0x90 : 0x80) | status));
        body.push_back((std::uint8_t)event.note);
        body.push_back((std::uint8_t)event.velocity);
    }
    Vlq(body, (std::uint32_t)std::max(0LL, endTick - tick));
    body.insert(body.end(), {0xFF, 0x2F, 0x00});

    std::vector<std::uint8_t> file = {'M', 'T', 'h', 'd'};
    Be(file, 6, 4);
    Be(file, 0, 2);
    Be(file, 1, 2);
    Be(file, kMidiExportTicksPerQuarter, 2);
    file.insert(file.end(), {'M', 'T', 'r', 'k'});
    Be(file, (std::uint32_t)body.size(), 4);
    file.insert(file.end(), body.begin(), body.end());
    return file;
}

} // namespace drums
} // namespace oxo
