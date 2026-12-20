#pragma once

// Shared parameter-ID constants (processor <-> controller are separate
// components; these must agree).
//
// VST3 does not deliver raw MIDI CC / pitch-bend events to instruments: the
// host asks the controller (IMidiMapping) for a parameter per (channel,
// controller) and sends parameter changes instead. One hidden proxy
// parameter per channel x controller; the processor decodes the id back to
// (channel, controller) and feeds the kernel's MIDI path. Controllers 0..127
// are CCs, 128 = aftertouch (Vst::kAfterTouch), 129 = pitch bend
// (Vst::kPitchBend) — same numbering as Vst::ControllerNumbers.
//
// The AUTOMATABLE parameters are a second, separate block: one per MIDI-learn
// element of every PAD (64 = 4 engines x 16), the same destinations MIDI learn
// drives, titled "A1 LPF" and grouped in one unit per pad (see
// OxoDrumsController). id = base + slot * stride + element, stride 64 >=
// kMidiMapElementCount. Elements of features the panel hides (MUTE / SOLO /
// LFO DELAY) are not registered — they stay MIDI-learnable in the wire format
// only. The pad SENDS (kit fields) are elements of their pad like the rest.
// Sample's SCENE selector id is kept for a defensive decode only.

#include "DrumsCore/DrumsAutoParams.hpp"
#include "EngineCore/MidiMap.hpp"
#include "EngineCore/SamplerTypes.hpp"

#include <cstdint>

namespace oxo {

inline constexpr std::int32_t kMidiProxyControllerCount = 130; // 128 CCs + AT + PB
inline constexpr std::int32_t kMidiProxyChannelCount = 16;
inline constexpr std::int32_t kMidiProxyParamBase = 1000;

inline constexpr std::int32_t MidiProxyParamID(std::int32_t channel, std::int32_t controller) {
    return kMidiProxyParamBase + channel * kMidiProxyControllerCount + controller;
}

inline constexpr bool IsMidiProxyParamID(std::int32_t id) {
    return id >= kMidiProxyParamBase
        && id < kMidiProxyParamBase + kMidiProxyChannelCount * kMidiProxyControllerCount;
}

inline constexpr std::int32_t MidiProxyChannel(std::int32_t id) {
    return (id - kMidiProxyParamBase) / kMidiProxyControllerCount;
}

inline constexpr std::int32_t MidiProxyController(std::int32_t id) {
    return (id - kMidiProxyParamBase) % kMidiProxyControllerCount;
}

// ---- Automation parameters --------------------------------------------------

// Well clear of the proxy block above (1000 .. 1000 + 16 * 130).
inline constexpr std::int32_t kElementParamBase = 100000;
// 64 (was 32): one slot in Oxo Drums, so slot 0's ids are unchanged.
inline constexpr std::int32_t kElementParamSlotStride = 64; // >= kMidiMapElementCount

static_assert(oxo::sampler::kMidiMapElementCount <= kElementParamSlotStride,
              "element ids must fit one parameter-id stride per slot");

// Absolute elements (scene buttons, REC) have no slot, so no parameter;
// neither do the elements of features Simple hides.
inline constexpr bool IsAutomatableSlotElement(int element) {
    return element >= 0 && element < oxo::sampler::kMidiMapElementCount
        && !oxo::sampler::IsAbsoluteMidiMapElement(element)
        && element != oxo::sampler::kMidiMapMute
        && element != oxo::sampler::kMidiMapSolo
        && element != oxo::sampler::kMidiMapLfoDelay;
}

inline constexpr std::int32_t ElementParamID(int slotIndex, int element) {
    return kElementParamBase + (std::int32_t)slotIndex * kElementParamSlotStride
        + (std::int32_t)element;
}

inline constexpr std::int32_t kElementParamEnd =
    kElementParamBase + (std::int32_t)oxo::sampler::kSlotCount * kElementParamSlotStride;

inline constexpr bool IsElementParamID(std::int32_t id) {
    return id >= kElementParamBase && id < kElementParamEnd;
}

inline constexpr int ElementParamSlot(std::int32_t id) {
    return (int)((id - kElementParamBase) / kElementParamSlotStride);
}

inline constexpr int ElementParamElement(std::int32_t id) {
    return (int)((id - kElementParamBase) % kElementParamSlotStride);
}

// ---- Drums-level automation parameters (Global / Track 1..4 / Kit Send FX) --
//
// 200000 = Scene (kept at Sample's historical SCENE id), 200001 = Master Level,
// 200002 = Swing; 210000 + engine * 16 + field = Track Level / Mute / Solo /
// Pattern; 220000 + engine * 64 + fx * 16 + param = Kit Send FX A / B / C.
inline constexpr std::int32_t kSceneParamID = 200000;
inline constexpr std::int32_t kMasterOutputParamID = 200001;
inline constexpr std::int32_t kSwingParamID = 200002;
inline constexpr int kSceneParamStepCount = oxo::sampler::kMidiMapSceneCount - 1;

inline constexpr std::int32_t kTrackParamBase = 210000;
inline constexpr std::int32_t kTrackParamStride = 16;
inline constexpr std::int32_t kTrackParamEnd =
    kTrackParamBase + (std::int32_t)oxo::sampler::kEngineCount * kTrackParamStride;

inline constexpr std::int32_t kKitFxParamBase = 220000;
inline constexpr std::int32_t kKitFxParamEngineStride = 64;
inline constexpr std::int32_t kKitFxParamFxStride = 16;
inline constexpr std::int32_t kKitFxParamEnd =
    kKitFxParamBase + (std::int32_t)oxo::sampler::kEngineCount * kKitFxParamEngineStride;

inline constexpr std::int32_t DrumsAutoParamID(int index) {
    if (!oxo::drums::IsActiveDrumsAutoParam(index)) return -1;
    if (index == oxo::drums::kDrumsAutoScene) return kSceneParamID;
    if (index == oxo::drums::kDrumsAutoMasterOutput) return kMasterOutputParamID;
    if (index == oxo::drums::kDrumsAutoSwing) return kSwingParamID;
    if (oxo::drums::IsDrumsAutoTrackParam(index)) {
        return kTrackParamBase
            + (std::int32_t)oxo::drums::DrumsAutoTrackEngine(index) * kTrackParamStride
            + (std::int32_t)oxo::drums::DrumsAutoTrackField(index);
    }
    return kKitFxParamBase
        + (std::int32_t)oxo::drums::DrumsAutoKitFxEngine(index) * kKitFxParamEngineStride
        + (std::int32_t)oxo::drums::DrumsAutoKitFxSlot(index) * kKitFxParamFxStride
        + (std::int32_t)oxo::drums::DrumsAutoKitFxParam(index);
}

inline constexpr int DrumsAutoIndexFromParamID(std::int32_t id) {
    if (id == kSceneParamID) return oxo::drums::kDrumsAutoScene;
    if (id == kMasterOutputParamID) return oxo::drums::kDrumsAutoMasterOutput;
    if (id == kSwingParamID) return oxo::drums::kDrumsAutoSwing;
    if (id >= kTrackParamBase && id < kTrackParamEnd) {
        const int engine = (int)((id - kTrackParamBase) / kTrackParamStride);
        const int field = (int)((id - kTrackParamBase) % kTrackParamStride);
        if (field >= 0 && field < oxo::drums::kDrumsAutoTrackFieldCount) {
            return oxo::drums::DrumsAutoTrackIndex(engine, field);
        }
        return -1;
    }
    if (id >= kKitFxParamBase && id < kKitFxParamEnd) {
        const int rel = (int)(id - kKitFxParamBase);
        const int engine = rel / kKitFxParamEngineStride;
        const int fxRel = rel % kKitFxParamEngineStride;
        const int fx = fxRel / kKitFxParamFxStride;
        const int param = fxRel % kKitFxParamFxStride;
        if (fx >= 0 && fx < oxo::sampler::kFxCount && param >= 0 && param < oxo::sampler::kFxParamCount) {
            const int index = oxo::drums::DrumsAutoKitFxIndex(engine, fx, param);
            return oxo::drums::IsActiveDrumsAutoParam(index) ? index : -1;
        }
        return -1;
    }
    return -1;
}

inline constexpr bool IsDrumsAutoParamID(std::int32_t id) {
    return DrumsAutoIndexFromParamID(id) >= 0;
}

// The element's native value for a slot of a config (switches as 0/1,
// POSITION derived from the trim, the pad sends from the slot's kit).
inline int ElementValueInConfig(const oxo::sampler::EngineConfig &config, int slotIndex, int element) {
    return oxo::sampler::ReadConfigFieldForMidiMapElement(config, slotIndex, element);
}

// The element's value in a DEFAULT slot: the parameter default, so a host that
// resets a parameter lands on what a fresh kit has.
inline int DefaultElementValue(int element) {
    if (oxo::sampler::IsPadSendMidiMapElement(element)) return 0;
    return oxo::sampler::ReadSlotFieldForMidiMapElement(oxo::sampler::SlotConfig{}, element);
}

} // namespace oxo
