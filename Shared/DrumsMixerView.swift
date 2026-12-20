//
//  DrumsMixerView.swift
//  Oxo Drums — the MIXER (DrumsL.Mixer), shown over the scene bar AND the
//  sequencer by the top bar's mixer button. Three parts:
//
//  - the 4 TRACKS: the top bar's row (`DrumsEngineTabs`, moved) with each
//    track's OUTPUT chip above its tab (MASTER / OUT n: where the track's
//    TRACK-routed pads leave).
//  - the selected track's 16 PAD ROWS (the sequencer's order, Pad 16 on
//    top): name, M / S, LEVEL, the SENDS to FX A / B / C (colour-coded),
//    OUTPUT (TRACK = through the track / OUT n = direct, past the track's
//    level) and the activity line — shortcuts to the pad's Simple-panel
//    controls and its sequencer row's M / S.
//  - the kit's SEND EFFECTS (DrumsSendEffects.swift), right of the rows.
//
//  SELECTION (the sequencer's gestures): a click on a row selects the pad
//  (the Simple panel follows) and clears the selection; Shift-click toggles
//  a row, Shift-drag a rectangle toggles every row it touches (iPad: any
//  drag). An edit on a SELECTED row edits every selected pad: the same
//  OUTPUT, the same M / S, LEVEL and SENDS moved by the same amount (each
//  from its own start value). Every edit is one undo step.
//

import SwiftUI
#if canImport(AppKit)
import AppKit
#endif

/// A pad row's knob: LEVEL, or the SEND to FX `n` (0 A, 1 B, 2 C).
enum DrumsMixKnob: Equatable {
    case level, send(Int)

    var defaultValue: Int { self == .level ? 100 : 0 }

    static let all: [DrumsMixKnob] = [.level] + DrumsFx.allCases.map { .send($0.rawValue) }

    /// The lane driving it (LEVEL / SEND FX A..C).
    var modulationTarget: ControlTarget {
        switch self {
        case .level: return .level
        case .send(let fx): return [.sendA, .sendB, .sendC][fx]
        }
    }

    var index: Int {
        switch self {
        case .level: return 0
        case .send(let fx): return fx + 1
        }
    }
}

// MARK: - Store: mixer actions

extension DrumsStore {
    static let individualOutputCount = 7

    static func trackOutputLabel(_ output: Int) -> String { output <= 0 ? "MASTER" : "OUT \(output)" }
    static func padOutputLabel(_ output: Int) -> String { output <= 0 ? "TRACK" : "OUT \(output)" }

    func toggleMixer() {
        mixerVisible.toggle()
        mixerMarquee = nil
        if !mixerVisible {
            closeTrackEq()
            closeDelayEq()
        }
    }

    // MARK: Track EQ

    /// The EQ in the document's integer units (1/10 Hz, 1/10 dB, 1/1000 Q,
    /// EngineCore EqConfig): what the summary reads back, bit for bit.
    static func quantizedEq(_ settings: EqSettings) -> EqSettings {
        func tenth(_ value: Double) -> Double { Double(Int((value * 10).rounded())) / 10 }
        var eq = settings
        eq.gainDb = tenth(eq.gainDb)
        eq.lowCut.freqHz = tenth(eq.lowCut.freqHz)
        for b in eq.bands.indices {
            eq.bands[b].freqHz = tenth(eq.bands[b].freqHz)
            eq.bands[b].gainDb = tenth(eq.bands[b].gainDb)
            eq.bands[b].q = Double(Int((eq.bands[b].q * 1000).rounded())) / 1000
        }
        return eq
    }

    /// The track's EQ button: covers the pad strips with `engine`'s EQ (the
    /// track becomes the selected one; the Simple panel's EQ closes — one
    /// analyzer). A second click on the open track's button closes it.
    func openTrackEq(_ engine: Int, panel: SampleStore) {
        guard (0..<Self.engineCount).contains(engine) else { return }
        if trackEqEngine == engine {
            closeTrackEq()
            return
        }
        panel.closeEq()
        closeDelayEq()
        selectEngine(engine)
        panel.seedEqAnalyzer(trackEq)
        trackEqEngine = engine
        loadTrackEq()
    }

    func closeTrackEq() {
        trackEqEngine = nil
    }

    /// The selected track moved under an open EQ: the EQ follows it.
    func retargetTrackEq() {
        guard let engine = trackEqEngine, engine != selectedEngine else { return }
        trackEqEngine = selectedEngine
        loadTrackEq()
    }

    private func loadTrackEq() {
        guard let engine = trackEqEngine else { return }
        trackEq.load(engines[engine].eq)
        trackEq.title = engineLabel(engine)
        trackEq.onSettingsChanged = { [weak self] settings in
            guard let self, let engine = trackEqEngine else { return }
            setTrackEq(engine: engine, settings)
        }
        trackEq.onClose = { [weak self] in self?.closeTrackEq() }
    }

    /// Option-click (iPad: hold) on a track's EQ button: ON / OFF, closed or not.
    func toggleTrackEqPower(_ engine: Int) {
        guard (0..<Self.engineCount).contains(engine) else { return }
        var eq = engines[engine].eq
        eq.on.toggle()
        setTrackEq(engine: engine, eq)
        if trackEqEngine == engine { trackEq.sync(engines[engine].eq) }
    }

    /// EQ -> document: the changed parts only (`SetEngineEq` = ON / gain /
    /// LFO, `SetEngineEqLowCut`, `SetEngineEqBand` per band); a drag coalesces in the engine's
    /// history, a change of several parts (paste, reset) is ONE step.
    func setTrackEq(engine: Int, _ settings: EqSettings) {
        guard (0..<Self.engineCount).contains(engine) else { return }
        let next = Self.quantizedEq(settings)
        guard next != engines[engine].eq else { return }
        let commands = Self.eqCommands(next, from: engines[engine].eq, main: .setEngineEq, lowCut: .setEngineEqLowCut,
                                       band: .setEngineEqBand)
        engines[engine].eq = next
        sendEqCommands(engine: engine, commands)
    }

    /// The commands moving an EQ from `current` to `next` (the track EQ's
    /// or the delay's command trio, same arguments).
    private static func eqCommands(_ next: EqSettings, from current: EqSettings, main: DrumsPatternCommand,
                                   lowCut: DrumsPatternCommand, band: DrumsPatternCommand) -> [(DrumsPatternCommand, [Int])] {
        func deci(_ value: Double) -> Int { Int((value * 10).rounded()) }
        var commands: [(DrumsPatternCommand, [Int])] = []
        if next.on != current.on || next.gainDb != current.gainDb || next.lfoSpeed != current.lfoSpeed
            || next.lfoDepth != current.lfoDepth {
            commands.append((main, [next.on ? 1 : 0, deci(next.gainDb), next.lfoSpeed, next.lfoDepth]))
        }
        if next.lowCut != current.lowCut {
            commands.append((lowCut, [next.lowCut.on ? 1 : 0, deci(next.lowCut.freqHz)]))
        }
        for (b, settings) in next.bands.enumerated() where b >= current.bands.count || settings != current.bands[b] {
            commands.append((band, [b, settings.on ? 1 : 0, deci(settings.freqHz), deci(settings.gainDb),
                                    Int((settings.q * 1000).rounded())]))
        }
        return commands
    }

    private func sendEqCommands(engine: Int, _ commands: [(DrumsPatternCommand, [Int])]) {
        let grouped = commands.count > 1
        if grouped { beginPatternGesture() }
        for (command, args) in commands { hostedPatternEdit?(engine, command.rawValue, args) }
        if grouped { endPatternGesture() }
    }

    /// 30 Hz (the bridge's poll): the open mixer EQ's analyzer / LFO.
    func pollTrackEq(panel: SampleStore) {
        if trackEqEngine != nil { panel.feedEqAnalyzer(trackEq) }
        if delayEqEngine != nil { panel.feedEqAnalyzer(delayEq) }
    }

    /// Where the engine's analyzer tap (and EQ LFO readback) points: the
    /// open track EQ's engine, kit `e`'s delay EQ = engineCount + e, -1 =
    /// the selected pad (SetEqAnalyzerTrack).
    var eqAnalyzerTarget: Int {
        if let engine = trackEqEngine { return engine }
        if let engine = delayEqEngine { return Self.engineCount + engine }
        return -1
    }

    /// The open mixer EQ's dialog (the keyboard's undo / redo goes there).
    var openMixerEq: EqModel? {
        if trackEqEngine != nil { return trackEq }
        return delayEqEngine != nil ? delayEq : nil
    }

    // MARK: Delay feedback EQ

    /// FX B's EQ button: the kit's FEEDBACK EQ over the strips and the FX,
    /// the mixer's width (the track's EQ and the Simple panel's close — one
    /// analyzer). A second click closes it.
    func openDelayEq(_ engine: Int, panel: SampleStore) {
        guard (0..<Self.engineCount).contains(engine) else { return }
        if delayEqEngine == engine {
            closeDelayEq()
            return
        }
        panel.closeEq()
        closeTrackEq()
        selectEngine(engine)
        panel.seedEqAnalyzer(delayEq)
        delayEqEngine = engine
        loadDelayEq()
    }

    func closeDelayEq() {
        delayEqEngine = nil
    }

    /// The selected track moved under an open delay EQ: it follows.
    func retargetDelayEq() {
        guard let engine = delayEqEngine, engine != selectedEngine else { return }
        delayEqEngine = selectedEngine
        loadDelayEq()
    }

    func delayEqTitle(_ engine: Int) -> String { "\(engineLabel(engine)) - FX B Delay Feedback" }

    private func loadDelayEq() {
        guard let engine = delayEqEngine else { return }
        delayEq.load(engines[engine].fx.delayEq)
        delayEq.title = delayEqTitle(engine)
        delayEq.onSettingsChanged = { [weak self] settings in
            guard let self, let engine = delayEqEngine else { return }
            setDelayEq(engine: engine, settings)
        }
        delayEq.onClose = { [weak self] in self?.closeDelayEq() }
    }

    /// Option-click (iPad: hold) on FX B's EQ button: ON / OFF.
    func toggleDelayEqPower(_ engine: Int) {
        guard (0..<Self.engineCount).contains(engine) else { return }
        var eq = engines[engine].fx.delayEq
        eq.on.toggle()
        setDelayEq(engine: engine, eq)
        if delayEqEngine == engine { delayEq.sync(engines[engine].fx.delayEq) }
    }

    /// Delay EQ -> document (`SetDelayEq` / `SetDelayEqLowCut` /
    /// `SetDelayEqBand`, the track EQ's rules).
    func setDelayEq(engine: Int, _ settings: EqSettings) {
        guard (0..<Self.engineCount).contains(engine) else { return }
        let next = Self.quantizedEq(settings)
        guard next != engines[engine].fx.delayEq else { return }
        let commands = Self.eqCommands(next, from: engines[engine].fx.delayEq, main: .setDelayEq, lowCut: .setDelayEqLowCut,
                                       band: .setDelayEqBand)
        engines[engine].fx.delayEq = next
        sendEqCommands(engine: engine, commands)
    }

    /// The strip's values: the SELECTED pad reads the Simple panel (its knob
    /// edits reach the document at the next merge), the others the summary.
    func mixLevel(pad: Int, panel: SampleStore) -> Int {
        pad == selectedPad ? panel.selectedSlot.outputLevel : self.pad(pad).level
    }

    func mixOutput(pad: Int, panel: SampleStore) -> Int {
        pad == selectedPad ? Int(panel.selectedSlot.output.engineValue) : self.pad(pad).output
    }

    /// The pads an edit on `pad`'s strip reaches: the selection when the
    /// strip is in it, the strip alone otherwise.
    func mixTargets(_ pad: Int) -> [Int] {
        padSelection.contains(pad) ? padSelection.sorted() : [pad]
    }

    // MARK: Selection

    func mixerClick(_ pad: Int, toggle: Bool) {
        if toggle {
            togglePadSelection(pad)
        } else {
            selectPad(pad)
        }
    }

    /// A plain press on a strip with TRIGGER SAMPLE on plays the pad (the
    /// Pads panel's velocity rule); the selection itself follows at release.
    /// Returns whether a note started (the release then stops it).
    func pressMixerPad(_ pad: Int, velocity: Int) -> Bool {
        guard padTriggerOnPress else { return false }
        pressedPad = pad
        startPressNote(pad, velocity: velocity)
        return true
    }

    /// The rectangle (canvas points) toggles every strip it touches over `base`.
    func updateMixerMarquee(_ rect: CGRect, base: Set<Int>) {
        mixerMarquee = rect
        let touched = Set((0..<Self.padsPerEngine).filter { DrumsL.Mixer.cell($0).cgRect.intersects(rect) })
        setPadSelection(base.symmetricDifference(touched), finalize: false)
    }

    // MARK: Edits

    func setTrackOutput(engine: Int, _ output: Int) {
        let output = min(max(output, 0), Self.individualOutputCount)
        guard (0..<Self.engineCount).contains(engine), engines[engine].output != output else { return }
        engines[engine].output = output
        hostedPatternEdit?(engine, DrumsPatternCommand.setEngineOutput.rawValue, [output])
    }

    func setPadOutput(_ pad: Int, _ output: Int) {
        let output = min(max(output, 0), Self.individualOutputCount)
        applyPadMix(mixTargets(pad).map { DrumsPadMixEdit(pad: $0, field: .output, value: output) })
    }

    /// A row knob's value: LEVEL (the panel's for the selected pad) or a SEND.
    func mixValue(_ knob: DrumsMixKnob, pad: Int, panel: SampleStore) -> Int {
        switch knob {
        case .level: return mixLevel(pad: pad, panel: panel)
        case .send(let fx): return kitFx.send(pad: pad, fx: fx)
        }
    }

    /// A row knob's live lane offset (the selected track's pads), 0 = none.
    func mixModulation(_ knob: DrumsMixKnob, pad: Int) -> Int {
        guard padMixModulation.indices.contains(pad), padMixModulation[pad].indices.contains(knob.index) else { return 0 }
        return padMixModulation[pad][knob.index]
    }

    /// A row knob drag: every target's start value, ONE undo step until `endMixKnob`.
    func beginMixKnob(_ knob: DrumsMixKnob, pad: Int, panel: SampleStore) {
        endMixKnob()
        mixerKnobGesture = (knob, Dictionary(uniqueKeysWithValues: mixTargets(pad).map { ($0, mixValue(knob, pad: $0, panel: panel)) }))
        if knob == .level { hostedPadMixGesture?(true) } else { beginPatternGesture() }
    }

    /// The dragged row at `value`: every target moved by the same amount.
    func changeMixKnob(_ pad: Int, to value: Int) {
        guard let gesture = mixerKnobGesture, let anchor = gesture.starts[pad] else { return }
        let delta = value - anchor
        setMixKnob(gesture.knob, gesture.starts.keys.sorted().map { ($0, min(max((gesture.starts[$0] ?? 0) + delta, 0), 100)) })
    }

    func endMixKnob() {
        guard let gesture = mixerKnobGesture else { return }
        mixerKnobGesture = nil
        if gesture.knob == .level { hostedPadMixGesture?(false) } else { endPatternGesture() }
    }

    /// A wheel notch (relative) on a row knob.
    func nudgeMixKnob(_ knob: DrumsMixKnob, pad: Int, by delta: Int, panel: SampleStore) {
        setMixKnob(knob, mixTargets(pad).map { ($0, min(max(mixValue(knob, pad: $0, panel: panel) + delta, 0), 100)) })
    }

    /// A double-click: every target back to the default (LEVEL 100, a send 0).
    func resetMixKnob(_ knob: DrumsMixKnob, pad: Int) {
        setMixKnob(knob, mixTargets(pad).map { ($0, knob.defaultValue) })
    }

    private func setMixKnob(_ knob: DrumsMixKnob, _ values: [(pad: Int, value: Int)]) {
        switch knob {
        case .level: applyPadMix(values.map { DrumsPadMixEdit(pad: $0.pad, field: .level, value: $0.value) })
        case .send(let fx): applyPadSends(fx: fx, values)
        }
    }

    /// M / S on the strips (the sequencer columns' gesture): the pressed
    /// strip's targets take its new state, every strip the drag then
    /// crosses takes it too (its selection with it); one undo step.
    func beginMixToggle(_ kind: DrumsTinyToggle.Kind, pad: Int) -> Bool {
        let next = !mixToggle(kind, pad: pad)
        beginPatternGesture()
        paintMixToggle(kind, pad: pad, next)
        return next
    }

    func paintMixToggle(_ kind: DrumsTinyToggle.Kind, pad: Int, _ on: Bool) {
        for target in mixTargets(pad) where mixToggle(kind, pad: target) != on {
            if kind == .mute { setMute(pad: target, on) } else { setSolo(pad: target, on) }
        }
    }

    func endMixToggle() { endPatternGesture() }

    private func mixToggle(_ kind: DrumsTinyToggle.Kind, pad: Int) -> Bool {
        kind == .mute ? self.pad(pad).mute : self.pad(pad).solo
    }

    private func applyPadMix(_ edits: [DrumsPadMixEdit]) {
        let changed = edits.filter { edit in
            let info = engines[selectedEngine].pads[edit.pad]
            return (edit.field == .level ? info.level : info.output) != edit.value || edit.pad == selectedPad
        }
        guard !changed.isEmpty else { return }
        for edit in changed {
            if edit.field == .level { engines[selectedEngine].pads[edit.pad].level = edit.value }
            else { engines[selectedEngine].pads[edit.pad].output = edit.value }
        }
        hostedPadMix?(selectedEngine, changed)
    }
}

// MARK: - Top bar button

/// The top bar's MIXER button (after track 4): lit while the mixer covers
/// the sequencer.
struct DrumsMixerButton: View {
    @Bindable var drums: DrumsStore

    var body: some View {
        OxoTopBarButton(action: { withoutAnimation { drums.toggleMixer() } }, lit: drums.mixerVisible) {
            Image(systemName: "slider.vertical.3")
                .font(.system(size: 12, weight: .semibold))
        }
    }
}

// MARK: - Panel

struct DrumsMixerPanel: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme

    private typealias L = DrumsL.Mixer

    var body: some View {
        ZStack(alignment: .topLeading) {
            RoundedRectangle(cornerRadius: OxoL.panelCornerRadius)
                .fill(theme.color(.seqBg))
                .oxoPlace(L.plate)
            if drums.trackEqEngine == nil && drums.delayEqEngine == nil {
                DrumsMixerSelectionSurface(drums: drums)
                    .oxoPlace(L.selectionSurface)
            }
            RoundedRectangle(cornerRadius: DrumsL.Pads.cornerRadius)
                .fill(theme.color(.bg))
                .overlay(RoundedRectangle(cornerRadius: DrumsL.Pads.cornerRadius).fill(theme.color(.topbarBg)))
                .allowsHitTesting(false)
                .oxoPlace(L.tracksPlate)
            tracks
            DrumsSceneChip(label: "Close", leading: "xmark") { withoutAnimation { drums.toggleMixer() } }
                .oxoPlace(L.close)
            if let engine = drums.trackEqEngine {
                DrumsTrackEqHost(drums: drums, engine: engine)
            } else if let engine = drums.delayEqEngine {
                DrumsDelayEqHost(drums: drums, engine: engine)
            } else {
                pads
            }
        }
        // One analyzer: the Simple panel's EQ opening closes the mixer's.
        .onChange(of: store.isEqPresented) { _, presented in
            if presented {
                drums.closeTrackEq()
                drums.closeDelayEq()
            }
        }
    }

    /// The selected track's 16 rows under their column header (TRIGGER
    /// SAMPLE over the names), the rule, then the kit's FX.
    @ViewBuilder private var pads: some View {
        DrumsBrowserChip(systemImage: "speaker.wave.2.fill", lit: drums.padTriggerOnPress,
                         width: DrumsL.Pads.triggerChipWidth) {
            drums.padTriggerOnPress.toggle()
        }
        .oxoTooltip(OxoHelpTip.padTrigger, optional: true)
        .oxoPlace(L.triggerChip)
        columnHeader("LEVEL", color: theme.color(.seqLabels).opacity(0.55), rect: L.header(column: 0))
        ForEach(DrumsFx.allCases) { fx in
            columnHeader("FX \(fx.letter)", color: fx.color, rect: L.header(column: fx.rawValue + 1))
        }
        columnHeader("OUTPUT", color: theme.color(.seqLabels).opacity(0.55), rect: L.outputHeader)
        ForEach(0..<DrumsStore.padsPerEngine, id: \.self) { pad in
            DrumsMixerRow(store: store, drums: drums, pad: pad)
        }
        DrumsMixerToggleColumn(drums: drums, kind: .mute)
            .oxoPlace(L.muteColumn)
        DrumsMixerToggleColumn(drums: drums, kind: .solo)
            .oxoPlace(L.soloColumn)
        ForEach(1...L.groupLineCount, id: \.self) { index in
            Rectangle()
                .fill(theme.color(.seqGrid).opacity(0.3))
                .allowsHitTesting(false)
                .oxoPlace(L.groupLine(index))
        }
        DrumsActivityLayers(sounding: (0..<DrumsStore.padsPerEngine).map { drums.isSounding(pad: $0) },
                            area: L.rowsArea, line: { L.activity($0) })
            .allowsHitTesting(false)
        Rectangle()
            .fill(theme.color(.seqGrid))
            .allowsHitTesting(false)
            .oxoPlace(L.divider)
        DrumsFxSections(store: store, drums: drums)
        if let rect = drums.mixerMarquee {
            let color = theme.color(.seqSelection)
            Rectangle()
                .fill(color.opacity(0.12))
                .overlay(Rectangle().strokeBorder(color, lineWidth: 1))
                .allowsHitTesting(false)
                .oxoPlace(OxoRect(rect.minX, rect.minY, max(rect.width, 1), max(rect.height, 1)))
        }
    }

    private func columnHeader(_ text: String, color: Color, rect: OxoRect) -> some View {
        Text(text)
            .font(.system(size: 7.6, weight: .semibold))
            .kerning(0.9)
            .foregroundStyle(color)
            .lineLimit(1)
            .frame(width: rect.w, height: rect.h)
            .allowsHitTesting(false)
            .oxoPlace(rect)
    }

    /// The top bar's track row in the mixer's roomier geometry, under the
    /// OUTPUT chips.
    private var tracks: some View {
        ZStack(alignment: .topLeading) {
            DrumsEngineTabs(store: store, drums: drums, row: L.trackRow)
            ForEach(0..<DrumsStore.engineCount, id: \.self) { engine in
                let output = drums.engines[engine].output
                DrumsMixerOutputChip(label: DrumsStore.trackOutputLabel(output), routed: output > 0,
                                     bypassed: output > 0 && store.bypassIndividualOutputs) {
                    openOutputMenu(rect: L.trackOutput(engine), current: output, label: { DrumsStore.trackOutputLabel($0) }) {
                        drums.setTrackOutput(engine: engine, $0)
                        store.showLastChangedControl(name: "TRACK \(engine + 1) OUTPUT", value: DrumsStore.trackOutputLabel($0))
                    }
                }
                .oxoPlace(L.trackOutput(engine))
                trackEqButton(engine)
                    .oxoPlace(L.trackEq(engine))
            }
        }
    }

    /// The Simple panel's EQ button, per track: click = open (the open
    /// track's: close), Option-click (iPad: hold) = ON / OFF; lit while ON.
    private func trackEqButton(_ engine: Int) -> some View {
        let toggle = {
            withoutAnimation { drums.toggleTrackEqPower(engine) }
            store.showLastChangedControl(name: "TRACK \(engine + 1) EQ", value: drums.engines[engine].eq.on ? "ON" : "OFF")
        }
        return Button(action: {
            #if !canImport(UIKit)
            if NSEvent.modifierFlags.contains(.option) {
                toggle()
                return
            }
            #endif
            withoutAnimation { drums.openTrackEq(engine, panel: store) }
        }) {
            Text("EQ")
                .font(.system(size: 7.2, weight: .semibold))
                .kerning(0.4)
                .lineLimit(1)
        }
        .buttonStyle(WaveStripButtonStyle(lit: drums.engines[engine].eq.on))
        #if canImport(UIKit)
        .highPriorityGesture(LongPressGesture(minimumDuration: 0.5).onEnded { _ in toggle() })
        #endif
    }

    private func openOutputMenu(rect: OxoRect, current: Int, label: (Int) -> String, pick: @escaping (Int) -> Void) {
        let items = (0...DrumsStore.individualOutputCount).map { output in
            DropdownItem(label: label(output), active: output == current) { pick(output) }
        }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 110, anchor: .frame(rect.cgRect))
    }
}

// MARK: - Track EQ

/// The open TRACK EQ over the strips: the sampler's EQ dialog at the
/// sampler zone's size, the track's name in its top bar, kept in step with
/// the document (the plugin's undo, a load) like the Simple panel's.
private struct DrumsTrackEqHost: View {
    @Bindable var drums: DrumsStore
    let engine: Int
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        EqView(model: drums.trackEq, theme: theme.eqTheme, layout: EqHost.layout)
            .oxoPlace(DrumsL.Mixer.eq)
            .onChange(of: drums.engines[engine].eq) { _, eq in
                if eq != DrumsStore.quantizedEq(drums.trackEq.settings) { drums.trackEq.sync(eq) }
            }
            .onChange(of: drums.engineLabel(engine)) { _, name in drums.trackEq.title = name }
    }
}

/// The open DELAY FEEDBACK EQ over the strips and the FX: the mixer's
/// width, the track EQ's height and rules.
private struct DrumsDelayEqHost: View {
    @Bindable var drums: DrumsStore
    let engine: Int
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        EqView(model: drums.delayEq, theme: theme.eqTheme, layout: EqHost.layout)
            .oxoPlace(DrumsL.Mixer.delayEq)
            .onChange(of: drums.engines[engine].fx.delayEq) { _, eq in
                if eq != DrumsStore.quantizedEq(drums.delayEq.settings) { drums.delayEq.sync(eq) }
            }
            .onChange(of: drums.engineLabel(engine)) { _, _ in drums.delayEq.title = drums.delayEqTitle(engine) }
    }
}

// MARK: - Selection surface

/// Under the strips' controls: a click on a strip selects its pad (Shift =
/// toggles it), a Shift-drag (iPad: any drag) draws the selection rectangle.
private struct DrumsMixerSelectionSurface: View {
    @Bindable var drums: DrumsStore
    @State private var press: (start: CGPoint, base: Set<Int>, toggle: Bool, dragged: Bool)?
    @State private var soundingPad: Int?

    private static let dragThreshold: CGFloat = 3

    var body: some View {
        Color.clear
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0, coordinateSpace: .local)
                    .onChanged { value in
                        let origin = CGPoint(x: DrumsL.Mixer.selectionSurface.x, y: DrumsL.Mixer.selectionSurface.y)
                        let startLoc = CGPoint(x: value.startLocation.x + origin.x, y: value.startLocation.y + origin.y)
                        let curLoc = CGPoint(x: value.location.x + origin.x, y: value.location.y + origin.y)
                        if press == nil {
#if os(iOS)
                            let toggle = drums.padSelectMode
#else
                            let toggle = Self.shiftHeld
#endif
                            press = (startLoc, drums.padSelection, toggle, false)
                            if !toggle, let pad = DrumsL.Mixer.pad(at: startLoc) {
                                let cell = DrumsL.Mixer.cell(pad)
                                let velocity = DrumsStore.velocity(forPressAt: startLoc.y - cell.y, cellHeight: cell.h)
                                if drums.pressMixerPad(pad, velocity: velocity) { soundingPad = pad }
                            }
                        }
                        guard var current = press else { return }
                        let travel = max(abs(curLoc.x - current.start.x), abs(curLoc.y - current.start.y))
                        guard current.dragged || travel >= Self.dragThreshold else { return }
#if canImport(AppKit)
                        guard current.toggle else { return } // the mac's rectangle is Shift-drag
#endif
                        current.dragged = true
                        press = current
                        let rect = CGRect(x: min(current.start.x, curLoc.x), y: min(current.start.y, curLoc.y),
                                          width: abs(curLoc.x - current.start.x),
                                          height: abs(curLoc.y - current.start.y))
                        drums.updateMixerMarquee(rect, base: current.base)
                    }
                    .onEnded { _ in
                        defer {
                            press = nil
                            drums.mixerMarquee = nil
                        }
                        if let pad = soundingPad {
                            soundingPad = nil
                            drums.releasePad(pad)
                        }
                        guard let current = press else { return }
                        if current.dragged {
                            drums.setPadSelection(drums.padSelection, finalize: true)
                            return
                        }
                        if let pad = DrumsL.Mixer.pad(at: current.start) {
                            drums.mixerClick(pad, toggle: current.toggle)
                        } else if !current.toggle {
                            drums.clearPadSelection()
                        }
                    }
            )
    }

    private static var shiftHeld: Bool {
#if canImport(AppKit)
        NSEvent.modifierFlags.contains(.shift)
#else
        false
#endif
    }
}

// MARK: - M / S columns

/// One drag surface over the strips' M or S column (the sequencer's
/// `DrumsToggleColumnSurface`): the pressed strip toggles, the drag paints
/// that value up / down the strips it crosses.
private struct DrumsMixerToggleColumn: View {
    @Bindable var drums: DrumsStore
    let kind: DrumsTinyToggle.Kind
    @State private var paintValue: Bool?
    @State private var lastPad: Int?

    private typealias L = DrumsL.Mixer

    var body: some View {
        Color.clear
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { value in
                        let row = Int((value.location.y / L.rowHeight).rounded(.down))
                        guard (0..<DrumsL.Sequencer.rowCount).contains(row) else { return }
                        let pad = DrumsL.Sequencer.pad(ofRow: row)
                        guard lastPad != pad else { return }
                        lastPad = pad
                        withoutAnimation {
                            if let paint = paintValue {
                                drums.paintMixToggle(kind, pad: pad, paint)
                            } else {
                                paintValue = drums.beginMixToggle(kind, pad: pad)
                            }
                        }
                    }
                    .onEnded { _ in
                        if paintValue != nil { drums.endMixToggle() }
                        paintValue = nil
                        lastPad = nil
                    }
            )
    }
}

// MARK: - Pad row

private struct DrumsMixerRow: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    let pad: Int
    @Environment(\.oxoTheme) private var theme

    private typealias L = DrumsL.Mixer

    var body: some View {
        let info = drums.pad(pad)
        let selected = drums.selectedPad == pad
        let inSelection = drums.padSelection.contains(pad)
        let output = drums.mixOutput(pad: pad, panel: store)
        let selectionColor = theme.color(.seqSelection)
        ZStack(alignment: .topLeading) {
            // The sequencer's row look: the selected pad's wash, the
            // selection's outline over a light wash.
            Rectangle()
                .fill(selected ? theme.color(.seqRowSelectedBg) : Color.clear)
                .overlay {
                    if inSelection {
                        Rectangle().fill(selectionColor.opacity(0.12))
                            .overlay(Rectangle().strokeBorder(selectionColor, lineWidth: 1))
                    }
                }
                .allowsHitTesting(false)
                .oxoPlace(L.cell(pad))
            Text(info.name.isEmpty ? "Pad \(pad + 1)" : info.name)
                .font(.system(size: 9.5, weight: selected ? .bold : .medium))
                .lineLimit(1)
                .foregroundStyle(selected ? theme.color(.seqRowSelectedFg)
                                 : theme.color(.seqLabels).opacity(info.hasSample ? 1 : 0.45))
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .leading)
                .padding(.leading, 6)
                .allowsHitTesting(false)
                .oxoPlace(L.name(pad))
            DrumsTinyToggle(kind: .mute, on: info.mute, outlined: true)
                .oxoPlace(L.mute(pad))
            DrumsTinyToggle(kind: .solo, on: info.solo, outlined: true)
                .oxoPlace(L.solo(pad))
            knob(.level, column: 0, tint: nil)
            ForEach(DrumsFx.allCases) { fx in
                knob(.send(fx.rawValue), column: fx.rawValue + 1, tint: fx.color)
            }
            DrumsMixerOutputChip(label: DrumsStore.padOutputLabel(output), routed: output > 0,
                                 bypassed: output > 0 && store.bypassIndividualOutputs, action: openOutputMenu)
                .oxoPlace(L.output(pad))
            // MIDI learn: a learned CC drives the SELECTED pad's sends, so
            // only its row offers them.
            if selected && store.isMIDILearnActive {
                ForEach(DrumsFx.allCases) { fx in
                    if let element = MIDILearnElement.send(fx.rawValue) {
                        MidiLearnHotspot(store: store, element: element)
                            .oxoPlace(L.knob(pad, column: fx.rawValue + 1).insetBy(dx: 2, dy: 1))
                    }
                }
            }
        }
    }

    private func knob(_ kind: DrumsMixKnob, column: Int, tint: Color?) -> some View {
        let value = drums.mixValue(kind, pad: pad, panel: store)
        let readout = { (value: Int) in self.readout(kind, value) }
        return DrumsMixerKnob(
            value: value,
            size: min(18, L.rowHeight - 4),
            tint: tint,
            modulation: drums.mixModulation(kind, pad: pad),
            onBegin: { drums.beginMixKnob(kind, pad: pad, panel: store); readout(value) },
            onChange: { next in
                drums.changeMixKnob(pad, to: next)
                readout(next)
            },
            onEnd: { drums.endMixKnob() },
            onReset: {
                drums.resetMixKnob(kind, pad: pad)
                readout(kind.defaultValue)
            },
            onWheel: { steps in
                drums.nudgeMixKnob(kind, pad: pad, by: steps, panel: store)
                readout(drums.mixValue(kind, pad: pad, panel: store))
            },
            onReadout: readout)
            .oxoPlace(L.knob(pad, column: column))
    }

    private func readout(_ kind: DrumsMixKnob, _ value: Int) {
        switch kind {
        case .level: store.showLastChangedControl(name: "PAD \(pad + 1) LEVEL", value: "\(value)")
        case .send(let fx):
            store.showLastChangedControl(name: "PAD \(pad + 1) > FX \(DrumsFx(rawValue: fx)?.letter ?? "")", value: "\(value)")
        }
    }

    private func openOutputMenu() {
        let current = drums.mixOutput(pad: pad, panel: store)
        let items = (0...DrumsStore.individualOutputCount).map { output in
            DropdownItem(label: DrumsStore.padOutputLabel(output), active: output == current) {
                drums.setPadOutput(pad, output)
                store.showLastChangedControl(name: "OUTPUT", value: DrumsStore.padOutputLabel(output))
            }
        }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 110, anchor: .frame(L.output(pad).cgRect))
    }
}

// MARK: - Small chrome

/// The OUTPUT chip (the Simple panel's output chip look): dim on TRACK /
/// MASTER, bright on an individual OUT, faint while BYPASS INDIVIDUAL
/// OUTPUTS sends everything to MASTER anyway.
private struct DrumsMixerOutputChip: View {
    let label: String
    let routed: Bool
    let bypassed: Bool
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        Button(action: action) {
            Text(label)
                .font(.system(size: 7.2, weight: .semibold))
                .kerning(0.7)
                .foregroundStyle(theme.color(.chipText).opacity(bypassed ? 0.2 : (routed ? 1 : 0.5)))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(theme.color(.chipBg))
                .overlay(RoundedRectangle(cornerRadius: 1.8).strokeBorder(theme.color(.chipBorder), lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 1.8))
                .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}

/// A row's LEVEL / SEND (0..100, linear): the top bar volume knob's chrome
/// (a SEND's body in its FX colour), vertical drag (`onBegin` / `onChange`
/// / `onEnd` = one gesture), double-click = the default, wheel = steps.
private struct DrumsMixerKnob: View {
    let value: Int
    var size: CGFloat = 22
    var tint: Color? = nil
    /// Lane offset in the knob's units (0..100): the Simple knob's orange arc
    /// from the dial to what the engine plays. 0 = no arc.
    var modulation: Int = 0
    let onBegin: () -> Void
    let onChange: (Int) -> Void
    let onEnd: () -> Void
    let onReset: () -> Void
    let onWheel: (Int) -> Void
    let onReadout: (Int) -> Void
    @Environment(\.oxoTheme) private var theme
    @State private var dragStart: Double?
    @State private var dragDisplay: Double?
    @State private var wheelRemainder: Double = 0

    private let dragSensitivity: CGFloat = 0.5

    private var normalized: Double { min(max(dragDisplay ?? Double(value), 0), 100) / 100 }

    var body: some View {
        Circle()
            .fill(tint ?? theme.color(.miniKnobBody))
            .overlay(Circle().strokeBorder(theme.color(.miniKnobBorder), lineWidth: 1))
            .overlay(Circle().strokeBorder(Color(hex: 0x20272D), lineWidth: 1).padding(1))
            .overlay(alignment: .top) {
                RoundedRectangle(cornerRadius: 1)
                    .fill(tint != nil ? Color(hex: 0x101012) : theme.color(.miniKnobDial))
                    .frame(width: 1.4, height: size * 0.25)
                    .offset(y: size * 0.12)
            }
            .rotationEffect(.degrees(-140.0 + 280.0 * normalized))
            // A send at 0 dims: the pads that feed an FX stand out.
            .oxoLayerOpacity(tint != nil && normalized == 0 ? 0.4 : 1)
            .frame(width: size, height: size)
            .shadow(color: Color.black.opacity(0.2), radius: 0.8, y: 0.3)
            .overlay { modulationArc }
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .contentShape(Rectangle())
            .oxoHoverReadout { onReadout(value) }
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { drag in
                        if dragStart == nil {
                            dragStart = Double(value)
                            onBegin()
                        }
                        guard drag.translation != .zero else { return }
                        let next = min(max((dragStart ?? Double(value)) - Double(drag.translation.height * dragSensitivity), 0), 100)
                        dragDisplay = next
                        onChange(Int(next.rounded()))
                    }
                    .onEnded { _ in
                        dragStart = nil
                        dragDisplay = nil
                        onEnd()
                    }
            )
            .simultaneousGesture(TapGesture(count: 2).onEnded { onReset() })
#if !canImport(UIKit)
            .onMacMouseWheel { event in
                let steps = oxoWheelSteps(deltaY: event.oxoDeviceDeltaY, stepCount: 100, remainder: &wheelRemainder)
                if steps != 0 { onWheel(steps) }
                return true
            }
#endif
    }

    /// `OxoKnob.modulationArc` just outside the body, a CAShapeLayer (the
    /// 30 Hz poll must not change SwiftUI geometry, see `OxoLayerView`).
    private var modulationArc: some View {
        let modulation = self.modulation
        let dial = min(max(Double(value), 0), 100) / 100
        let modulated = min(max(Double(value + modulation), 0), 100) / 100
        let from = -140.0 + 280.0 * dial - 90.0
        let to = -140.0 + 280.0 * modulated - 90.0
        let radius = size / 2 + 1.6
        let color = OxoLayerView.cgColor(theme.color(.knobModulation))
        return OxoLayerView { layer, box in
            layer.frame = CGRect(origin: .zero, size: box)
            layer.isHidden = modulation == 0 || from == to
            guard modulation != 0, from != to else { return }
            let sign: CGFloat = OxoLayerView.flipsY ? -1 : 1
            let start = sign * CGFloat(from) * .pi / 180
            let end = sign * CGFloat(to) * .pi / 180
            let path = CGMutablePath()
            path.addArc(center: CGPoint(x: box.width / 2, y: box.height / 2), radius: radius,
                        startAngle: min(start, end), endAngle: max(start, end), clockwise: false)
            layer.path = path
            layer.fillColor = nil
            layer.strokeColor = color
            layer.lineWidth = 1.4
            layer.lineCap = .round
        }
        .frame(width: size + 6, height: size + 6)
        .allowsHitTesting(false)
    }
}
