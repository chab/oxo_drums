//
//  OxoSimpleFeatures.swift
//  Shared between the standalone app and the AU extension.
//
//  HIDE, NEVER DELETE (see AGENTS.md): every Oxo Sample control the Simple
//  design drops stays in the code behind one of these compile-time flags,
//  so a parent fix still lands in live code and re-enabling is one line.
//

enum SimpleFeatures {
    /// VEL>ENV and VEL>LEVEL mini knobs over ENV / LEVEL (kept, user
    /// decision — the mockup just omits them).
    static let showsVelocityMiniKnobs = true
    /// PORTAMENTO mini knob over COARSE (MONO slots only, like Sample).
    static let showsPortamentoKnob = true
    /// OXO DRUMS: Simple's Free-tier UNLOCK overlay over LFO / FILTER / ENV
    /// stays OFF — the Drums free tier (iPad only) locks the WHOLE sampler
    /// panel except pad 1 of engine 1 (`DrumsPadColumn`,
    /// `DrumsStore.selectedPadIsFreeTierPad`) with the same `UnlockOverlay`
    /// view.
    static let showsUnlockOverlay = false
    /// OXO DRUMS: no CLEAR / LOAD on the wave row (clear = pad right-click,
    /// load = Browser / drag & drop); the EQ button takes LOAD's place on the
    /// wave row and leaves the top bar (mockup). `<` / `>` stay.
    static let showsWaveClearLoadButtons = false
    static var eqButtonOnWaveRow: Bool { !showsWaveClearLoadButtons }
    /// ROUND-ROBIN layer controls on the wave strip's info line (right of
    /// the file name): the `n/N` layer menu and `-` appear with 2+ layers on
    /// both products; the `+` (LOAD SAMPLE dialog, add a layer) is Oxo
    /// Simple's — Oxo Drums adds layers through multi-file drops and hides it.
    static let showsSampleLayerAddButton = false
    /// OXO DRUMS: no VOICE TUNING chip in the top bar (the dialog, table and
    /// kernel path stay); its slot closes and the Drums top bar puts the
    /// SWING knob + RESYNC button in the freed zone (`DrumsL.TopBar`).
    static let showsVoiceTuningButton = false
    /// OXO DRUMS: no preview (play) button beside the logo — the Drums REC
    /// button (live step record) takes its spot (`DrumsL.TopBar.rec`).
    static let showsTopBarPlayButton = false
    /// OXO DRUMS: no global SOLO indicator in the top bar (the pads' and the
    /// engines' M / S show the state where it lives).
    static let showsTopBarSoloIndicator = false
    /// OXO DRUMS: no POLY voice count chip (4 / 6 / 8) over COARSE — a pad
    /// has kVoicesPerSlot (4) voices, the engine clamps 6 / 8 to it; the
    /// POLY chip says "POLY 4" instead. Simple keeps the chip.
    static let showsPolyVoiceCount = false
    static let fixedPolyVoiceCount = 4 // engine kVoicesPerSlot
    static func voiceModeLabel(_ mode: SynthVoiceMode) -> String {
        mode == .poly && !showsPolyVoiceCount ? "POLY \(fixedPolyVoiceCount)" : mode.label
    }
}
