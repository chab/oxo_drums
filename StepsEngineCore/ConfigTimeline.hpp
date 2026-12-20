#pragma once

// ConfigTimeline: a committed base (config + anchor beat) plus a small,
// ordered set of pending future changes. Armed scene/pattern launches are
// entries with hasConfig; resyncs are entries with anchorReset. Reading the
// future (negative MIDI out offsets) is a plain lookup at a shifted beat -
// no pre-apply masks, no scoped swaps.
//
// Fixed capacity, no heap: realtime-safe by construction.

#include "EngineTypes.hpp"

namespace oxo {
namespace engine {

inline constexpr int kTimelineEntryLimit = 4;
inline constexpr double kTimelineBeatEpsilon = 1.0e-6;

struct TimelineEntry {
    double effectiveBeat = 0.0;
    bool hasConfig = false;
    bool anchorReset = false;
    // Tracks whose notes the reconciler must flush at the crossing.
    // Literal mask: 0 = flush nothing (unmasked tracks hand ringing notes
    // over to the new config). Launches mask gate-silent tracks only;
    // resync entries use all-ones.
    std::uint32_t flushTrackMask = 0;
    ConfigSnapshot config;
};

class ConfigTimeline {
public:
    void Reset(const ConfigSnapshot &baseConfig) {
        baseConfig_ = baseConfig;
        committedAnchorBeat_ = 0.0;
        committedStartBeat_ = -kTimelineUnboundedBeat;
        entryCount_ = 0;
    }

    const ConfigSnapshot &BaseConfig() const { return baseConfig_; }

    // Immediate (non-scheduled) config change; pending entries stay armed.
    void SetBaseConfig(const ConfigSnapshot &config) { baseConfig_ = config; }

    double CommittedAnchorBeat() const { return committedAnchorBeat_; }

    // Adapter-side re-anchor (transport start / relocate / host loop wrap):
    // step numbering restarts at `beat` regardless of absolute song position.
    void SetCommittedAnchorBeat(double beat) { committedAnchorBeat_ = beat; }

    // OXO DRUMS — step OWNERSHIP (SHIFT / REPEATS): a step belongs to the
    // config in effect at its unshifted beat; it never sounds before that
    // config's start (an early step is clamped onto it) nor at / after the
    // next change (a late hit there is dropped). The committed base's start
    // = the last committed entry's beat; the adapter clears it on a
    // transport start / relocate and moves it with a host loop wrap.
    double CommittedStartBeat() const { return committedStartBeat_; }
    void SetCommittedStartBeat(double beat) { committedStartBeat_ = beat; }

    // Start of the ownership span holding `beat`: the last entry at or
    // before it, else the committed base's start.
    double ConfigStartAt(double beat) const {
        double start = committedStartBeat_;
        for (int i = 0; i < entryCount_; i++) {
            if (entries_[i].effectiveBeat > beat + kTimelineBeatEpsilon) break;
            start = entries_[i].effectiveBeat;
        }
        return start;
    }

    // The first entry after `beat` (a launch or a resync ends the span).
    double NextChangeAfter(double beat) const {
        for (int i = 0; i < entryCount_; i++) {
            if (entries_[i].effectiveBeat > beat + kTimelineBeatEpsilon) return entries_[i].effectiveBeat;
        }
        return kTimelineUnboundedBeat;
    }

    int EntryCount() const { return entryCount_; }

    const TimelineEntry &EntryAt(int index) const { return entries_[index]; }

    // Keeps entries sorted by effectiveBeat. Entries at an equal beat keep
    // insertion order, and lookups pick the last matching one, so arming
    // order defines apply order at the same beat (scene, then pattern).
    bool Insert(const TimelineEntry &entry) {
        TimelineEntry *slot = InsertSlot(entry.effectiveBeat);
        if (slot == nullptr) {
            return false;
        }
        *slot = entry;
        return true;
    }

    // OXO DRUMS — in-place Insert: an entry holds a whole ConfigSnapshot
    // (~230 KB), too big for a stack temporary on the iOS audio thread.
    // Returns the slot at its sorted place, flags cleared and `config` left
    // as is (fill it when setting hasConfig); nullptr when full.
    TimelineEntry *InsertSlot(double effectiveBeat) {
        if (entryCount_ >= kTimelineEntryLimit) {
            return nullptr;
        }
        int insertIndex = entryCount_;
        while (insertIndex > 0 &&
               entries_[insertIndex - 1].effectiveBeat > effectiveBeat + kTimelineBeatEpsilon) {
            entries_[insertIndex] = entries_[insertIndex - 1];
            insertIndex--;
        }
        entryCount_++;
        TimelineEntry &slot = entries_[insertIndex];
        slot.effectiveBeat = effectiveBeat;
        slot.hasConfig = false;
        slot.anchorReset = false;
        slot.flushTrackMask = 0;
        return &slot;
    }

    bool RemoveAt(int index) {
        if (index < 0 || index >= entryCount_) {
            return false;
        }
        for (int i = index; i < entryCount_ - 1; i++) {
            entries_[i] = entries_[i + 1];
        }
        entryCount_--;
        return true;
    }

    void ClearPending() { entryCount_ = 0; }

    // Config in effect at `beat`: the last config-carrying entry with
    // effectiveBeat <= beat (inclusive, epsilon-tolerant), else the base.
    const ConfigSnapshot &ConfigAtBeat(double beat) const {
        const ConfigSnapshot *result = &baseConfig_;
        for (int i = 0; i < entryCount_; i++) {
            if (entries_[i].effectiveBeat > beat + kTimelineBeatEpsilon) {
                break;
            }
            if (entries_[i].hasConfig) {
                result = &entries_[i].config;
            }
        }
        return *result;
    }

    // Anchor (step numbering origin) in effect at `beat`: the last anchor
    // reset with effectiveBeat <= beat, else the committed anchor.
    double AnchorBeatAt(double beat) const {
        double anchorBeat = committedAnchorBeat_;
        for (int i = 0; i < entryCount_; i++) {
            if (entries_[i].effectiveBeat > beat + kTimelineBeatEpsilon) {
                break;
            }
            if (entries_[i].anchorReset) {
                anchorBeat = entries_[i].effectiveBeat;
            }
        }
        return anchorBeat;
    }

    // Fold every entry with effectiveBeat <= beat into the committed base
    // and drop it. Lookups before and after committing agree; this only
    // keeps the pending set small as wall time passes targets.
    void CommitUpTo(double beat) {
        int commitCount = 0;
        for (int i = 0; i < entryCount_; i++) {
            if (entries_[i].effectiveBeat > beat + kTimelineBeatEpsilon) {
                break;
            }
            if (entries_[i].hasConfig) {
                baseConfig_ = entries_[i].config;
            }
            if (entries_[i].anchorReset && entries_[i].effectiveBeat > committedAnchorBeat_) {
                committedAnchorBeat_ = entries_[i].effectiveBeat;
            }
            if (entries_[i].effectiveBeat > committedStartBeat_) {
                committedStartBeat_ = entries_[i].effectiveBeat;
            }
            commitCount++;
        }
        if (commitCount > 0) {
            for (int i = 0; i < entryCount_ - commitCount; i++) {
                entries_[i] = entries_[i + commitCount];
            }
            entryCount_ -= commitCount;
        }
    }

private:
    ConfigSnapshot baseConfig_{};
    double committedAnchorBeat_ = 0.0;
    double committedStartBeat_ = -kTimelineUnboundedBeat;
    int entryCount_ = 0;
    TimelineEntry entries_[kTimelineEntryLimit] = {};
};

} // namespace engine
} // namespace oxo
