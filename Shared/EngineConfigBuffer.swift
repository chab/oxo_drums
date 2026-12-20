//
//  EngineConfigBuffer.swift
//  Shared between the standalone app and the AU extension.
//
//  Encodes a SamplePreset into the flat int32 buffer the kernel decodes
//  with EngineCore/ConfigBuffer.hpp. KEEP THE FIELD ORDER IN SYNC.
//

import Foundation

enum EngineConfigBuffer {

    static let slotFieldCount = 82
    static let totalCount = 2 + SamplePreset.slotCount * slotFieldCount // 84

    static func encode(_ preset: SamplePreset) -> [Int32] {
        var values = [Int32]()
        values.reserveCapacity(totalCount)
        values.append(preset.mode.engineValue)
        values.append(Int32(clamping: preset.masterOutputDb))
        for slot in [preset.slot] {
            values.append(Int32(clamping: slot.sampleLengthSmpl))
            values.append(Int32(clamping: slot.sampleStartSmpl))
            values.append(Int32(clamping: slot.sampleEndSmpl))
            values.append(Int32(clamping: slot.sampleStartPm))
            values.append(Int32(clamping: slot.sampleEndPm))
            values.append(Int32(clamping: slot.sampleLoopPm))
            values.append(Int32(clamping: slot.sampleStartOffsetSmpl))
            values.append(Int32(clamping: slot.sampleEndOffsetSmpl))
            values.append(Int32(clamping: slot.sampleLoopOffsetSmpl))
            values.append(Int32(clamping: slot.sampleGainDb))
            values.append(slot.loopMode.engineValue)
            values.append(Int32(clamping: slot.loopCrossfadePerc))
            values.append(Int32(clamping: slot.randomStartPerc))
            values.append(slot.mute ? 1 : 0)
            values.append(slot.solo ? 1 : 0)
            values.append(Int32(clamping: slot.rootKey))
            values.append(Int32(clamping: slot.octave))
            values.append(Int32(clamping: slot.coarse))
            values.append(Int32(clamping: slot.fine))
            values.append(Int32(clamping: slot.lfoRate))
            values.append(Int32(clamping: slot.lfoDepth))
            values.append(Int32(clamping: slot.lfoDelay))
            values.append(slot.lfoTarget.engineValue)
            values.append(slot.lfoPhaseMode.engineValue)
            values.append(Int32(clamping: slot.filterHpf))
            values.append(Int32(clamping: slot.filterGain))
            values.append(Int32(clamping: slot.filterLpf))
            values.append(Int32(clamping: slot.filterVelToEnv))
            values.append(Int32(clamping: slot.filterHpfReso))
            values.append(Int32(clamping: slot.filterLpfReso))
            values.append(Int32(clamping: slot.envAttack))
            values.append(Int32(clamping: slot.envRelease))
            values.append(Int32(clamping: slot.outputSpread))
            values.append(Int32(clamping: slot.outputPan))
            values.append(Int32(clamping: slot.outputLevel))
            values.append(Int32(clamping: slot.channel))
            values.append(Int32(clamping: slot.key))
            values.append(Int32(clamping: slot.velToLevel))
            values.append(slot.synthVoiceMode.engineValue)
            values.append(Int32(clamping: slot.portamentoTime))
            values.append(slot.output.engineValue)
            values.append(Int32(clamping: slot.envDecay))
            values.append(Int32(clamping: slot.envSustain))
            values.append(Int32(clamping: slot.filterEnv))
            values.append(Int32(clamping: slot.filterKeyToLpf))
            values.append(slot.filterBypass ? 1 : 0)
            values.append(Int32(clamping: slot.sampleSingleCycleSmpl))
            values.append(Int32(clamping: slot.chorusMode))
            values.append(Int32(clamping: slot.filterLpfSlopeDb))
            values.append(slot.eq.on ? 1 : 0)
            values.append(slot.filterHighQuality ? 1 : 0)
            values.append(Int32(clamping: slot.polyVoiceCount))
            values.append(Int32(clamping: slot.outputSampleDelay))
            values.append(Int32(clamping: slot.filterBassComp))
            // EQ bands: on, frequency x10 (Hz), gain x10 (dB), Q x1000 — the
            // engine's integer units (EngineCore/SamplerTypes.hpp EqBandConfig).
            for band in slot.eq.bands.prefix(EqSettings.bandCount) {
                values.append(band.on ? 1 : 0)
                values.append(Int32(clamping: Int((band.freqHz * 10).rounded())))
                values.append(Int32(clamping: Int((band.gainDb * 10).rounded())))
                values.append(Int32(clamping: Int((band.q * 1000).rounded())))
            }
            // Filter ENV source (0 ENV, 1 ENV2, 2 -ENV2) + the ENV2 ADSR.
            values.append(slot.filterEnvSource.engineValue)
            values.append(Int32(clamping: slot.env2Attack))
            values.append(Int32(clamping: slot.env2Decay))
            values.append(Int32(clamping: slot.env2Sustain))
            values.append(Int32(clamping: slot.env2Release))
            // ANALOG: VOICE TUNING amount.
            values.append(Int32(clamping: slot.analog))
            // EQ output gain x10 (dB).
            values.append(Int32(clamping: Int((slot.eq.gainDb * 10).rounded())))
            // ONE-SHOT (OXO DRUMS: the engine's field 78 — 77, choke group,
            // is the pad's own and never in this buffer; DocumentHost maps it).
            values.append(slot.oneShot ? 1 : 0)
            // EQ LFO on band 3's frequency (engine fields 79 / 80).
            values.append(Int32(clamping: slot.eq.lfoSpeed))
            values.append(Int32(clamping: slot.eq.lfoDepth))
            // EQ LOW CUT: ON, frequency x10 (engine fields 81 / 82).
            values.append(slot.eq.lowCut.on ? 1 : 0)
            values.append(Int32(clamping: Int((slot.eq.lowCut.freqHz * 10).rounded())))
        }
        return values
    }
}
