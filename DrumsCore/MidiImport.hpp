#pragma once

// MIDI FILE IMPORT: a Standard MIDI File (SMF 0 / 1 / 2, e.g. a clip dragged
// out of Live or Logic) -> ONE pattern of an engine (the pattern menu's
// "Import MIDI file...", a `.mid` dropped on the sequencer). The pattern is
// REPLACED whole (MakeDefaultPattern), then:
//
//   - every track and channel merged; ticks / PPQ only (tempo ignored);
//   - NOTE -> PAD: a kit starts on a C, so the clip is read through windows
//     of 16 notes starting at a C (0, 12, ... 120) laid onto the pads
//     from 36 (kDefaultPadBaseNote): offset = 36 - C, a note lands on the
//     pad whose `slot.key` == note + offset. The window holding the most
//     HITS wins; tie: offset 0 when among the best (the clip already speaks
//     our notes: live playback from the DAW and the import agree), else the
//     HIGHER C. Notes outside it are skipped (`skippedRange`);
//   - GRID: SMF stores no grid. 1/16 by default; 1/16T or 1/32 when they fit
//     clearly more note-ons (within 5% of a 1/16) — at least
//     max(1, 10% of the notes) more, so one stray flam keeps 1/16;
//   - each note-on -> the nearest step, the remainder -> the SHIFT lane
//     (hundredths of a step; |shift| < kMidiShiftThreshold = 0: the groove
//     stays, the noise goes). A note rounding onto the loop's end wraps to
//     step 1 (early hit on the downbeat). Velocity -> VELOCITY lane, length
//     -> the GATE note length (nearest step, >= 1, cut by the pad's next
//     note). Two hits of a pad on one step: the louder stays (`merged`);
//   - LENGTH: the bars holding note-ons (the file carries no clip length:
//     a trailing empty bar is lost), at most 8 (kMidiImportMaxBars) WHOLE
//     bars within 128 steps (1/32 = 4 bars, 4/4 1/16T = 5 bars = 120 steps);
//     bar = the FIRST time signature (default 4/4).
//     Every lane of every pad gets that last step. Notes past it are
//     skipped (`skippedLength`).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "DrumsDocument.hpp"

namespace oxo {
namespace drums {

inline constexpr int kMidiImportMaxBars = 8;
inline constexpr int kMidiShiftThreshold = 3;

enum class MidiImportStatus { kSuccess = 0, kNotMidi, kUnsupported, kNoNotes };

struct MidiNote {
    long long tick = 0;
    int channel = 0;
    int note = 0;
    int velocity = 0;
    long long lengthTicks = -1; // -1 = never released
};

struct MidiFileData {
    int ticksPerQuarter = 0;
    int timeSigNumerator = 4;
    int timeSigDenominator = 4;
    std::vector<MidiNote> notes; // by tick
};

namespace midi_detail {

struct Reader {
    const std::uint8_t *data;
    std::size_t size;
    std::size_t pos = 0;
    bool Has(std::size_t n) const { return pos <= size && size - pos >= n; }
    std::uint32_t Be(int bytes) {
        std::uint32_t value = 0;
        for (int i = 0; i < bytes; ++i) value = (value << 8) | data[pos++];
        return value;
    }
    // A variable-length quantity (4 bytes max); false past the end.
    bool Vlq(std::uint32_t &value) {
        value = 0;
        for (int i = 0; i < 4; ++i) {
            if (!Has(1)) return false;
            const std::uint8_t byte = data[pos++];
            value = (value << 7) | (byte & 0x7F);
            if ((byte & 0x80) == 0) return true;
        }
        return false;
    }
};

struct TimeSignature {
    long long tick = -1;
    int numerator = 4;
    int denominator = 4;
};

// One MTrk: its notes appended (paired per channel + note, first in first
// out; a note-on over a held one closes it). A truncated track keeps what
// came before the break.
inline void ParseTrack(Reader track, std::vector<MidiNote> &notes, TimeSignature &signature) {
    long long tick = 0;
    std::uint8_t running = 0;
    std::vector<std::vector<std::size_t>> open(16 * 128);
    auto close = [&](int channel, int note) {
        std::vector<std::size_t> &held = open[(std::size_t)(channel * 128 + note)];
        if (held.empty()) return;
        MidiNote &n = notes[held.front()];
        n.lengthTicks = tick - n.tick;
        held.erase(held.begin());
    };
    while (track.Has(1)) {
        std::uint32_t delta = 0;
        if (!track.Vlq(delta) || !track.Has(1)) break;
        tick += delta;
        std::uint8_t status = track.data[track.pos];
        if (status & 0x80) {
            ++track.pos;
        } else if (running != 0) {
            status = running;
        } else {
            break;
        }
        if (status == 0xFF) {
            if (!track.Has(1)) break;
            const std::uint8_t type = track.data[track.pos++];
            std::uint32_t length = 0;
            if (!track.Vlq(length) || !track.Has(length)) break;
            if (type == 0x58 && length >= 2 && (signature.tick < 0 || tick < signature.tick)) {
                const int numerator = track.data[track.pos];
                const int power = track.data[track.pos + 1];
                if (numerator > 0 && power <= 6) signature = {tick, numerator, 1 << power};
            }
            track.pos += length;
            running = 0;
            if (type == 0x2F) break;
            continue;
        }
        if (status == 0xF0 || status == 0xF7) {
            std::uint32_t length = 0;
            if (!track.Vlq(length) || !track.Has(length)) break;
            track.pos += length;
            running = 0;
            continue;
        }
        if (status >= 0xF0) break; // no other system message belongs in a file
        running = status;
        const int type = status & 0xF0;
        const int channel = status & 0x0F;
        const std::size_t dataBytes = (type == 0xC0 || type == 0xD0) ? 1 : 2;
        if (!track.Has(dataBytes)) break;
        const int note = track.data[track.pos] & 0x7F;
        const int velocity = dataBytes == 2 ? (track.data[track.pos + 1] & 0x7F) : 0;
        track.pos += dataBytes;
        if (type == 0x90 && velocity > 0) {
            close(channel, note);
            MidiNote n;
            n.tick = tick;
            n.channel = channel;
            n.note = note;
            n.velocity = velocity;
            open[(std::size_t)(channel * 128 + note)].push_back(notes.size());
            notes.push_back(n);
        } else if (type == 0x80 || type == 0x90) {
            close(channel, note);
        }
    }
}

} // namespace midi_detail

inline MidiImportStatus ParseMidiFile(const std::uint8_t *bytes, std::size_t size, MidiFileData &out) {
    out = MidiFileData{};
    if (bytes == nullptr) return MidiImportStatus::kNotMidi;
    midi_detail::Reader reader{bytes, size};
    if (!reader.Has(14) || std::string((const char *)bytes, 4) != "MThd") return MidiImportStatus::kNotMidi;
    reader.pos = 4;
    const std::uint32_t headerLength = reader.Be(4);
    if (headerLength < 6 || !reader.Has(headerLength)) return MidiImportStatus::kNotMidi;
    reader.Be(2); // format: 0 / 1 / 2 all merged
    reader.Be(2); // track count: the chunks are walked instead
    const std::uint32_t division = reader.Be(2);
    if (division & 0x8000) return MidiImportStatus::kUnsupported; // SMPTE time
    if (division == 0) return MidiImportStatus::kNotMidi;
    out.ticksPerQuarter = (int)division;
    reader.pos = 8 + headerLength;
    midi_detail::TimeSignature signature;
    while (reader.Has(8)) {
        const bool isTrack = std::string((const char *)bytes + reader.pos, 4) == "MTrk";
        reader.pos += 4;
        const std::uint32_t length = reader.Be(4);
        const std::size_t available = std::min<std::size_t>(length, size - reader.pos);
        if (isTrack) midi_detail::ParseTrack({bytes + reader.pos, available}, out.notes, signature);
        reader.pos += available;
    }
    if (signature.tick >= 0) {
        out.timeSigNumerator = signature.numerator;
        out.timeSigDenominator = signature.denominator;
    }
    std::stable_sort(out.notes.begin(), out.notes.end(),
                     [](const MidiNote &a, const MidiNote &b) { return a.tick < b.tick; });
    return MidiImportStatus::kSuccess;
}

struct MidiImportResult {
    MidiImportStatus status = MidiImportStatus::kNotMidi;
    PatternDoc pattern;   // on success
    int resolution = 16;  // steps core encoding
    int steps = 0;        // the pattern's last step
    int bars = 0;
    int transpose = 0;    // semitones added to the file's notes
    int placed = 0;
    int skippedRange = 0; // no pad for the note
    int skippedLength = 0; // past the bars / kStepCount steps
    int merged = 0;       // a louder hit of the pad held the step
};

// The note offset (see the header): every C window, the most hits, offset 0
// on a tie, else the higher C.
inline int MidiImportTranspose(const std::vector<MidiNote> &notes, const std::array<int, kPadsPerEngine> &padKeys) {
    auto score = [&](int offset) {
        int hits = 0;
        for (const MidiNote &n : notes) {
            hits += std::find(padKeys.begin(), padKeys.end(), n.note + offset) != padKeys.end() ? 1 : 0;
        }
        return hits;
    };
    const int base = oxo::sampler::kDefaultPadBaseNote;
    int bestOffset = 0;
    int bestScore = score(0);
    for (int c = 120; c >= 0; c -= 12) {
        const int hits = score(base - c);
        if (hits > bestScore) {
            bestScore = hits;
            bestOffset = base - c;
        }
    }
    return bestOffset;
}

inline MidiImportResult ImportMidiPattern(const std::uint8_t *bytes, std::size_t size,
                                          const std::array<int, kPadsPerEngine> &padKeys, int patternIndex) {
    MidiImportResult result;
    MidiFileData file;
    result.status = ParseMidiFile(bytes, size, file);
    if (result.status != MidiImportStatus::kSuccess) return result;
    if (file.notes.empty()) {
        result.status = MidiImportStatus::kNoNotes;
        return result;
    }
    result.transpose = MidiImportTranspose(file.notes, padKeys);
    struct Hit {
        const MidiNote *note;
        int pad;
    };
    std::vector<Hit> hits;
    for (const MidiNote &n : file.notes) {
        const auto key = std::find(padKeys.begin(), padKeys.end(), n.note + result.transpose);
        if (key == padKeys.end()) ++result.skippedRange;
        else hits.push_back({&n, (int)(key - padKeys.begin())});
    }
    if (hits.empty()) {
        result.status = MidiImportStatus::kNoNotes;
        return result;
    }

    // GRID: 1/16 unless a finer one fits clearly more note-ons.
    const double ppq = (double)file.ticksPerQuarter;
    // 5% of a 1/16 (1.2 ticks at Live's 96 PPQ): drawn notes sit exactly on
    // their grid; 16ths swung near 1/16T (30 ticks for 32) must not read as
    // triplets.
    const double tolerance = ppq * 0.0125;
    auto fits = [&](int resolution) {
        const double stepTicks = ppq * oxo::engine::StepLengthBeatsForResolution(resolution);
        int count = 0;
        for (const Hit &hit : hits) {
            const double t = (double)hit.note->tick;
            count += std::fabs(t - std::round(t / stepTicks) * stepTicks) <= tolerance ? 1 : 0;
        }
        return count;
    };
    const int margin = std::max(1, (int)std::ceil(0.1 * (double)hits.size()));
    int bestFits = fits(16);
    for (int candidate : {216, 32}) {
        const int count = fits(candidate);
        if (count >= bestFits + margin) {
            bestFits = count;
            result.resolution = candidate;
        }
    }

    // LENGTH: the bars holding note-ons, kMidiImportMaxBars / kStepCount steps at most.
    const double stepTicks = ppq * oxo::engine::StepLengthBeatsForResolution(result.resolution);
    const double barTicks = ppq * 4.0 * (double)file.timeSigNumerator / (double)file.timeSigDenominator;
    long long lastBar = 0;
    for (const Hit &hit : hits) lastBar = std::max(lastBar, (long long)std::floor((double)hit.note->tick / barTicks));
    result.bars = (int)std::min<long long>(lastBar + 1, kMidiImportMaxBars);
    while (result.bars > 1 && (double)result.bars * barTicks / stepTicks > (double)kStepCount + 0.5) --result.bars;
    result.steps = oxo::sampler::ClampInt((int)std::lround((double)result.bars * barTicks / stepTicks), 1, kStepCount);

    // Steps per pad: (step, shift, velocity, length); the louder hit wins.
    struct Cell {
        int velocity = 0;
        int shift = 0;
        int length = 1;
    };
    std::vector<std::array<Cell, kStepCount>> cells((std::size_t)kPadsPerEngine);
    const double clipTicks = std::min((double)result.bars * barTicks, (double)result.steps * stepTicks);
    for (const Hit &hit : hits) {
        const double t = (double)hit.note->tick;
        if (t >= clipTicks) {
            ++result.skippedLength;
            continue;
        }
        const double position = t / stepTicks;
        long long step = std::llround(position);
        int shift = (int)std::lround((position - (double)step) * 100.0);
        if (std::abs(shift) < kMidiShiftThreshold) shift = 0;
        if (step >= result.steps) step = 0; // an early hit on the loop's downbeat
        Cell &cell = cells[(std::size_t)hit.pad][(std::size_t)step];
        if (cell.velocity > 0) {
            ++result.merged;
            if (hit.note->velocity <= cell.velocity) continue;
        }
        cell.velocity = hit.note->velocity;
        cell.shift = oxo::sampler::ClampInt(shift, -oxo::engine::kShiftStepMax, oxo::engine::kShiftStepMax);
        cell.length = hit.note->lengthTicks < 0
            ? 1
            : std::max(1, (int)std::lround((double)hit.note->lengthTicks / stepTicks));
    }

    result.pattern = MakeDefaultPattern(patternIndex);
    result.pattern.resolution = result.resolution;
    for (int pad = 0; pad < kPadsPerEngine; ++pad) {
        PadLanesDoc &lanes = result.pattern.pads[(std::size_t)pad];
        for (LaneDoc &lane : lanes.lanes) lane.lastStep = result.steps;
        const std::array<Cell, kStepCount> &row = cells[(std::size_t)pad];
        for (int step = 0; step < result.steps; ++step) {
            const Cell &cell = row[(std::size_t)step];
            if (cell.velocity == 0) continue;
            int next = step + 1;
            while (next < result.steps && row[(std::size_t)next].velocity == 0) ++next;
            lanes.lanes[kLaneGate].steps[(std::size_t)step] = std::min(cell.length, next - step);
            lanes.lanes[kLaneVelocity].steps[(std::size_t)step] = cell.velocity;
            lanes.lanes[kLaneShift].steps[(std::size_t)step] = cell.shift;
            ++result.placed;
        }
    }
    return result;
}

} // namespace drums
} // namespace oxo
