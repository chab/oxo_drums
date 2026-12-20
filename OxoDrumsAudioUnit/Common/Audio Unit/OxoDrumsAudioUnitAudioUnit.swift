//
//  OxoDrumsAudioUnitAudioUnit.swift
//  OxoDrumsAudioUnit
//
//  The iPad AUv3 (aumu, OXDR / OXOM): Simple's AU shape — the C++ DSP kernel
//  rendered through AUProcessHelper, the host transport sampled once per
//  cycle into the kernel's musical-time slot — over the Drums instrument. The
//  DOCUMENT is the C++ OxoDrumsDocumentEngine (the preset of record + the
//  live 64-pad config + history), the same class the mac VST3 engine derives
//  from: fullState IS its OXDR chunk, restored headlessly (a session plays
//  with the editor never opening), and the SwiftUI side reaches it through
//  the shared DrumsEngineBridge (see AudioUnitViewController).
//
//  MASTER + 7 individual stereo outputs (kOutputBusCount = 8): the host pulls
//  the render block once per bus with the same timestamp; the helper renders
//  the cycle once and hands each bus its slice.
//

import AVFoundation
import CoreAudioKit

public class OxoDrumsAudioUnitAudioUnit: AUAudioUnit, @unchecked Sendable {
    // C++ objects. The document engine keeps a POINTER to the kernel: both
    // are stored properties of this object and live exactly as long as it.
    var kernel = OxoDrumsAudioUnitDSPKernel()
    var processHelper: AUProcessHelper?
    private(set) var document: OxoDrumsDocumentEngine!
    /// Two-call blob provider state (size then copy), see setBlobProvider.
    var blobProvider: DrumsBlobProvider?
    var providerBlobCache: Data?

    private var inputBus: AUAudioUnitBus?
    private var _inputBusses: AUAudioUnitBusArray!
    /// MASTER (bus 0). Kept as the reference format/sample-rate bus.
    private var outputBus: AUAudioUnitBus?
    private var _outputBusses: AUAudioUnitBusArray!
    static let outputBusCount = 8 // oxo::sampler::kOutputBusCount: MASTER + OUT 1..7

    private var format: AVAudioFormat

    /// True for the aumu registration (no input bus, INPUT capture unavailable);
    /// bridged to the UI store so it can explain why the meter stays silent.
    let isInstrument: Bool

    @objc override init(componentDescription: AudioComponentDescription, options: AudioComponentInstantiationOptions) throws {
        self.format = AVAudioFormat(standardFormatWithSampleRate: 44_100, channels: 2)!
        self.isInstrument = componentDescription.componentType == kAudioUnitType_MusicDevice
        try super.init(componentDescription: componentDescription, options: options)
        // The same AU is registered twice (Sample's pattern): aumf "Oxo Drums"
        // (effect, samples the input bus) and aumu "Oxo Drums Inst" (output
        // only — hosts never feed instruments input, so no input bus; INPUT
        // capture records silence there, SELF capture still works).
        if !isInstrument {
            inputBus = try AUAudioUnitBus(format: self.format)
            inputBus?.maximumChannelCount = 2
        }
        _inputBusses = AUAudioUnitBusArray(audioUnit: self, busType: AUAudioUnitBusType.input, busses: inputBus.map { [$0] } ?? [])
        var outputBusList = [AUAudioUnitBus]()
        for index in 0..<Self.outputBusCount {
            let bus = try AUAudioUnitBus(format: self.format)
            bus.maximumChannelCount = 2
            bus.name = index == 0 ? "Master" : "Out \(index)"
            outputBusList.append(bus)
        }
        outputBus = outputBusList[0]
        _outputBusses = AUAudioUnitBusArray(audioUnit: self, busType: AUAudioUnitBusType.output, busses: outputBusList)
        processHelper = AUProcessHelper(&kernel)
        document = OxoDrumsDocumentEngine(&kernel)
        // `$LIBRARY` of the sample refs = the library root, the app-group
        // container on iPad (before any restore: a headless session resolves
        // its samples through it).
        if let library = OxoStorage.libraryURL { setSampleDataFolder(library.path) }
        // `$FACTORY` = the appex bundle's Factory tree (desktop: the installed
        // library, the engine's own default).
        if let factory = DrumsLibrary.factoryRootURL {
            factory.path.withCString { document.SetSampleFactoryFolder($0) }
        }
        // A fresh instance: the default document (4 engines, empty kits,
        // sequencer flag) pushed into the kernel so pads route from the start.
        document.InitializeDocument()
        // Push the persisted MIDI-learn table right away so mapped CCs work
        // headless (host session without the UI ever opening).
        applyMIDIMappings(MIDIMappings.load().engineBuffer)
        applyVoiceTuning(VoiceTuningSettings.load().engineBuffer)
    }

    func applyMIDIMappings(_ values: [Int32]) {
        values.withUnsafeBufferPointer { buffer in
            guard let base = buffer.baseAddress else { return }
            if !kernel.applyMidiMappings(base, Int32(buffer.count)) {
                NSLog("OxoDrums: kernel rejected MIDI mapping buffer")
            }
        }
    }

    /// VOICE TUNING table (per-user setting, `VoiceTuningSettings.engineBuffer`).
    func applyVoiceTuning(_ values: [Int32]) {
        values.withUnsafeBufferPointer { buffer in
            guard let base = buffer.baseAddress else { return }
            if !kernel.applyVoiceTuning(base, Int32(buffer.count)) {
                NSLog("OxoDrums: kernel rejected voice tuning buffer")
            }
        }
    }

    // MARK: - Host state (session save/restore)

    private static let stateKey = "oxoDrumsState"
    private static let laneExpandedKey = "oxoDrumsLaneExpanded"
    private let laneExpandedLock = NSLock()
    private var _laneExpandedByEngine = Array(repeating: false, count: DrumsStore.engineCount)

    func laneExpandedByEngine() -> [Bool] {
        laneExpandedLock.lock()
        defer { laneExpandedLock.unlock() }
        return _laneExpandedByEngine
    }

    func setLaneExpandedByEngine(_ flags: [Bool]) {
        guard flags.count == DrumsStore.engineCount else { return }
        laneExpandedLock.lock()
        _laneExpandedByEngine = flags
        laneExpandedLock.unlock()
    }

    /// True once a host session restore replaced the default document.
    private(set) var didRestoreHostState = false

    // The OXDR chunk (OxoDrumsDocumentEngine::SaveHostState / LoadHostState):
    // an undecodable chunk is kept VERBATIM by the engine and echoed back
    // (preserve mode), so a host save can never destroy it.
    public override var fullState: [String: Any]? {
        get {
            var state = super.fullState ?? [:]
            let size = document.HostStateSize()
            if size > 0 {
                var data = Data(count: Int(size))
                let copied = data.withUnsafeMutableBytes { (raw: UnsafeMutableRawBufferPointer) -> Int32 in
                    guard let base = raw.baseAddress else { return 0 }
                    return document.CopyDocumentBlob(base.assumingMemoryBound(to: UInt8.self), size)
                }
                if copied > 0 { state[Self.stateKey] = Data(data.prefix(Int(copied))) }
            }
            state[Self.laneExpandedKey] = laneExpandedByEngine()
            return state
        }
        set {
            super.fullState = newValue
            if let flags = newValue?[Self.laneExpandedKey] as? [Bool], flags.count == DrumsStore.engineCount {
                setLaneExpandedByEngine(flags)
            } else if newValue?[Self.stateKey] != nil {
                setLaneExpandedByEngine(Array(repeating: false, count: DrumsStore.engineCount))
            }
            guard let data = newValue?[Self.stateKey] as? Data, !data.isEmpty else { return }
            let loaded = data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> Bool in
                guard let base = raw.baseAddress else { return false }
                return document.LoadHostStateBytes(base.assumingMemoryBound(to: UInt8.self), Int32(data.count))
            }
            if loaded { didRestoreHostState = true }
            // An open editor picks the change up through its poll (the
            // engine bumped its revision + restored generation).
        }
    }

    public override var inputBusses: AUAudioUnitBusArray { _inputBusses }
    public override var outputBusses: AUAudioUnitBusArray { _outputBusses }

    public override var maximumFramesToRender: AUAudioFrameCount {
        get { kernel.maximumFramesToRender() }
        set { kernel.setMaximumFramesToRender(newValue) }
    }

    public override var shouldBypassEffect: Bool {
        get { kernel.isBypassed() }
        set { kernel.setBypass(newValue) }
    }

    public override func supportedViewConfigurations(
        _ availableViewConfigurations: [AUAudioUnitViewConfiguration]
    ) -> IndexSet {
        IndexSet(availableViewConfigurations.indices)
    }

    // MARK: - MIDI
    public override var audioUnitMIDIProtocol: MIDIProtocolID { kernel.AudioUnitMIDIProtocol() }

    // MARK: - Rendering
    public override var internalRenderBlock: AUInternalRenderBlock {
        let render = processHelper!.internalRenderBlock()!
        // Hosts stop the transport without sending the note-offs they owe us.
        // Sample the transport each cycle into the kernel, which cuts every
        // note on the falling edge. Both the block and the destination are
        // captured here, once: the render block must never touch `self`.
        let transportState = transportStateBlock
        let transportMoving = kernel.transportMovingSlot()
        // The host's beat / tempo / bar at this buffer's start: the pad
        // sequencers' clock (the kernel derives each segment's Transport from
        // it) and the grid-quantized Rec. Marked valid only while moving; the
        // tempo alone (`fxTempo`, DELAY SYNC) is read moving or not.
        let musicalContext = musicalContextBlock
        let hostTime = kernel.hostMusicalTimeSlot()
        let renderCycle = processHelper?.renderCycleAddress() ?? 0
        return { actionFlags, timestamp, frameCount, outputBusNumber, outputData, events, pullInputBlock in
            // MULTI-OUT: one transport sample per CYCLE, not per bus pull (the
            // sampler render below asks the same question and commits).
            guard OxoDrumsRenderCycleNeedsRender(renderCycle,
                                                 AUEventSampleTime(timestamp.pointee.mSampleTime),
                                                 frameCount,
                                                 Int64(outputBusNumber)) else {
                return render(actionFlags, timestamp, frameCount, outputBusNumber, outputData, events, pullInputBlock)
            }
            var moving = false
            if let transportState {
                var flags = 0
                if transportState(&flags, nil, nil, nil) {
                    moving = flags & Int(AUHostTransportStateFlags.moving.rawValue) != 0
                    transportMoving?.pointee = moving ? 1 : 0
                }
            }
            if let hostTime {
                var valid = false
                if let musicalContext {
                    var tempo = 0.0, numerator = 0.0, beat = 0.0, downbeat = 0.0
                    var denominator = 0, offsetToNextBeat = 0
                    let reported = musicalContext(&tempo, &numerator, &denominator, &beat,
                                                  &offsetToNextBeat, &downbeat) && tempo > 0
                    if reported { hostTime.pointee.fxTempo = tempo }
                    if moving, reported {
                        valid = true
                        hostTime.pointee.beat = beat
                        hostTime.pointee.tempo = tempo
                        hostTime.pointee.barBeats = numerator > 0 && denominator > 0
                            ? numerator * 4 / Double(denominator) : 4
                        hostTime.pointee.barStartBeat = downbeat.isFinite ? downbeat : 0
                    }
                }
                hostTime.pointee.valid = valid ? 1 : 0
                hostTime.pointee.newBuffer = 1
            }
            return render(actionFlags, timestamp, frameCount, outputBusNumber, outputData, events, pullInputBlock)
        }
    }

    public override func allocateRenderResources() throws {
        let inputChannelCount = inputBus?.format.channelCount ?? 0
        let outputChannelCount = self.outputBusses[0].format.channelCount
        kernel.initialize(Int32(outputChannelCount), outputBus!.format.sampleRate)
        processHelper?.setChannelCount(inputChannelCount, outputChannelCount)
        processHelper?.allocateInputBuffers(inputChannelCount, kernel.maximumFramesToRender())
        // Every output bus renders in one pass into helper-owned scratch; the
        // per-bus pulls copy their slice out (see OxoDrumsRenderCycle).
        processHelper?.allocateOutputBuffers(outputChannelCount,
                                             UInt32(Self.outputBusCount),
                                             kernel.maximumFramesToRender())
        try super.allocateRenderResources()
    }

    public override func deallocateRenderResources() {
        kernel.deInitialize()
        super.deallocateRenderResources()
    }

    public func setupParameterTree(_ parameterTree: AUParameterTree) {
        self.parameterTree = parameterTree
        for param in parameterTree.allParameters {
            kernel.setParameter(param.address, param.value)
        }
        setupParameterCallbacks()
    }

    private func setupParameterCallbacks() {
        parameterTree?.implementorValueObserver = { [weak self] param, value -> Void in
            self?.kernel.setParameter(param.address, value)
        }
        parameterTree?.implementorValueProvider = { [weak self] param in
            self?.kernel.getParameter(param.address) ?? 0
        }
        parameterTree?.implementorStringFromValueCallback = { param, valuePtr in
            guard let value = valuePtr?.pointee else { return "-" }
            return NSString.localizedStringWithFormat("%.f", value) as String
        }
    }
}

// MARK: - The AU as a DrumsEngineInterface

/// The shared Swift bridge's view of this instance: every call is one kernel
/// or document-engine method (C++ interop), the size + copy protocols folded
/// into `Data`.
extension OxoDrumsAudioUnitAudioUnit: DrumsEngineInterface {
    private func blob(size: Int32, copy: (UnsafeMutablePointer<UInt8>, Int32) -> Int32) -> Data? {
        guard size > 0 else { return nil }
        var data = Data(count: Int(size))
        let copied = data.withUnsafeMutableBytes { (raw: UnsafeMutableRawBufferPointer) -> Int32 in
            guard let base = raw.baseAddress else { return 0 }
            return copy(base.assumingMemoryBound(to: UInt8.self), size)
        }
        guard copied > 0 else { return nil }
        return Data(data.prefix(Int(copied)))
    }

    private func documentBlob(size: Int32) -> Data? {
        blob(size: size) { dst, capacity in document.CopyDocumentBlob(dst, capacity) }
    }

    private func withBytes<R>(_ data: Data, _ body: (UnsafePointer<UInt8>, Int32) -> R) -> R? {
        data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> R? in
            guard let base = raw.baseAddress else { return nil }
            return body(base.assumingMemoryBound(to: UInt8.self), Int32(data.count))
        }
    }

    // ---- kernel ----
    // The panel's "slot 0" = the SELECTED pad (OxoDrumsDocumentEngine::Panel*).
    func slotPreviewNoteOn(slot: Int, note: Int) { document.PanelSlotPreviewNoteOn(Int32(slot), Int32(note)) }
    func slotPreviewNoteOff(slot: Int, note: Int) { document.PanelSlotPreviewNoteOff(Int32(slot), Int32(note)) }
    func auditionStart(slot: Int, start: Int, end: Int, gainDb: Int, followEditorLoop: Bool) {
        document.PanelAuditionStart(Int32(slot), Int32(start), Int32(end), Int32(gainDb), followEditorLoop)
    }
    func auditionStop() { kernel.queueAuditionStop() }
    func previewSample(_ wav: Data) { _ = withBytes(wav) { document.PreviewSample($0, $1) } }
    func setEditorMidiCaptureRange(start: Int, end: Int, loop: Bool) {
        kernel.setEditorMidiCaptureRange(Int32(start), Int32(end), loop ? 1 : 0)
    }
    func readAnalyzer(point: Int, into dest: UnsafeMutablePointer<Float>, count: Int) -> Int {
        Int(kernel.readAnalyzer(Int32(point), dest, Int32(count)))
    }
    func hostSampleRate() -> Double { kernel.hostSampleRate() }
    func eqLfoOctaves() -> Float { kernel.eqLfoOctaves() }
    func setAuditionMonitorKnob(_ knob: Int) { kernel.setAuditionMonitorKnob(Int32(knob)) }
    func setBypassIndividualOutputs(_ bypass: Bool) { kernel.setBypassIndividualOutputs(bypass) }
    func resetPitchBend() { kernel.requestPitchBendReset() }
    func setInputCaptureConfig(mode: Int, gain: Int, monitor: Int) {
        kernel.setInputCaptureMode(Int32(mode))
        kernel.setInputCaptureGainKnob(Int32(gain))
        kernel.setInputMonitorKnob(Int32(monitor))
    }
    func setCaptureSyncQuantum(_ quarterBars: Int) { kernel.setCaptureSyncQuantum(Int32(quarterBars)) }
    func captureStart(slot: Int) { document.PanelCaptureStart(Int32(slot)) }
    func captureStop(slot: Int) { document.PanelCaptureStop(Int32(slot)) }
    func applyMidiMappings(_ values: [Int32]) { applyMIDIMappings(values) }
    func loadSlotSample(slot: Int, samples: [Float], sampleRate: Double, channels: Int, inPlace: Bool) {
        samples.withUnsafeBufferPointer { buffer in
            guard let base = buffer.baseAddress else { return }
            document.PanelLoadSlotSample(Int32(slot), base, Int32(buffer.count), sampleRate, Int32(channels), inPlace)
        }
    }
    func applyConfig(_ values: [Int32]) {
        // The panel's 80-int buffer is the SELECTED pad's: the document
        // engine patches it into the live 64-pad buffer and pushes that.
        values.withUnsafeBufferPointer { buffer in
            guard let base = buffer.baseAddress else { return }
            document.PanelApplyConfig(base, Int32(buffer.count))
        }
    }
    func padNoteOn(slot: Int, velocity: Int) { _ = kernel.queuePadNoteOn(Int32(slot), Int32(velocity)) }
    func padNoteOff(slot: Int) { _ = kernel.queuePadNoteOff(Int32(slot)) }
    func padStop(slot: Int) { _ = kernel.queuePadStop(Int32(slot)) }
    func setLiveStepRecord(_ on: Bool) { kernel.setLiveStepRecord(on) }
    func setPadPlayMode(_ mode: Int32) { kernel.setPadPlayMode(mode) }
    func setMidiInCaptureChannel(_ zeroBasedOrMinus1: Int32) { kernel.setIncomingMIDICaptureChannel(zeroBasedOrMinus1) }

    // ---- kernel polls ----
    func slotActivityMask(word: Int) -> UInt64 { kernel.slotActivityMask(Int32(word)) }
    func controlModulation(slot: Int, targetCode: Int) -> Int {
        Int(document.PanelControlModulation(Int32(slot), Int32(targetCode)))
    }
    func padControlModulation(slot: Int, targetCode: Int) -> Int {
        Int(kernel.controlModulationValue(Int32(slot), Int32(targetCode)))
    }
    func inputMeterDb() -> Float { Float(kernel.inputMeterDb()) }
    func captureSyncState() -> Int { Int(kernel.captureSyncState()) }
    func captureSyncPhase() -> Float { Float(kernel.captureSyncPhase()) }
    func captureBarPhase() -> Float { Float(kernel.captureBarPhase()) }
    func voicePlayheadPosition(voice: Int) -> Float { Float(kernel.voicePlayheadPosition(Int32(voice))) }
    func auditionPlayheadPosition() -> Float { Float(kernel.auditionPlayheadPosition()) }
    func popMidiCCChangeEvent() -> Int32 { Int32(document.PanelPopMidiCCChangeEvent()) }
    func lastCCSeen() -> Int32 { kernel.lastCCSeen() }
    func dequeueFinishedCaptureSlotIndex() -> Int32 { Int32(document.PanelDequeueFinishedCaptureSlotIndex()) }
    func finishedCaptureFrameCount() -> Int32 { kernel.currentFinishedCaptureFrameCount() }
    func finishedCaptureChannelCount() -> Int32 { kernel.currentFinishedCaptureChannelCount() }
    func finishedCaptureSampleRate() -> Double { kernel.currentFinishedCaptureSampleRate() }
    func copyFinishedCaptureFrames(into dest: UnsafeMutablePointer<Float>, capacity: Int) -> Int32 {
        kernel.copyCurrentFinishedCaptureFrames(dest, Int32(capacity))
    }
    func releaseFinishedCapture() { kernel.releaseCurrentFinishedCapture() }
    func captureMaxFrames() -> Int32 { kernel.inputCaptureMaxFrames() }
    func playheadStep(engine: Int) -> Int32 { kernel.playheadStep(Int32(engine)) }
    func launchProgress(engine: Int) -> Double { kernel.launchProgress(Int32(engine)) }
    func isResyncArmed() -> Bool { kernel.resyncArmed() }
    func measureProgress() -> Double { kernel.measureProgress() }

    // ---- document ----
    func pushPresetBlob(_ simplePresetJSON: Data) { _ = withBytes(simplePresetJSON) { document.PushPresetBlob($0, $1) } }
    func presetBlob() -> Data? {
        blob(size: document.PresetBlobSize()) { dst, capacity in document.CopyPresetBlob(dst, capacity) }
    }
    func sessionThemeId() -> String? {
        guard let data = blob(size: document.SessionThemeIdSize(), copy: { dst, capacity in
            document.CopySessionThemeId(dst, capacity)
        }), let id = String(data: data, encoding: .utf8), !id.isEmpty else { return nil }
        return id
    }
    func setSessionThemeId(_ id: String?) {
        Self.withOptionalCString(id) { document.SetSessionThemeId($0) }
    }
    func restoredBlobGeneration() -> UInt64 { document.RestoredBlobGeneration() }
    func documentRevision() -> UInt64 { document.DocumentRevision() }
    func loadDocument(_ data: Data, presetFolder: String?) -> Int32 {
        withBytes(data) { bytes, count in
            Self.withOptionalCString(presetFolder) { Int32(document.LoadDocumentBytes(bytes, count, $0)) }
        } ?? 2
    }
    func setSampleDataFolder(_ path: String) { path.withCString { document.SetSampleDataFolder($0) } }
    /// iPad: `$FACTORY` is the appex bundle's, set once in init.
    func repickSampleFactoryFolder() {}
    func importGeistFile(path: String) -> Data? {
        documentBlob(size: path.withCString { document.ImportGeistFile($0) })
    }
    func documentBlob(presetFolder: String?, consolidate: Bool) -> Data? {
        documentBlob(size: Self.withOptionalCString(presetFolder) { document.DocumentBlobSize($0, consolidate) })
    }
    func exportPreset(_ data: Data?, sourceFolder: String?, exportFolder: String, name: String) -> Data? {
        let size: Int32 = Self.withOptionalCString(sourceFolder) { source in
            exportFolder.withCString { export in
                name.withCString { name in
                    guard let data else { return document.ExportPresetSize(nil, 0, source, export, name) }
                    return withBytes(data) { document.ExportPresetSize($0, $1, source, export, name) } ?? 0
                }
            }
        }
        return documentBlob(size: size)
    }
    /// A NULL C string for nil (the engine's folder arguments are optional).
    private static func withOptionalCString<R>(_ string: String?, _ body: (UnsafePointer<CChar>?) -> R) -> R {
        guard let string else { return body(nil) }
        return string.withCString { body($0) }
    }
    func documentSummary() -> Data? {
        blob(size: document.SummarySize()) { dst, capacity in document.CopySummary(dst, capacity) }
    }
    func selectedSlot() -> Int { Int(document.SelectedSlot()) }
    func setSelectedPad(engine: Int, pad: Int) { document.SetSelectedPad(Int32(engine), Int32(pad)) }
    func setSequencerView(zoom: Double, center: Double) { document.SetSequencerView(zoom, center) }
    func clearPad(slot: Int) { document.ClearPad(Int32(slot)) }
    func loadPadSampleFile(slot: Int, path: String, append: Bool) -> Bool {
        path.withCString { document.LoadPadSampleFile(Int32(slot), $0, append) } != 0
    }
    func loadPadSample(slot: Int, wav: Data, name: String) {
        _ = withBytes(wav) { bytes, count in name.withCString { document.LoadPadSample(Int32(slot), bytes, count, $0) } }
    }
    func addPadSampleLayer(slot: Int, wav: Data, name: String) {
        _ = withBytes(wav) { bytes, count in name.withCString { document.AddPadSampleLayer(Int32(slot), bytes, count, $0) } }
    }
    func removePadSampleLayer(slot: Int, layer: Int) { document.RemovePadSampleLayer(Int32(slot), Int32(layer)) }
    func clearPadSampleLayers(slot: Int) { document.ClearPadSampleLayers(Int32(slot)) }
    func setPadVisibleLayer(slot: Int, layer: Int) { document.SetPadVisibleLayer(Int32(slot), Int32(layer)) }
    func swapPads(_ a: Int, _ b: Int) { document.SwapPads(Int32(a), Int32(b)) }
    func copyPad(from: Int, to: Int) { document.CopyPad(Int32(from), Int32(to)) }
    func initializeDocument() { document.InitializeDocument() }
    func documentIsDefault() -> Bool { document.DocumentIsDefault() }
    func setPadChokeGroup(slot: Int, group: Int) { document.SetPadChokeGroup(Int32(slot), Int32(group)) }
    func renamePad(slot: Int, name: String) { name.withCString { document.RenamePad(Int32(slot), $0) } }
    func padDocument(slot: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data? {
        documentBlob(size: Self.withOptionalCString(presetFolder) { folder in
            Self.withOptionalCString(name) { document.PadDocumentSize(Int32(slot), folder, consolidate, $0) }
        })
    }
    func renameEngine(engine: Int, name: String) { name.withCString { document.RenameEngine(Int32(engine), $0) } }
    func renameKit(engine: Int, name: String) { name.withCString { document.RenameKit(Int32(engine), $0) } }
    func renameScene(scene: Int, name: String) { name.withCString { document.RenameScene(Int32(scene), $0) } }
    func initializeEngine(engine: Int, scope: DrumsEngineInitScope) {
        document.InitializeEngine(Int32(engine), Int32(scope.rawValue))
    }
    func engineDocument(engine: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data? {
        documentBlob(size: Self.withOptionalCString(presetFolder) { folder in
            Self.withOptionalCString(name) { document.EngineDocumentSize(Int32(engine), folder, consolidate, $0) }
        })
    }
    func loadTrack(_ data: Data, presetFolder: String?, sourceTrack: Int, targetTrack: Int) -> Int32 {
        withBytes(data) { bytes, count in
            Self.withOptionalCString(presetFolder) {
                Int32(document.LoadTrackBytes(bytes, count, $0, Int32(sourceTrack), Int32(targetTrack)))
            }
        } ?? 2
    }
    func trackList(_ data: Data) -> Data? {
        documentBlob(size: withBytes(data) { document.TrackListSize($0, $1) } ?? 0)
    }
    func kitDocument(engine: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data? {
        documentBlob(size: Self.withOptionalCString(presetFolder) { folder in
            Self.withOptionalCString(name) { document.KitDocumentSize(Int32(engine), folder, consolidate, $0) }
        })
    }
    func patternDocument(engine: Int) -> Data? { documentBlob(size: document.PatternDocumentSize(Int32(engine))) }
    func sequencerClipboard(engine: Int, kind: DrumsSequencerClipboard, pattern: Int, pad: Int) -> Data? {
        documentBlob(size: document.SequencerClipboardSize(Int32(engine), Int32(kind.rawValue), Int32(pattern), Int32(pad)))
    }
    func pasteSequencerClipboard(_ data: Data, engine: Int, kind: DrumsSequencerClipboard, pattern: Int, pad: Int) -> Int32 {
        withBytes(data) { bytes, count in
            Int32(document.PasteSequencerClipboard(Int32(engine), Int32(kind.rawValue), Int32(pattern), Int32(pad), bytes, count))
        } ?? 2
    }
    func patternEdit(engine: Int, command: Int, _ a: Int32, _ b: Int32, _ c: Int32, _ d: Int32, _ e: Int32) -> Int32 {
        document.PatternEdit(Int32(engine), Int32(command), a, b, c, d, e)
    }
    func resolvePendingLaunches() -> Bool { document.ResolvePendingLaunches() }
    func drainRecordedHits() -> Bool { document.DrainRecordedHits() }
    func historyUndoDepth() -> Int { Int(document.HistoryUndoDepth()) }
    func historyPushCount() -> Int { Int(document.HistoryPushCount()) }
    func historyCanRedo() -> Bool { document.HistoryCanRedo() }
    func historyUndo() -> Bool { document.HistoryUndo() }
    func historyRedo() -> Bool { document.HistoryRedo() }

    /// The engine pulls the panel's blob lazily at fullState time through two
    /// C callbacks; the AU rides along as the context (it outlives the
    /// editor, and clears the provider when the editor goes).
    func setBlobProvider(_ provider: DrumsBlobProvider?) {
        blobProvider = provider
        guard provider != nil else {
            document.SetBlobProvider(nil, nil, nil)
            return
        }
        let context = Unmanaged.passUnretained(self).toOpaque()
        document.SetBlobProvider(context, { context in
            guard let context else { return 0 }
            let au = Unmanaged<OxoDrumsAudioUnitAudioUnit>.fromOpaque(context).takeUnretainedValue()
            au.providerBlobCache = au.blobProvider?()
            return Int32(au.providerBlobCache?.count ?? 0)
        }, { context, dst, capacity in
            guard let context, let dst else { return 0 }
            let au = Unmanaged<OxoDrumsAudioUnitAudioUnit>.fromOpaque(context).takeUnretainedValue()
            guard let blob = au.providerBlobCache, !blob.isEmpty else { return 0 }
            let count = min(blob.count, Int(capacity))
            blob.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
                guard let base = raw.baseAddress else { return }
                dst.update(from: base.assumingMemoryBound(to: UInt8.self), count: count)
            }
            au.providerBlobCache = nil
            return Int32(count)
        })
    }
}
