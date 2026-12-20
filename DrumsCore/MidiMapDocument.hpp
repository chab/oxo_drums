#pragma once

// MIDI-learn ELEMENTS on the DOCUMENT side: the SamplePresetSlotDoc field each
// slot element drives (the engine's twin is MidiMap.hpp's
// SlotFieldForMidiMapElement over SlotConfig). Used to mirror into a document
// the values the kernel applied to itself (mapped CCs, host automation): the
// DocumentHost for every pad, the Windows editor for its panel's slot. The pad
// SENDS are kit fields: not here (DocumentHost writes them).

#include "../EngineCore/MidiMap.hpp"
#include "../EngineCore/SamplePresetCodec.hpp"

namespace oxo {
namespace drums {

// The DOCUMENT field an element drives (the engine has its own
// `SlotFieldForMidiMapElement` over SlotConfig; this is the preset side, used
// to mirror the CC moves the kernel already applied to itself).
inline int *MidiLearnSlotField(oxo::sampler::SamplePresetSlotDoc &slot, int element) {
    switch (element) {
        case oxo::sampler::kMidiMapCoarse: return &slot.coarse;
        case oxo::sampler::kMidiMapEnvAttack: return &slot.envAttack;
        case oxo::sampler::kMidiMapEnvRelease: return &slot.envRelease;
        case oxo::sampler::kMidiMapFilterGain: return &slot.filterGain;
        case oxo::sampler::kMidiMapFilterHpf: return &slot.filterHpf;
        case oxo::sampler::kMidiMapFilterLpf: return &slot.filterLpf;
        case oxo::sampler::kMidiMapFine: return &slot.fine;
        case oxo::sampler::kMidiMapLfoDelay: return &slot.lfoDelay;
        case oxo::sampler::kMidiMapLfoDepth: return &slot.lfoDepth;
        case oxo::sampler::kMidiMapLfoRate: return &slot.lfoRate;
        case oxo::sampler::kMidiMapOctave: return &slot.octave;
        case oxo::sampler::kMidiMapOutputLevel: return &slot.outputLevel;
        case oxo::sampler::kMidiMapOutputPan: return &slot.outputPan;
        case oxo::sampler::kMidiMapOutputSpread: return &slot.outputSpread;
        case oxo::sampler::kMidiMapSampleEndPm: return &slot.sampleEndPm;
        case oxo::sampler::kMidiMapSampleLoopPm: return &slot.sampleLoopPm;
        case oxo::sampler::kMidiMapSampleStartPm: return &slot.sampleStartPm;
        case oxo::sampler::kMidiMapEnvDecay: return &slot.envDecay;
        case oxo::sampler::kMidiMapEnvSustain: return &slot.envSustain;
        case oxo::sampler::kMidiMapFilterEnv: return &slot.filterEnv;
        case oxo::sampler::kMidiMapFilterLpfReso: return &slot.filterLpfReso;
        case oxo::sampler::kMidiMapFilterKeyToLpf: return &slot.filterKeyToLpf;
        case oxo::sampler::kMidiMapEnv2Attack: return &slot.env2Attack;
        case oxo::sampler::kMidiMapEnv2Decay: return &slot.env2Decay;
        case oxo::sampler::kMidiMapEnv2Sustain: return &slot.env2Sustain;
        case oxo::sampler::kMidiMapEnv2Release: return &slot.env2Release;
        default: return nullptr;
    }
}

// POSITION / TRIM START / TRIM END are derived from the trim (engine:
// Read/WriteDerivedMidiMapElement); the document slot carries the same fields.
// SAMPLE DELAY is derived too (knob position <-> stored samples).
inline oxo::sampler::SlotConfig TrimConfigForDoc(const oxo::sampler::SamplePresetSlotDoc &slot) {
    oxo::sampler::SlotConfig config;
    config.sampleLengthSmpl = slot.sampleLengthSmpl;
    config.sampleStartSmpl = slot.sampleStartSmpl;
    config.sampleEndSmpl = slot.sampleEndSmpl;
    config.sampleSingleCycleSmpl = slot.sampleSingleCycleSmpl;
    config.outputSampleDelay = slot.outputSampleDelay;
    return config;
}

// MUTE / SOLO are bool in the document too (engine:
// `SlotSwitchFieldForMidiMapElement`).
inline bool *MidiLearnSlotSwitchField(oxo::sampler::SamplePresetSlotDoc &slot, int element) {
    switch (element) {
        case oxo::sampler::kMidiMapMute: return &slot.mute;
        case oxo::sampler::kMidiMapSolo: return &slot.solo;
        case oxo::sampler::kMidiMapFilterBypass: return &slot.filterBypass;
        default: return nullptr;
    }
}

// The document slot's current value for an element, switches as 0/1 (the
// automation diff reads every element through this).
inline int MidiLearnSlotValue(oxo::sampler::SamplePresetSlotDoc &slot, int element) {
    if (oxo::sampler::IsDerivedMidiMapElement(element)) {
        return oxo::sampler::ReadDerivedMidiMapElement(TrimConfigForDoc(slot), element);
    }
    if (const bool *switchField = MidiLearnSlotSwitchField(slot, element)) {
        return oxo::sampler::MidiMapElementValueForSwitchField(element, *switchField);
    }
    const int *field = MidiLearnSlotField(slot, element);
    return field != nullptr ? *field : 0;
}

// Mirrors one kernel-applied value into the document slot, whatever the
// field's type. false = unknown element or the value was already there.
inline bool WriteMidiLearnSlotField(oxo::sampler::SamplePresetSlotDoc &slot, int element, int value) {
    if (oxo::sampler::IsDerivedMidiMapElement(element)) {
        oxo::sampler::SlotConfig config = TrimConfigForDoc(slot);
        if (!oxo::sampler::WriteDerivedMidiMapElement(config, element, value)) return false;
        slot.sampleStartSmpl = config.sampleStartSmpl;
        slot.sampleEndSmpl = config.sampleEndSmpl;
        slot.outputSampleDelay = config.outputSampleDelay;
        return true;
    }
    if (bool *switchField = MidiLearnSlotSwitchField(slot, element)) {
        const bool on = oxo::sampler::SwitchFieldValueForMidiMapElement(element, value);
        if (*switchField == on) return false;
        *switchField = on;
        return true;
    }
    int *field = MidiLearnSlotField(slot, element);
    if (field == nullptr || *field == value) return false;
    *field = value;
    return true;
}

} // namespace drums
} // namespace oxo
