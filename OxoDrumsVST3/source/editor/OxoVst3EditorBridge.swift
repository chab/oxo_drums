//
//  OxoVst3EditorBridge.swift
//  VST3 editor entry points: creates a per-instance SampleStore (Oxo Simple's
//  panel store — TRANSITIONAL, it edits the SELECTED pad as a one-slot
//  preset until the Drums store lands) wired to the OxoDrumsVst3Engine
//  hooks, and wraps OxoSimpleRootView in an NSHostingView.
//
//  Parity notes vs Simple's AUv3 (AudioUnitViewController + AU adoptPreset):
//  - the store edit path goes hostedAdoptPreset -> load changed slot samples
//    -> push config, exactly like the AU (the engine maps "slot 0" to the
//    selected pad and patches its 80-int buffer into the 64-pad one);
//  - the 30 Hz poll drains the same kernel channels (activity mask, input
//    meter, finished captures, mapped-CC changes, last CC seen);
//  - host state is the ENGINE's Drums document; the blob provider hands the
//    engine this store's one-slot preset at getState time (merged into the
//    selected pad), pushed once more at editor close; a restore hands the
//    selected pad back as a one-slot preset;
//  - INPUT capture works (the sidechain feeds it), so hostedIsInstrument
//    stays false;
//  - the sequencer wiring (hostedAppPlay* -> steps hooks) is a byte-mirror of
//    oxo_steps' VST3 bridge, so parent diffs port.
//

import AppKit
import Combine
import SwiftUI
import UniformTypeIdentifiers

// MARK: - Steps config buffer (byte-mirror of oxo_steps' VST3 bridge)

private let kTrackLimit = Int(OXO_VST3_TRACK_LIMIT)
private let kStepLimit = Int(OXO_VST3_STEP_LIMIT)
private let kChordIntervalLimit = Int(OXO_VST3_CHORD_INTERVAL_LIMIT)
private let kStepChordNoteLimit = Int(OXO_VST3_STEP_CHORD_NOTE_LIMIT)
private let kNotePoolLimit = Int(OXO_VST3_NOTE_POOL_LIMIT)
// Mirrors OXO_VST3_CONFIG_BUFFER_COUNT (function-like macros are not imported).
private let kConfigBufferCount = 4 + kNotePoolLimit
    + 22 * kTrackLimit
    + kTrackLimit * kChordIntervalLimit
    + 5 * kTrackLimit * kStepLimit
    + kTrackLimit * kStepLimit * kStepChordNoteLimit
    + 6 * kTrackLimit * kStepLimit

private func appendFixed(_ dst: inout [Int32], _ src: [Int], _ count: Int) {
    for i in 0..<count {
        dst.append(i < src.count ? Int32(clamping: src[i]) : 0)
    }
}

// Flat int32 config buffer (layout in OxoVst3Bridge.h), shared by the
// configure and scene/pattern launch paths.
private func encodeConfigBuffer(_ trackCount: Int,
                                _ resolutions: [Int],
                                _ channels: [Int],
                                _ trackMutes: [Int],
                                _ ccANumbers: [Int],
                                _ ccBNumbers: [Int],
                                _ portamentoCCs: [Int],
                                _ portamentoOnValues: [Int],
                                _ portamentoOffValues: [Int],
                                _ lastSteps: [Int],
                                _ directions: [Int],
                                _ tieLastSteps: [Int],
                                _ notesLastSteps: [Int],
                                _ octaveLastSteps: [Int],
                                _ velocityLastSteps: [Int],
                                _ lengthLastSteps: [Int],
                                _ probabilityLastSteps: [Int],
                                _ ccALastSteps: [Int],
                                _ ccBLastSteps: [Int],
                                _ gateSteps: [Int],
                                _ tieSteps: [Int],
                                _ notesSteps: [Int],
                                _ noteStepChordCounts: [Int],
                                _ noteStepChordValues: [Int],
                                _ octaveSteps: [Int],
                                _ velocitySteps: [Int],
                                _ lengthSteps: [Int],
                                _ probabilitySteps: [Int],
                                _ ccASteps: [Int],
                                _ ccBSteps: [Int],
                                _ fillModes: [Int],
                                _ fixSteps: [Int],
                                _ trackOctaves: [Int],
                                _ trackTransposes: [Int],
                                _ outputChordCounts: [Int],
                                _ outputChordIntervals: [Int],
                                _ notePool: [Int],
                                _ swingPercent: Int) -> [Int32] {
    var buffer: [Int32] = []
    buffer.reserveCapacity(kConfigBufferCount)
    buffer.append(Int32(bitPattern: UInt32(OXO_VST3_CONFIG_MAGIC)))
    buffer.append(Int32(clamping: trackCount))
    buffer.append(Int32(clamping: swingPercent))
    buffer.append(Int32(clamping: min(notePool.count, kNotePoolLimit)))
    appendFixed(&buffer, notePool, kNotePoolLimit)

    appendFixed(&buffer, resolutions, kTrackLimit)
    appendFixed(&buffer, channels, kTrackLimit)
    appendFixed(&buffer, trackMutes, kTrackLimit)
    appendFixed(&buffer, ccANumbers, kTrackLimit)
    appendFixed(&buffer, ccBNumbers, kTrackLimit)
    appendFixed(&buffer, portamentoCCs, kTrackLimit)
    appendFixed(&buffer, portamentoOnValues, kTrackLimit)
    appendFixed(&buffer, portamentoOffValues, kTrackLimit)
    appendFixed(&buffer, lastSteps, kTrackLimit)
    appendFixed(&buffer, directions, kTrackLimit)
    appendFixed(&buffer, tieLastSteps, kTrackLimit)
    appendFixed(&buffer, notesLastSteps, kTrackLimit)
    appendFixed(&buffer, octaveLastSteps, kTrackLimit)
    appendFixed(&buffer, velocityLastSteps, kTrackLimit)
    appendFixed(&buffer, lengthLastSteps, kTrackLimit)
    appendFixed(&buffer, probabilityLastSteps, kTrackLimit)
    appendFixed(&buffer, ccALastSteps, kTrackLimit)
    appendFixed(&buffer, ccBLastSteps, kTrackLimit)
    appendFixed(&buffer, fillModes, kTrackLimit)
    appendFixed(&buffer, trackOctaves, kTrackLimit)
    appendFixed(&buffer, trackTransposes, kTrackLimit)
    appendFixed(&buffer, outputChordCounts, kTrackLimit)

    appendFixed(&buffer, outputChordIntervals, kTrackLimit * kChordIntervalLimit)

    appendFixed(&buffer, gateSteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, tieSteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, notesSteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, fixSteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, noteStepChordCounts, kTrackLimit * kStepLimit)
    appendFixed(&buffer, noteStepChordValues, kTrackLimit * kStepLimit * kStepChordNoteLimit)
    appendFixed(&buffer, octaveSteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, velocitySteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, lengthSteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, probabilitySteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, ccASteps, kTrackLimit * kStepLimit)
    appendFixed(&buffer, ccBSteps, kTrackLimit * kStepLimit)
    return buffer
}

// MARK: - Editor holder

/// The hosting view, with a keyboard route of its own: hosts that keep their
/// OWN window key while a plugin editor is focused (Logic Pro) deliver keyDown
/// through the responder chain rather than to the editor window, where the
/// holder's NSEvent monitor used to look. Escape / Return / arrows are handled
/// here too; anything the plugin does not use goes on to the host's view, so
/// the host keeps its shortcuts and SwiftUI text fields keep their typing.
private final class OxoVst3HostingView: NSHostingView<DrumsRootView> {
    var onKeyDown: ((NSEvent) -> Bool)?
    /// Drag & drop of an audio file onto the waveform block (Finder, or a
    /// DAW's audio region), or onto the audio editor's wave while it is up.
    /// Handled here in AppKit rather than with SwiftUI's `.onDrop`: hosts
    /// that export regions as FILE PROMISES (Logic) need an
    /// `NSFilePromiseReceiver`, which only the pasteboard hands out, and
    /// Steinberg hosts (Cubase / Nuendo, also Studio One) drag an event as
    /// plain TEXT in their Clipboard VST-XML format — no file URL at all.
    weak var dropStore: SampleStore?
    /// OXO DRUMS: a drop lands on a PAD (loads it there) or on the Simple
    /// panel's waveform (the selected pad), see `dropTarget(_:)`.
    weak var dropDrums: DrumsStore?
    private var dropAccepted = false
    private var dropPad: Int?

    private enum DropTarget: Equatable {
        case waveform
        case pad(Int)
        /// A track tab of the top bar: only a `.oxdtrack` lands there.
        case track(Int)
        /// The sequencer: only a MIDI file lands there, replacing this
        /// pattern (a PATTERNS chip = that one, elsewhere = the one shown).
        case pattern(Int)
    }

    /// What the current drag carries, resolved once per drag sequence (the
    /// pasteboard is re-read on every mouse move otherwise).
    private enum DropPayload {
        /// A real file; `trim` = the dragged event's range inside it, frames.
        case file(URL, trim: Range<Int>?)
        /// Several audio files at once: the pad's ROUND-ROBIN set.
        case files([URL])
        case promise(NSFilePromiseReceiver)
        /// A Standard MIDI File (Finder, the Browser) or one PROMISED (a
        /// Logic MIDI region): the sequencer's only payload.
        case midi(URL)
        case midiPromise(NSFilePromiseReceiver)

        var isMidi: Bool {
            switch self {
            case .midi, .midiPromise: return true
            default: return false
            }
        }
    }
    private var cachedPayload: (sequence: Int, payload: DropPayload?)?

    required init(rootView: DrumsRootView) {
        super.init(rootView: rootView)
        registerForDraggedTypes(
            [.fileURL, .string]
                + NSFilePromiseReceiver.readableDraggedTypes.map { NSPasteboard.PasteboardType($0) })
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("OxoVst3HostingView is code-only") }

    override var acceptsFirstResponder: Bool { true }

    // MARK: Crisp text under the zoom

    /// The canvas is laid out at design size and zoomed by the root's
    /// `scaleEffect`, a Core Animation transform: SwiftUI rasterises every
    /// text / shape layer at the display's backing scale and CA stretches the
    /// bitmap, so 150 % text is a blurred 100 % text. Fix: walk the layer tree
    /// and raise each drawn layer's `contentsScale` by the NET transform above
    /// it (`backing x zoom`), then let SwiftUI redraw it at that density. Only
    /// layers SwiftUI draws through its delegate are touched (a plain fill or a
    /// Metal surface has nothing to redraw); a layer at net scale 1 (the
    /// waveform's inverse-scaled canvas) keeps the backing scale. Runs after
    /// every layout and on a slow timer, since SwiftUI hands new layers the
    /// backing scale and relayouts reset some of them — an unbumped layer
    /// shows blurred for at most one tick.
    private var crispTimer: Timer?
    private var lastCrispZoom: CGFloat = 1
    private static let crispInterval: TimeInterval = 0.1

    deinit { crispTimer?.invalidate() }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        crispTimer?.invalidate()
        crispTimer = nil
        guard window != nil else { return }
        let timer = Timer(timeInterval: Self.crispInterval, repeats: true) { [weak self] _ in
            self?.raiseLayerContentsScale()
        }
        timer.tolerance = Self.crispInterval / 2
        RunLoop.main.add(timer, forMode: .common)
        crispTimer = timer
    }

    override func layout() {
        super.layout()
        raiseLayerContentsScale()
    }

    private func raiseLayerContentsScale() {
        guard let root = layer, let backing = window?.backingScaleFactor, backing > 0 else { return }
        let zoom = DrumsL.canvas.w > 0 ? bounds.width / DrumsL.canvas.w : 1
        if zoom <= 1.01 && lastCrispZoom <= 1.01 { return }
        lastCrispZoom = zoom
        root.sublayers?.forEach { Self.raiseContentsScale(of: $0, netScale: 1, backing: backing) }
    }

    private static func raiseContentsScale(of layer: CALayer, netScale: CGFloat, backing: CGFloat) {
        let transform = layer.affineTransform()
        let net = netScale * max(abs(transform.a), abs(transform.d))
        if layer.delegate != nil {
            let target = backing * max(net, 1)
            if abs(layer.contentsScale - target) > 0.01 {
                // A layer holding a CGImage (SwiftUI's ImageLayer: SF Symbols such
                // as `gearshape`) is never redrawn by its delegate: `setNeedsDisplay`
                // only wiped it, the icon vanished. A bitmap `Image` (the tips
                // picture) sits in an ImageLayer whose contents is NOT a CGImage:
                // matched by class, same wipe otherwise.
                let holdsImage = layer.contents.map { CFGetTypeID($0 as CFTypeRef) == CGImage.typeID } ?? false
                    || NSStringFromClass(type(of: layer)).hasSuffix("ImageLayer")
                if !holdsImage {
                    layer.contentsScale = target
                    layer.setNeedsDisplay()
                }
            }
        }
        layer.sublayers?.forEach { raiseContentsScale(of: $0, netScale: net, backing: backing) }
    }

    /// Click-through: a knob grab in an unfocused editor window starts the
    /// drag right away instead of only activating the window (the mouse wheel
    /// already worked this way; standard plugin behaviour).
    override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

    // MARK: Drag destination

    private static let audioReadingOptions: [NSPasteboard.ReadingOptionKey: Any] = [
        .urlReadingFileURLsOnly: true,
        .urlReadingContentsConformToTypes: [UTType.audio.identifier],
    ]

    private func droppedAudioURLs(_ pasteboard: NSPasteboard) -> [URL] {
        let audio = (pasteboard.readObjects(forClasses: [NSURL.self], options: Self.audioReadingOptions) as? [URL]) ?? []
        // MIDI conforms to public.audio: never a sample.
        return audio.filter { !DrumsStore.isMidiFile($0) }
    }

    private func droppedMidiURL(_ pasteboard: NSPasteboard) -> URL? {
        let urls = pasteboard.readObjects(forClasses: [NSURL.self], options: [.urlReadingFileURLsOnly: true]) as? [URL]
        return urls?.first { DrumsStore.isMidiFile($0) }
    }

    private static func promisesMidi(_ promise: NSFilePromiseReceiver) -> Bool {
        promise.fileTypes.contains { UTType($0)?.conforms(to: .midi) ?? false }
    }

    private func droppedAudioURL(_ pasteboard: NSPasteboard) -> URL? {
        droppedAudioURLs(pasteboard).first ?? droppedKitURL(pasteboard)
    }

    /// A Drums document (`.oxd` / `.oxdkit` / `.oxdpad`, an Oxo Simple `.oxs`) or a Geist file
    /// (the Browser lists them beside the audio files): dropped anywhere a
    /// sample lands, a preset replaces everything, a kit loads into the
    /// SELECTED engine, a pad into the pad under the drop (the selected one
    /// from the waveform), a Geist file goes through
    /// `DrumsStore.requestGeistImport`.
    private func droppedKitURL(_ pasteboard: NSPasteboard) -> URL? {
        let urls = pasteboard.readObjects(forClasses: [NSURL.self], options: [.urlReadingFileURLsOnly: true]) as? [URL]
        return urls?.first { DrumsStore.isDocumentFile($0) || DrumsStore.isGeistFile($0) }
    }

    private func droppedFilePromise(_ pasteboard: NSPasteboard) -> NSFilePromiseReceiver? {
        (pasteboard.readObjects(forClasses: [NSFilePromiseReceiver.self], options: nil) as? [NSFilePromiseReceiver])?.first
    }

    /// Clipboard VST-XML (steinbergmedia.github.io/vst3_dev_portal, "Clipboard
    /// VST-XML"): `<vst-xml><region><filename>path</filename><start>s</start>
    /// <end>e</end>…`, start / end in the file's frames. The FIRST region
    /// with an existing file wins (a multi-event drag is one sample here); a
    /// `join` region's first segment is taken as a plain file, whole.
    private func droppedVstXmlRegion(_ pasteboard: NSPasteboard) -> (url: URL, trim: Range<Int>?)? {
        guard let text = pasteboard.string(forType: .string), text.contains("<vst-xml"),
              let doc = try? XMLDocument(xmlString: text, options: []),
              let regions = try? doc.nodes(forXPath: "/vst-xml/region") else { return nil }
        for region in regions {
            guard let fileNode = try? region.nodes(forXPath: "filename | segment/filename").first,
                  let path = fileNode.stringValue?.trimmingCharacters(in: .whitespacesAndNewlines),
                  !path.isEmpty else { continue }
            let url = path.hasPrefix("file:") ? URL(string: path) : URL(fileURLWithPath: path)
            guard let url, url.isFileURL, FileManager.default.fileExists(atPath: url.path) else { continue }
            func frames(_ tag: String) -> Int? {
                guard let text = (try? region.nodes(forXPath: tag))?.first?.stringValue else { return nil }
                return Int(text.trimmingCharacters(in: .whitespacesAndNewlines))
            }
            let trim: Range<Int>? = {
                guard fileNode.parent === region, let start = frames("start"), let end = frames("end"),
                      end > start, start >= 0 else { return nil }
                return start..<end
            }()
            return (url, trim)
        }
        return nil
    }

    private func dropPayload(_ sender: NSDraggingInfo) -> DropPayload? {
        let sequence = sender.draggingSequenceNumber
        if let cached = cachedPayload, cached.sequence == sequence { return cached.payload }
        let pasteboard = sender.draggingPasteboard
        let payload: DropPayload?
        let audioURLs = droppedAudioURLs(pasteboard)
        if audioURLs.count > 1 {
            payload = .files(audioURLs)
        } else if let url = droppedAudioURL(pasteboard) {
            payload = .file(url, trim: nil)
        } else if let url = droppedMidiURL(pasteboard) {
            payload = .midi(url)
        } else if let region = droppedVstXmlRegion(pasteboard) {
            payload = .file(region.url, trim: region.trim)
        } else if let promise = droppedFilePromise(pasteboard) {
            payload = Self.promisesMidi(promise) ? .midiPromise(promise) : .promise(promise)
        } else {
            payload = nil
        }
        cachedPayload = (sequence, payload)
        return payload
    }

    /// The drop target under the pointer, in Drums design points (the root
    /// view is width-driven and top-left aligned, see DrumsRootView): a pad
    /// of the Pads panel, the Simple panel's waveform block, or the audio
    /// editor's body while the editor covers the sampler zone (the EQ covers
    /// it with no target). The pads and track tabs around them stay targets.
    private func dropTarget(_ sender: NSDraggingInfo) -> DropTarget? {
        guard bounds.width > 0 else { return nil }
        let point = convert(sender.draggingLocation, from: nil)
        let scale = DrumsL.canvas.w / bounds.width
        let x = point.x * scale
        let y = (isFlipped ? point.y : bounds.height - point.y) * scale
        let canvasPoint = CGPoint(x: x, y: y)
        let inside = { (zone: OxoRect) in x >= zone.x && x < zone.maxX && y >= zone.y && y < zone.maxY }
        if dropStore?.isAudioEditorPresented == true || dropStore?.isEqPresented == true {
            if inside(DrumsL.samplerZone) {
                return dropStore?.isAudioEditorPresented == true && inside(AudioEditorHost.dropZone) ? .waveform : nil
            }
        } else if inside(DrumsL.simple(OxoL.Wave.block)) {
            return .waveform
        }
        if let pad = DrumsL.Pads.pad(at: canvasPoint) { return .pad(pad) }
        if let track = DrumsL.Engines.track(at: canvasPoint) { return .track(track) }
        if inside(DrumsL.Sequencer.plate), let dropDrums, !dropDrums.mixerVisible {
            let chip = (0..<DrumsStore.patternsPerEngine).first { inside(DrumsL.Sequencer.patternButton($0)) }
            return .pattern(chip ?? dropDrums.pattern.index)
        }
        return nil
    }

    /// The `.oxdtrack` a drag carries (a track tab takes nothing else).
    private func droppedTrackURL(_ sender: NSDraggingInfo) -> URL? {
        guard case .file(let url, _)? = dropPayload(sender),
              DrumsStore.documentFileKind(of: url) == .track else { return nil }
        return url
    }

    /// The audio editor's drag-out handle (its selection as a WAV) passing
    /// over its own window. The Browser's file rows drag from this window too
    /// and land anywhere a sample does.
    private func isEditorDrag(_ sender: NSDraggingInfo) -> Bool {
        guard let source = sender.draggingSource as? AudioEditorDragSourceView else { return false }
        return source.window === window
    }

    /// A PAD of this very window being dragged (`DrumsPadDragSession`): the
    /// pad under the pointer, other than the source, is the target of a SWAP
    /// (`.move`, plain arrow) or — Option held, AppKit narrows the mask to
    /// `.copy` — a COPY ("+" cursor). Nothing else in the window takes it
    /// (the waveform would copy the pad onto itself). The pasteboard is
    /// never read, so the lazy `.oxdpad` is not written.
    private func ownPadDragTarget(_ sender: NSDraggingInfo) -> (pad: Int, copy: Bool)? {
        guard let session = sender.draggingSource as? DrumsPadDragSession, session.isOwn(window),
              case .pad(let pad)? = dropTarget(sender), pad != session.sourcePad else { return nil }
        return (pad, sender.draggingSourceOperationMask == .copy)
    }

    /// A PATTERNS chip of this very window being dragged
    /// (`DrumsPatternDragSession`): ANOTHER chip under the pointer = the
    /// target of a SWAP (`.move`) or, Option held, a COPY. Nothing else in
    /// the window takes it, and the pasteboard (the lazy `.mid`) is never read.
    private func ownPatternDragTarget(_ sender: NSDraggingInfo) -> (pattern: Int, copy: Bool)? {
        guard let session = sender.draggingSource as? DrumsPatternDragSession, session.isOwn(window),
              dropDrums?.mixerVisible == false, bounds.width > 0 else { return nil }
        let point = convert(sender.draggingLocation, from: nil)
        let scale = DrumsL.canvas.w / bounds.width
        let x = point.x * scale
        let y = (isFlipped ? point.y : bounds.height - point.y) * scale
        guard let chip = (0..<DrumsStore.patternsPerEngine).first(where: {
            DrumsL.Sequencer.patternButton($0).cgRect.contains(CGPoint(x: x, y: y))
        }), chip != session.sourcePattern else { return nil }
        return (chip, sender.draggingSourceOperationMask == .copy)
    }

    private func dragOperation(_ sender: NSDraggingInfo) -> NSDragOperation {
        if let session = sender.draggingSource as? DrumsPatternDragSession, session.isOwn(window) {
            let target = ownPatternDragTarget(sender)
            setDropAccepted(false, pattern: target?.pattern)
            guard let target else { return [] }
            return target.copy ? .copy : .move
        }
        if let session = sender.draggingSource as? DrumsPadDragSession, session.isOwn(window) {
            let target = ownPadDragTarget(sender)
            setDropAccepted(target != nil, pad: target?.pad)
            dropDrums?.updatePadDrag(target: target?.pad, copy: target?.copy ?? false)
            guard let target else { return [] }
            return target.copy ? .copy : .move
        }
        let target = acceptedTarget(sender)
        if case .track(let track)? = target {
            setDropAccepted(false, track: track)
            return .copy
        }
        if case .pattern(let pattern)? = target {
            setDropAccepted(false, pattern: pattern)
            return .copy
        }
        setDropAccepted(target != nil && target != .pad(-1), pad: { if case .pad(let pad)? = target { return pad }; return nil }())
        return target != nil ? .copy : []
    }

    /// The target is decided BEFORE the payload is read: the editor's drag
    /// writes its WAV lazily, on the first read, so only over a pad it takes.
    private func acceptedTarget(_ sender: NSDraggingInfo) -> DropTarget? {
        guard let store = dropStore, let target = dropTarget(sender) else { return nil }
        switch target {
        case .waveform:
            // The editor's own selection never lands back on its wave.
            guard store.acceptsSampleDrop, !isEditorDrag(sender) else { return nil }
        case .pad(let pad):
            // ... nor on the pad it edits (the selected one): Trim does that.
            guard store.acceptsPadDrop, let dropDrums,
                  !(isEditorDrag(sender) && pad == dropDrums.selectedPad) else { return nil }
        case .track, .pattern:
            guard store.acceptsPadDrop, dropDrums != nil, !isEditorDrag(sender) else { return nil }
        }
        guard let payload = dropPayload(sender) else { return nil }
        if case .track = target, droppedTrackURL(sender) == nil { return nil }
        // A MIDI file lands on the sequencer only, and nothing else does.
        let onSequencer: Bool = { if case .pattern = target { return true }; return false }()
        guard payload.isMidi == onSequencer else { return nil }
        return target
    }

    private func setDropAccepted(_ accepted: Bool, pad: Int? = nil, track: Int? = nil, pattern: Int? = nil) {
        if dropDrums?.dropTargetPattern != pattern { dropDrums?.dropTargetPattern = pattern }
        let waveform = accepted && pad == nil
        if waveform != dropAccepted {
            dropAccepted = waveform
            dropStore?.isWaveformDropTargeted = waveform
        }
        if pad != dropPad {
            dropPad = pad
            dropDrums?.dropTargetPad = pad
        }
        if dropDrums?.dropTargetTrack != track { dropDrums?.dropTargetTrack = track }
    }

    override func draggingEntered(_ sender: NSDraggingInfo) -> NSDragOperation { dragOperation(sender) }
    override func draggingUpdated(_ sender: NSDraggingInfo) -> NSDragOperation { dragOperation(sender) }
    override func draggingExited(_ sender: NSDraggingInfo?) { setDropAccepted(false) }
    override func draggingEnded(_ sender: NSDraggingInfo) {
        setDropAccepted(false)
        cachedPayload = nil
    }

    override func performDragOperation(_ sender: NSDraggingInfo) -> Bool {
        setDropAccepted(false)
        if let session = sender.draggingSource as? DrumsPatternDragSession, session.isOwn(window) {
            guard let target = ownPatternDragTarget(sender), let dropDrums else { return false }
            dropDrums.dropPattern(session.sourcePattern, onto: target.pattern, copy: target.copy)
            return true
        }
        if let session = sender.draggingSource as? DrumsPadDragSession, session.isOwn(window) {
            guard let target = ownPadDragTarget(sender), let dropDrums else { return false }
            dropDrums.updatePadDrag(target: target.pad, copy: target.copy)
            dropDrums.endPadDrag()
            return true
        }
        guard let store = dropStore, let target = acceptedTarget(sender),
              let payload = dropPayload(sender) else { return false }
        // A `.oxdtrack` on a track tab: loaded into THAT track.
        if case .track(let track) = target {
            guard let url = droppedTrackURL(sender) else { return false }
            return dropDrums?.loadTrackFile(url, sourceTrack: -1, intoTrack: track) ?? false
        }
        // A MIDI file on the sequencer: it REPLACES that pattern. A promised
        // one (a Logic region) is read and dropped, nothing kept.
        if case .pattern(let pattern) = target {
            switch payload {
            case .midi(let url):
                return dropDrums?.importMidiFile(url, intoPattern: pattern) ?? false
            case .midiPromise(let promise):
                return receivePromisedFile(promise, keep: false) { [weak dropDrums] url in
                    dropDrums?.importMidiFile(url, intoPattern: pattern)
                }
            default:
                return false
            }
        }
        // A pad (or the waveform = the selected pad): ONE file clears any
        // round-robin layers and becomes that pad's sample (name = its stem),
        // the Drums document owns it. SEVERAL files at once rebuild the pad's
        // round-robin set.
        let targetPad: Int? = { if case .pad(let pad) = target { return pad }; return dropDrums?.selectedPad }()
        let load: (URL, Range<Int>?) -> Void = { [weak store, weak dropDrums] url, trim in
            if DrumsStore.isDocumentFile(url) {
                if let store { dropDrums?.loadDocumentFile(url, intoPad: targetPad, panel: store) }
                return
            }
            if DrumsStore.isGeistFile(url) {
                if let store { dropDrums?.requestGeistImport(url, panel: store) }
                return
            }
            switch target {
            case .pad(let pad):
                dropDrums?.loadFile(url, intoPad: pad)
            case .waveform:
                guard let targetPad, dropDrums?.loadFile(url, intoPad: targetPad) == true else { return }
                if let trim, let store {
                    let frames = store.preset.slot.sampleLengthSmpl
                    if frames > 0 {
                        let start = trim.lowerBound.clamped(to: 0...(frames - 1))
                        let end = trim.upperBound.clamped(to: (start + 1)...frames)
                        if start > 0 || end < frames {
                            store.preset.slot.sampleStartSmpl = start
                            store.preset.slot.sampleEndSmpl = end
                            store.hostedAdoptPreset?(store.preset)
                        }
                    }
                }
            case .track, .pattern:
                break // handled above
            }
        }
        switch payload {
        case let .file(url, trim):
            load(url, trim)
            return true
        case let .files(urls):
            guard let targetPad else { return false }
            dropDrums?.loadFiles(urls, intoPad: targetPad)
            return true
        // A promised file (Logic regions): the host writes it into a scratch
        // folder of ours once we name it. The document REFERENCES its
        // samples, so the file is kept: it moves into `$LIBRARY/User/Generated/Imported` (a
        // Logic bounce has no other home) and the pad references it there.
        case let .promise(promise):
            return receivePromisedFile(promise, keep: true) { load($0, nil) }
        case .midi, .midiPromise:
            return false // the sequencer's, handled above
        }
    }

    /// `keep` = the file moves into the library's Imported folder (a sample
    /// the document references); else `completion` reads it before the
    /// scratch folder goes.
    private func receivePromisedFile(_ promise: NSFilePromiseReceiver, keep: Bool,
                                     completion: @escaping (URL) -> Void) -> Bool {
        let scratch = FileManager.default.temporaryDirectory
            .appendingPathComponent("OxoDrumsDrop-\(UUID().uuidString)", isDirectory: true)
        guard (try? FileManager.default.createDirectory(at: scratch, withIntermediateDirectories: true)) != nil else {
            return false
        }
        promise.receivePromisedFiles(atDestination: scratch, options: [:], operationQueue: .main) { url, error in
            defer { try? FileManager.default.removeItem(at: scratch) }
            guard error == nil else { return }
            completion(keep ? Self.keepImportedFile(url) ?? url : url)
        }
        return true
    }

    /// `<library>/User/Generated/Imported/<yyyyMMdd-HHmmss> <name>` (a ` -2`
    /// suffix when taken), the engine's materialization rule; nil = could
    /// not be kept.
    private static func keepImportedFile(_ url: URL) -> URL? {
        guard let generated = OxoStorage.generatedURL else { return nil }
        let folder = generated.appendingPathComponent("Imported", isDirectory: true)
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.dateFormat = "yyyyMMdd-HHmmss"
        let stem = "\(formatter.string(from: Date())) \(url.deletingPathExtension().lastPathComponent)"
        let ext = url.pathExtension
        var destination = folder.appendingPathComponent(stem).appendingPathExtension(ext)
        var n = 2
        while FileManager.default.fileExists(atPath: destination.path) {
            destination = folder.appendingPathComponent("\(stem) -\(n)").appendingPathExtension(ext)
            n += 1
        }
        return (try? FileManager.default.moveItem(at: url, to: destination)) != nil ? destination : nil
    }

    override func mouseDown(with event: NSEvent) {
        super.mouseDown(with: event)
        claimKeyboardFocusIfIdle()
    }

    /// A key the plugin does not use goes UP the responder chain (the host's
    /// view), like a plain NSView's: NSHostingView's own keyDown / keyUp
    /// swallow it, so Logic lost Space, V... while its window had the focus.
    /// Our text fields edit through their field editor, never through here.
    override func keyDown(with event: NSEvent) {
        guard onKeyDown?(event) != true else { return }
        guard let nextResponder else { return super.keyDown(with: event) }
        nextResponder.keyDown(with: event)
    }

    override func keyUp(with event: NSEvent) {
        guard let nextResponder else { return super.keyUp(with: event) }
        nextResponder.keyUp(with: event)
    }

    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        if onKeyDown?(event) == true { return true }
        return super.performKeyEquivalent(with: event)
    }

    /// Clicking the plugin UI must put the keyboard on it, but only when
    /// nothing INSIDE already owns it: a focused SwiftUI text field (the rename
    /// prompt) must keep typing. Deferred so SwiftUI's own focus work — which
    /// runs off this same click — lands first.
    private func claimKeyboardFocusIfIdle() {
        DispatchQueue.main.async { [weak self] in
            guard let self, let window else { return }
            if let focused = window.firstResponder as? NSView,
               focused === self || focused.isDescendant(of: self) {
                return
            }
            window.makeFirstResponder(self)
        }
    }
}

final class OxoVst3EditorHolder {
    /// The shared Swift side of the instance (stores + engine wiring + poll).
    let bridge: DrumsEngineBridge
    var store: SampleStore { bridge.store }
    var drums: DrumsStore { bridge.drums }
    private let hooks: OxoVst3EngineHooks
    private(set) var hostingView: NSView!
    private var isInvalidated = false
    private var localKeyMonitor: Any?
    /// The panel of the user's last click in this editor (see
    /// `notePointerDown`); nil = the last click was outside it, the host has
    /// the keyboard back. Undo / redo need any zone, the Browser's keys
    /// (Up / Down, Return) the Browser.
    private enum FocusZone { case topBar, browser, sequencer, pads, sampler }
    private var focusZone: FocusZone?
    private var pluginOwnsKeyboard: Bool { focusZone != nil }

    init(hooks: OxoVst3EngineHooks) {
        self.hooks = hooks
        // The create entry point is documented main-thread; the stores rely
        // on it (Sample's coordinator model).
        bridge = DrumsEngineBridge(engine: OxoVst3DrumsEngine(hooks: hooks), isInstrument: false)
        let store = bridge.store

        // Zoom presets (the logo's click menu): width = design * factor,
        // height = the exact content fit at that width — same math as the
        // sequencer auto-grow, so a preset lands with no scrollbars. Clamped
        // to the screen so 200% on a laptop cannot ask for an off-screen rect.
        store.hostedRequestEditorZoom = { [weak self] width in
            guard let self, !isInvalidated else { return }
            var clampedWidth = CGFloat(width)
            if let screen = NSScreen.main?.visibleFrame.size {
                clampedWidth = min(clampedWidth, screen.width)
            }
            var height = DrumsRootView.contentHeight(forWidth: clampedWidth)
            if let screen = NSScreen.main?.visibleFrame.size {
                height = min(height, screen.height)
            }
            hooks.requestEditorResize?(hooks.engine, Double(clampedWidth), Double(height))
        }

        let keyRoutingView = OxoVst3HostingView(
            rootView: DrumsRootView(store: store, drums: bridge.drums))
        keyRoutingView.dropStore = store
        keyRoutingView.dropDrums = bridge.drums
        hostingView = keyRoutingView
        bridge.start()
        installEscapeKeyMonitor()
        keyRoutingView.onKeyDown = { [weak self] event in
            self?.handleEditorKeyDown(event) ?? false
        }
    }

    // MARK: Teardown

    // The raw engine pointer is only valid until removedFromParent: sever
    // every path so a late timer tick or closure cannot touch freed memory
    // (the oxo_steps session-switch SIGABRT rule).
    func invalidate() {
        guard !isInvalidated else { return }
        bridge.invalidate()
        isInvalidated = true
        if let localKeyMonitor {
            NSEvent.removeMonitor(localKeyMonitor)
            self.localKeyMonitor = nil
        }
    }

    // MARK: Escape / Return handling (VST3 host window)

    /// In many hosts Escape closes the editor window. Consume Escape first so it
    /// dismisses Oxo dialogs/dropdowns instead, and never propagates to the host.
    /// Return triggers the active (accent) button of a standard alert/confirm
    /// dialog: hosts do not route key equivalents into the plugin view, so the
    /// SwiftUI `.keyboardShortcut(.defaultAction)` never fires there.
    ///
    /// TWO ROUTES, because hosts differ (Live worked, Logic did not):
    /// - this app-local NSEvent monitor, which sees whatever AppKit dispatches;
    /// - the hosting view's own `keyDown`/`performKeyEquivalent` (see
    ///   OxoVst3HostingView), for hosts that route keys down the responder
    ///   chain of their own key window instead.
    /// Both funnel into handleEditorKeyDown, which is idempotent per event
    /// (whichever route arrives first consumes it).
    private func installEscapeKeyMonitor() {
        guard localKeyMonitor == nil else { return }
        localKeyMonitor = NSEvent.addLocalMonitorForEvents(
            matching: [.keyDown, .leftMouseDown, .rightMouseDown, .otherMouseDown]) { [weak self] event in
            guard let self else { return event }
            guard event.type == .keyDown else {
                notePointerDown(event)
                return event
            }
            reclaimStrayKeyboardFocus(event)
            return handleEditorKeyDown(event) ? nil : event
        }
    }

    /// LOGIC PRO: a text field removed while focused (the Save prompt closed
    /// by Return, then Return on "overwrite") leaves the editor WINDOW as
    /// first responder; the window drops what the hosting view would pass
    /// up to the host (Space, V... lost until the next click). Before AppKit
    /// dispatches the key, the hosting view takes it back — never from a
    /// real view of the window (our text fields, the host's own controls).
    private func reclaimStrayKeyboardFocus(_ event: NSEvent) {
        guard !isInvalidated, let hostingView, let window = hostingView.window, event.window === window else { return }
        let responder = window.firstResponder
        let stray = if let view = responder as? NSView { view.window !== window } else { responder == nil || responder === window }
        if stray { window.makeFirstResponder(hostingView) }
    }

    /// Every click in the app passes here: inside this editor's view = the
    /// plugin has the keyboard, in the panel under the click; anywhere else
    /// (the host, another plugin, a file panel) = the host has it back. A
    /// click in a dialog / dropdown over the canvas keeps the zone it was
    /// opened from (a confirm over the Sequencer must not take the Browser's
    /// arrows away).
    private func notePointerDown(_ event: NSEvent) {
        guard !isInvalidated, let hostingView, let window = hostingView.window, event.window === window else {
            focusZone = nil
            return
        }
        var point = hostingView.convert(event.locationInWindow, from: nil)
        let bounds = hostingView.bounds
        guard bounds.contains(point) else {
            focusZone = nil
            return
        }
        if focusZone != nil, store.dialog != nil || store.dropdown != nil || store.dropdownSubmenu != nil { return }
        if !hostingView.isFlipped { point.y = bounds.height - point.y }
        let scale = bounds.width / DrumsL.canvas.w
        let design = scale > 0 ? CGPoint(x: point.x / scale, y: point.y / scale) : point
        if DrumsL.browser.cgRect.contains(design) {
            focusZone = .browser
        } else if DrumsL.sceneBar.cgRect.contains(design) || DrumsL.sequencer.cgRect.contains(design) {
            focusZone = .sequencer
        } else if DrumsL.pads.cgRect.contains(design) {
            focusZone = .pads
        } else if DrumsL.samplerZone.cgRect.contains(design) {
            focusZone = .sampler
        } else {
            focusZone = .topBar
        }
    }

    /// KEYBOARD SHORTCUTS (Settings > Shortcuts, `DrumsShortcutStore`), while
    /// the last click was in the editor. A Settings row being recorded takes
    /// the key itself (Escape cancels). UNDO / REDO are ALWAYS consumed, even
    /// with nothing to undo — falling through, the host's undo can remove the
    /// plugin itself (Live: undo of the insert = every edit lost). The topmost
    /// dialog with its own history (audio editor, EQs) gets them, else the
    /// document's timeline (the top-bar chips). A focused text field of ours
    /// swallows a Command undo / redo (its undo would be the host window's
    /// undo manager) and keeps every other key for its typing.
    private func handleShortcut(_ event: NSEvent) -> Bool {
        guard pluginOwnsKeyboard, hostingView?.window?.isVisible == true else { return false }
        let recorder = DrumsShortcutRecorder.shared
        if recorder.recording != nil {
            if event.keyCode == 53 {
                recorder.recording = nil
            } else if let shortcut = DrumsShortcut(event: event) {
                recorder.capture(shortcut)
            }
            return true
        }
        let shortcuts = DrumsShortcutStore.shared
        guard let command = DrumsShortcut.candidates(for: event).lazy.compactMap({ shortcuts.command(for: $0) }).first
        else { return false }
        if editorTextFieldIsEditing {
            return (command == .undo || command == .redo) && event.modifierFlags.contains(.command)
        }
        guard !event.isARepeat || command.repeats else { return true }
        withoutAnimation {
            switch command {
            case .liveRecord:
                drums.toggleLiveRecord()
            case .toggleMixer:
                drums.toggleMixer()
            case .undo, .redo:
                let redo = command == .redo
                if store.isAudioEditorPresented {
                    redo ? store.audioEditor.redo() : store.audioEditor.undo()
                } else if let eq = drums.openMixerEq {
                    redo ? eq.redo() : eq.undo()
                } else if store.isEqPresented {
                    redo ? store.eqEditor.redo() : store.eqEditor.undo()
                } else {
                    redo ? store.redo() : store.undo()
                }
            }
        }
        return true
    }

    /// True when the key was used by the plugin UI and must not reach the host.
    fileprivate func handleEditorKeyDown(_ event: NSEvent) -> Bool {
        guard !isInvalidated, let editorWindow = hostingView?.window else { return false }
        if handleShortcut(event) { return true }
        // LOGIC PRO: it never makes the plugin window the key window — its own
        // window keeps the focus, so the keyDown carries a DIFFERENT window and
        // the old `event.window === editorWindow` guard dropped every key.
        // Fallback: accept the event when this editor is the front window, and
        // (below) consume it only if an in-plugin target actually used it, so
        // the host's own keys are never blanket-swallowed.
        let isEditorWindow = event.window === editorWindow
        if !isEditorWindow {
            guard editorWindow.isVisible,
                  NSApp.orderedWindows.first(where: { $0.isVisible }) === editorWindow
            else { return false }
        }
        // Command combos stay the host's (Save, Undo, ...) — except the Edit
        // shortcuts while a text field INSIDE this editor owns the keyboard:
        // VST3 hosts treat Cmd+V as their own (Live pastes into the
        // arrangement), so a text field never saw a paste.
        guard !event.modifierFlags.contains(.command) else {
            return forwardEditShortcutToFocusedTextView(event)
        }
        switch event.keyCode {
        // Return / keypad Enter: confirm the topmost standard dialog, else
        // "double-click" the Browser's selected file.
        case 36, 76:
            return confirmTopmostDialog() || openBrowserSelection()
        // Down / Up arrow: step the file selection in the LOAD SAMPLE and
        // PRESETS browsers. Consumed ONLY when one of those two browsers owns
        // the keyboard — every other arrow press stays the host's (transport,
        // arrangement navigation, ...).
        case 125, 126:
            return stepBrowserSelection(by: event.keyCode == 125 ? 1 : -1)
        // Tab in the Browser's search field: the FILES list takes the keys
        // on its first file. Anywhere else Tab stays the host's.
        case 48:
            guard store.browserSearchFocused, event.modifierFlags.intersection([.shift, .option, .control]).isEmpty
            else { return false }
            withoutAnimation { drums.browserFocusFirstFile(panel: store) }
            return true
        // Escape key on macOS. Always swallowed in OUR window to avoid
        // host-level "close plugin" handling when no in-plugin target remains.
        case 53:
            return dismissTopmostEscapeTarget() || isEditorWindow
        default:
            return false
        }
    }

    /// Cmd+V/C/X/A forwarded to the focused NSTextView (SwiftUI text fields
    /// edit through one) when it belongs to this editor. Anything else — or
    /// focus outside the plugin — stays the host's.
    private func forwardEditShortcutToFocusedTextView(_ event: NSEvent) -> Bool {
        guard event.modifierFlags.intersection([.command, .option, .control, .shift]) == .command,
              let window = hostingView?.window,
              let textView = window.firstResponder as? NSTextView,
              textView.isDescendant(of: hostingView) else { return false }
        switch event.charactersIgnoringModifiers {
        case "v": textView.paste(nil)
        case "c": textView.copy(nil)
        case "x": textView.cut(nil)
        case "a": textView.selectAll(nil)
        default: return false
        }
        return true
    }

    /// Prompts are left to their focused TextField (`.onSubmit` already
    /// confirms with the typed text, which the bridge cannot see).
    private func confirmTopmostDialog() -> Bool {
        if let request = store.dialog {
            guard request.kind != .prompt else { return false }
            let checked = store.dialogCheckboxChecked
            store.dialog = nil
            request.fireConfirm(text: "", checked: checked)
            return true
        }
        if store.isAudioEditorPresented, store.audioEditor.dialog != nil {
            store.audioEditor.confirmDialog()
            return true
        }
        return false
    }

    /// True when the key was used. Nothing must sit above the browser: a
    /// standard dialog, a dropdown or (for the load dialog) the waveform
    /// editor takes the arrows away — same priority order as Escape.
    private func stepBrowserSelection(by offset: Int) -> Bool {
        guard store.dialog == nil,
              store.dropdown == nil, store.dropdownSubmenu == nil else { return false }
        var handled = false
        if store.isLoadDialogPresented {
            guard !store.isWaveformDialogPresented else { return false }
            withoutAnimation { handled = store.stepLoadDialogSelection(by: offset) }
        } else if store.isPresetDialogPresented {
            withoutAnimation { handled = store.stepPresetDialogSelection(by: offset) }
        } else if browserOwnsKeyboard {
            // OXO DRUMS: the always-visible Browser, once a file is selected.
            withoutAnimation { handled = drums.browserStepSelection(by: offset, panel: store) }
        }
        return handled
    }

    /// Return with the Browser's file selected = a double-click on it. Never
    /// while a text field inside the editor is being edited (a rename, a
    /// preset name): Return is its.
    private func openBrowserSelection() -> Bool {
        guard store.dialog == nil, store.dropdown == nil, store.dropdownSubmenu == nil,
              !store.isLoadDialogPresented, !store.isPresetDialogPresented, browserOwnsKeyboard,
              !editorTextFieldIsEditing else { return false }
        var handled = false
        withoutAnimation { handled = drums.browserOpenSelection(panel: store) }
        return handled
    }

    /// The always-visible Browser has the keys when the user's last click was
    /// in it and nothing covers it: arrows pressed after a click in the
    /// Sequencer / Pads / Sampler / top bar (or in the host) never step files.
    private var browserOwnsKeyboard: Bool {
        focusZone == .browser && !store.isAudioEditorPresented && !store.isEqPresented
    }

    private var editorTextFieldIsEditing: Bool {
        guard let window = hostingView?.window, let textView = window.firstResponder as? NSTextView else { return false }
        return textView.isDescendant(of: hostingView)
    }

    @discardableResult
    private func dismissTopmostEscapeTarget() -> Bool {
        if store.dialog != nil {
            store.dialog = nil
            return true
        }
        if store.dropdown != nil || store.dropdownSubmenu != nil {
            store.dropdown = nil
            store.dropdownSubmenu = nil
            return true
        }
        // Audio editor: its Gain / Normalize dialog first, then the editor.
        if store.isAudioEditorPresented {
            if store.audioEditor.dialog != nil {
                store.audioEditor.cancelDialog()
            } else {
                store.audioEditor.close()
            }
            return true
        }
        if store.isEqPresented {
            store.closeEq()
            return true
        }
        if store.isVoiceTuningPresented {
            store.closeVoiceTuning()
            return true
        }
        if store.isWaveformDialogPresented {
            store.closeWaveformDialog()
            return true
        }
        if store.isLoadDialogPresented {
            store.closeLoadDialog()
            return true
        }
        if store.isPresetDialogPresented {
            store.closePresetDialog()
            return true
        }
        if store.isImportAllDestinationPresented {
            store.cancelImportAllDestination()
            return true
        }
        if store.isAboutPresented {
            store.isAboutPresented = false
            return true
        }
        if store.isTipsPresented {
            store.dismissTips(forever: false)
            return true
        }
        return false
    }
}

// MARK: - Associated-object holder keepalive

private var kHolderAssociationKey: UInt8 = 0

// MARK: - C entry points

@_cdecl("OxoVst3EditorViewCreate")
public func OxoVst3EditorViewCreate(
    _ hooksPointer: UnsafePointer<OxoVst3EngineHooks>,
    _ initialWidth: Double,
    _ initialHeight: Double
) -> UnsafeMutableRawPointer? {
    let holder = OxoVst3EditorHolder(hooks: hooksPointer.pointee)
    let view = holder.hostingView!
    view.frame = NSRect(x: 0, y: 0, width: initialWidth, height: initialHeight)
    // The NSView keeps the holder (store, timer, closures) alive.
    objc_setAssociatedObject(view, &kHolderAssociationKey, holder, .OBJC_ASSOCIATION_RETAIN)
    return Unmanaged.passRetained(view).toOpaque()
}

/// Pure layout math for the C++ view (default rect): the column height that
/// fits the whole plugin content at the given editor width. Uses the DEFAULT
/// width cap — the per-store user preference is not up yet at createView
/// time; the live auto-grow path reads the store's own cap instead.
@_cdecl("OxoVst3EditorFitContentHeight")
public func OxoVst3EditorFitContentHeight(_ width: Double, _ includesSteps: Int32) -> Double {
    _ = includesSteps
    return Double(DrumsRootView.contentHeight(forWidth: CGFloat(width)))
}

@_cdecl("OxoVst3EditorViewRelease")
public func OxoVst3EditorViewRelease(_ nsViewPtr: UnsafeMutableRawPointer?) {
    guard let nsViewPtr else { return }
    let view = Unmanaged<NSView>.fromOpaque(nsViewPtr).takeRetainedValue()
    if let holder = objc_getAssociatedObject(view, &kHolderAssociationKey) as? OxoVst3EditorHolder {
        holder.invalidate()
    }
    objc_setAssociatedObject(view, &kHolderAssociationKey, nil, .OBJC_ASSOCIATION_RETAIN)
    view.removeFromSuperview()
}

/// Headless MIDI-learn parity: the AU pushes the persisted table at AU init
/// so mapped CCs work in sessions whose editor never opens. Called from the
/// controller when the engine pointer arrives.
@_cdecl("OxoVst3PushPersistedMIDIMappings")
public func OxoVst3PushPersistedMIDIMappings(_ hooksPointer: UnsafePointer<OxoVst3EngineHooks>) {
    let hooks = hooksPointer.pointee
    let values = MIDIMappings.load().engineBuffer
    values.withUnsafeBufferPointer { buffer in
        guard let base = buffer.baseAddress else { return }
        hooks.applyMidiMappings?(hooks.engine, base, Int32(buffer.count))
    }
}


// MARK: - The C hook table as a DrumsEngineInterface

/// The VST3 engine seen through its hook table (`MakeEngineHooks`): every
/// method is one hook call, the two-call blob protocols are folded into
/// `Data` here. The raw engine pointer is only valid until the holder is
/// invalidated, which stops the bridge before it can call again.
final class OxoVst3DrumsEngine: DrumsEngineInterface {
    private let hooks: OxoVst3EngineHooks
    /// Two-call blob provider protocol (size then copy): the encode happens
    /// in size() and is cached here for the copy() that follows.
    private var providerBlobCache: Data?
    private var provider: DrumsBlobProvider?

    init(hooks: OxoVst3EngineHooks) { self.hooks = hooks }

    /// size() encodes into the engine's cache, copy() hands it out.
    private func blob(size: Int32, copy: ((UnsafeMutablePointer<UInt8>, Int32) -> Int32)) -> Data? {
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
        blob(size: size) { dst, capacity in hooks.copyDocumentBlob?(hooks.engine, dst, capacity) ?? 0 }
    }

    private func withBytes<R>(_ data: Data, _ body: (UnsafePointer<UInt8>, Int32) -> R) -> R? {
        data.withUnsafeBytes { (raw: UnsafeRawBufferPointer) -> R? in
            guard let base = raw.baseAddress else { return nil }
            return body(base.assumingMemoryBound(to: UInt8.self), Int32(data.count))
        }
    }

    // ---- kernel ----
    func slotPreviewNoteOn(slot: Int, note: Int) { hooks.slotPreviewNoteOn?(hooks.engine, Int32(slot), Int32(note)) }
    func slotPreviewNoteOff(slot: Int, note: Int) { hooks.slotPreviewNoteOff?(hooks.engine, Int32(slot), Int32(note)) }
    func auditionStart(slot: Int, start: Int, end: Int, gainDb: Int, followEditorLoop: Bool) {
        hooks.auditionStart?(hooks.engine, Int32(slot), Int32(start), Int32(end), Int32(gainDb), followEditorLoop ? 1 : 0)
    }
    func auditionStop() { hooks.auditionStop?(hooks.engine) }
    func previewSample(_ wav: Data) { _ = withBytes(wav) { hooks.previewSample?(hooks.engine, $0, $1) } }
    func setEditorMidiCaptureRange(start: Int, end: Int, loop: Bool) {
        hooks.setEditorMidiCaptureRange?(hooks.engine, Int32(start), Int32(end), loop ? 1 : 0)
    }
    func readAnalyzer(point: Int, into dest: UnsafeMutablePointer<Float>, count: Int) -> Int {
        Int(hooks.readAnalyzer?(hooks.engine, Int32(point), dest, Int32(count)) ?? 0)
    }
    func hostSampleRate() -> Double { hooks.hostSampleRate?(hooks.engine) ?? 44100 }
    func eqLfoOctaves() -> Float { hooks.eqLfoOctaves?(hooks.engine) ?? 0 }
    func setAuditionMonitorKnob(_ knob: Int) { hooks.setAuditionMonitorKnob?(hooks.engine, Int32(knob)) }
    func setBypassIndividualOutputs(_ bypass: Bool) { hooks.setBypassIndividualOutputs?(hooks.engine, bypass ? 1 : 0) }
    func resetPitchBend() { hooks.resetPitchBend?(hooks.engine) }
    func setInputCaptureConfig(mode: Int, gain: Int, monitor: Int) {
        hooks.setInputCaptureConfig?(hooks.engine, Int32(mode), Int32(gain), Int32(monitor))
    }
    var supportsChromeInput: Bool { hooks.chromeInputStatus != nil }
    func chromeInputStatus() -> Int { Int(hooks.chromeInputStatus?(hooks.engine) ?? 0) }
    func setChromeInputAllowed(_ allowed: Bool) { hooks.setChromeInputAllowed?(hooks.engine, allowed ? 1 : 0) }
    func chromeSourceTitle() -> String? {
        guard let copyTitle = hooks.chromeSourceTitle else { return nil }
        var buffer = [CChar](repeating: 0, count: 256)
        let written = buffer.withUnsafeMutableBufferPointer { pointer -> Int32 in
            guard let base = pointer.baseAddress else { return 0 }
            return copyTitle(hooks.engine, base, Int32(pointer.count))
        }
        guard written > 0 else { return nil }
        let title = String(decoding: buffer.prefix(Int(written)).map { UInt8(bitPattern: $0) }, as: UTF8.self)
            .trimmingCharacters(in: .whitespacesAndNewlines)
        return title.isEmpty ? nil : title
    }
    func setCaptureSyncQuantum(_ quarterBars: Int) { hooks.setCaptureSyncQuantum?(hooks.engine, Int32(quarterBars)) }
    func captureStart(slot: Int) { hooks.captureStart?(hooks.engine, Int32(slot)) }
    func captureStop(slot: Int) { hooks.captureStop?(hooks.engine, Int32(slot)) }
    func applyMidiMappings(_ values: [Int32]) {
        values.withUnsafeBufferPointer { buffer in
            guard let base = buffer.baseAddress else { return }
            hooks.applyMidiMappings?(hooks.engine, base, Int32(buffer.count))
        }
    }
    func applyVoiceTuning(_ values: [Int32]) {
        values.withUnsafeBufferPointer { buffer in
            guard let base = buffer.baseAddress else { return }
            hooks.applyVoiceTuning?(hooks.engine, base, Int32(buffer.count))
        }
    }
    func loadSlotSample(slot: Int, samples: [Float], sampleRate: Double, channels: Int, inPlace: Bool) {
        samples.withUnsafeBufferPointer { buffer in
            guard let base = buffer.baseAddress else { return }
            hooks.loadSlotSample?(hooks.engine, Int32(slot), base, Int32(buffer.count), sampleRate, Int32(channels),
                                  inPlace ? 1 : 0)
        }
    }
    func applyConfig(_ values: [Int32]) {
        values.withUnsafeBufferPointer { buffer in
            guard let base = buffer.baseAddress else { return }
            hooks.applyConfig?(hooks.engine, base, Int32(buffer.count))
        }
    }
    func padNoteOn(slot: Int, velocity: Int) { hooks.padNoteOn?(hooks.engine, Int32(slot), Int32(velocity)) }
    func padNoteOff(slot: Int) { hooks.padNoteOff?(hooks.engine, Int32(slot)) }
    func padStop(slot: Int) { hooks.padStop?(hooks.engine, Int32(slot)) }
    func setLiveStepRecord(_ on: Bool) { hooks.setLiveStepRecord?(hooks.engine, on ? 1 : 0) }
    func setPadPlayMode(_ mode: Int32) { hooks.setPadPlayMode?(hooks.engine, mode) }
    func setMidiInCaptureChannel(_ zeroBasedOrMinus1: Int32) { hooks.setMidiInCaptureChannel?(hooks.engine, zeroBasedOrMinus1) }
    func sendParameterEdit(slot: Int, element: Int, value: Int) {
        hooks.sendParameterEdit?(hooks.engine, Int32(slot), Int32(element), Int32(value))
    }
    func syncParameterValue(slot: Int, element: Int, value: Int) {
        hooks.syncParameterValue?(hooks.engine, Int32(slot), Int32(element), Int32(value))
    }

    // ---- kernel polls ----
    func slotActivityMask(word: Int) -> UInt64 { hooks.slotActivityMask?(hooks.engine, Int32(word)) ?? 0 }
    func controlModulation(slot: Int, targetCode: Int) -> Int {
        Int(hooks.controlModulation?(hooks.engine, Int32(slot), Int32(targetCode)) ?? 0)
    }
    func padControlModulation(slot: Int, targetCode: Int) -> Int {
        Int(hooks.padControlModulation?(hooks.engine, Int32(slot), Int32(targetCode)) ?? 0)
    }
    func inputMeterDb() -> Float { hooks.inputMeterDb?(hooks.engine) ?? -120 }
    func captureSyncState() -> Int { Int(hooks.captureSyncState?(hooks.engine) ?? 0) }
    func captureSyncPhase() -> Float { hooks.captureSyncPhase?(hooks.engine) ?? 0 }
    func captureBarPhase() -> Float { hooks.captureBarPhase?(hooks.engine) ?? -1 }
    func voicePlayheadPosition(voice: Int) -> Float { hooks.voicePlayheadPosition?(hooks.engine, Int32(voice)) ?? -1 }
    func auditionPlayheadPosition() -> Float { hooks.auditionPlayheadPosition?(hooks.engine) ?? -1 }
    func popMidiCCChangeEvent() -> Int32 { hooks.popMidiCCChangeEvent?(hooks.engine) ?? -1 }
    func lastCCSeen() -> Int32 { hooks.lastCCSeen?(hooks.engine) ?? 0 }
    func dequeueFinishedCaptureSlotIndex() -> Int32 { hooks.dequeueFinishedCaptureSlotIndex?(hooks.engine) ?? -1 }
    func finishedCaptureFrameCount() -> Int32 { hooks.finishedCaptureFrameCount?(hooks.engine) ?? 0 }
    func finishedCaptureChannelCount() -> Int32 { hooks.finishedCaptureChannelCount?(hooks.engine) ?? 1 }
    func finishedCaptureSampleRate() -> Double { hooks.finishedCaptureSampleRate?(hooks.engine) ?? 44100 }
    func copyFinishedCaptureFrames(into dest: UnsafeMutablePointer<Float>, capacity: Int) -> Int32 {
        hooks.copyFinishedCaptureFrames?(hooks.engine, dest, Int32(capacity)) ?? 0
    }
    func releaseFinishedCapture() { hooks.releaseFinishedCapture?(hooks.engine) }
    func captureMaxFrames() -> Int32 { hooks.captureMaxFrames?(hooks.engine) ?? Int32.max }
    func playheadStep(engine: Int) -> Int32 { hooks.playheadStep?(hooks.engine, Int32(engine)) ?? Int32.min }
    func launchProgress(engine: Int) -> Double { hooks.launchProgress?(hooks.engine, Int32(engine)) ?? -1 }
    func isResyncArmed() -> Bool { (hooks.isResyncArmed?(hooks.engine) ?? 0) != 0 }
    func measureProgress() -> Double { hooks.measureProgress?(hooks.engine) ?? 0 }

    // ---- document ----
    func pushPresetBlob(_ simplePresetJSON: Data) { _ = withBytes(simplePresetJSON) { hooks.pushPresetBlob?(hooks.engine, $0, $1) } }
    func presetBlob() -> Data? {
        blob(size: hooks.presetBlobSize?(hooks.engine) ?? 0) { dst, capacity in
            hooks.copyPresetBlob?(hooks.engine, dst, capacity) ?? 0
        }
    }
    func sessionThemeId() -> String? {
        guard let data = blob(size: hooks.sessionThemeIdSize?(hooks.engine) ?? 0, copy: { dst, capacity in
            hooks.copySessionThemeId?(hooks.engine, dst, capacity) ?? 0
        }), let id = String(data: data, encoding: .utf8), !id.isEmpty else { return nil }
        return id
    }
    func setSessionThemeId(_ id: String?) {
        Self.withOptionalCString(id) { hooks.setSessionThemeId?(hooks.engine, $0) }
    }
    func restoredBlobGeneration() -> UInt64 { hooks.restoredBlobGeneration?(hooks.engine) ?? 0 }
    func documentRevision() -> UInt64 { hooks.documentRevision?(hooks.engine) ?? 0 }
    func loadDocument(_ data: Data, presetFolder: String?) -> Int32 {
        withBytes(data) { bytes, count in
            Self.withOptionalCString(presetFolder) { hooks.loadDocument?(hooks.engine, bytes, count, $0) ?? 3 }
        } ?? 2
    }
    func setSampleDataFolder(_ path: String) { hooks.setSampleDataFolder?(hooks.engine, path) }
    func repickSampleFactoryFolder() { _ = hooks.repickSampleFactoryFolder?(hooks.engine) }
    func importGeistFile(path: String) -> Data? {
        guard let importGeist = hooks.importGeistFile else { return nil }
        return documentBlob(size: path.withCString { importGeist(hooks.engine, $0) })
    }
    func documentBlob(presetFolder: String?, consolidate: Bool) -> Data? {
        documentBlob(size: Self.withOptionalCString(presetFolder) {
            hooks.documentBlobSize?(hooks.engine, $0, consolidate ? 1 : 0) ?? 0
        })
    }
    func exportPreset(_ data: Data?, sourceFolder: String?, exportFolder: String, name: String) -> Data? {
        guard let export = hooks.exportPresetSize else { return nil }
        let size: Int32 = Self.withOptionalCString(sourceFolder) { source in
            guard let data else { return export(hooks.engine, nil, 0, source, exportFolder, name) }
            return withBytes(data) { export(hooks.engine, $0, $1, source, exportFolder, name) } ?? 0
        }
        return documentBlob(size: size)
    }
    /// A NULL C string for nil (the hooks take `_Nullable` folders).
    private static func withOptionalCString<R>(_ string: String?, _ body: (UnsafePointer<CChar>?) -> R) -> R {
        guard let string else { return body(nil) }
        return string.withCString { body($0) }
    }
    func documentSummary() -> Data? {
        blob(size: hooks.documentSummarySize?(hooks.engine) ?? 0) { dst, capacity in
            hooks.copyDocumentSummary?(hooks.engine, dst, capacity) ?? 0
        }
    }
    func selectedSlot() -> Int { Int(hooks.selectedSlot?(hooks.engine) ?? -1) }
    func setSelectedPad(engine: Int, pad: Int) { hooks.setSelectedPad?(hooks.engine, Int32(engine), Int32(pad)) }
    func setSequencerView(zoom: Double, center: Double) { hooks.setSequencerView?(hooks.engine, zoom, center) }
    func clearPad(slot: Int) { hooks.clearPad?(hooks.engine, Int32(slot)) }
    func loadPadSampleFile(slot: Int, path: String, append: Bool) -> Bool {
        (hooks.loadPadSampleFile?(hooks.engine, Int32(slot), path, append ? 1 : 0) ?? 0) != 0
    }
    func loadPadSample(slot: Int, wav: Data, name: String) {
        _ = withBytes(wav) { hooks.loadPadSample?(hooks.engine, Int32(slot), $0, $1, name) }
    }
    func addPadSampleLayer(slot: Int, wav: Data, name: String) {
        _ = withBytes(wav) { hooks.addPadSampleLayer?(hooks.engine, Int32(slot), $0, $1, name) }
    }
    func removePadSampleLayer(slot: Int, layer: Int) { hooks.removePadSampleLayer?(hooks.engine, Int32(slot), Int32(layer)) }
    func clearPadSampleLayers(slot: Int) { hooks.clearPadSampleLayers?(hooks.engine, Int32(slot)) }
    func setPadVisibleLayer(slot: Int, layer: Int) { hooks.setPadVisibleLayer?(hooks.engine, Int32(slot), Int32(layer)) }
    func swapPads(_ a: Int, _ b: Int) { hooks.swapPads?(hooks.engine, Int32(a), Int32(b)) }
    func copyPad(from: Int, to: Int) { hooks.copyPad?(hooks.engine, Int32(from), Int32(to)) }
    func initializeDocument() { hooks.initializeDocument?(hooks.engine) }
    func documentIsDefault() -> Bool { (hooks.documentIsDefault?(hooks.engine) ?? 1) != 0 }
    func setPadChokeGroup(slot: Int, group: Int) { hooks.setPadChokeGroup?(hooks.engine, Int32(slot), Int32(group)) }
    func renamePad(slot: Int, name: String) { hooks.renamePad?(hooks.engine, Int32(slot), name) }
    func renameEngine(engine: Int, name: String) { hooks.renameEngine?(hooks.engine, Int32(engine), name) }
    func renameKit(engine: Int, name: String) { hooks.renameKit?(hooks.engine, Int32(engine), name) }
    func renameScene(scene: Int, name: String) { hooks.renameScene?(hooks.engine, Int32(scene), name) }
    func initializeEngine(engine: Int, scope: DrumsEngineInitScope) {
        hooks.initializeEngine?(hooks.engine, Int32(engine), Int32(scope.rawValue))
    }
    func engineDocument(engine: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data? {
        documentBlob(size: Self.withOptionalCString(presetFolder) { folder in
            Self.withOptionalCString(name) { name in
                hooks.engineDocumentSize?(hooks.engine, Int32(engine), folder, consolidate ? 1 : 0, name) ?? 0
            }
        })
    }
    func loadTrack(_ data: Data, presetFolder: String?, sourceTrack: Int, targetTrack: Int) -> Int32 {
        withBytes(data) { bytes, count in
            Self.withOptionalCString(presetFolder) {
                hooks.loadTrack?(hooks.engine, bytes, count, $0, Int32(sourceTrack), Int32(targetTrack)) ?? 3
            }
        } ?? 2
    }
    func trackList(_ data: Data) -> Data? {
        documentBlob(size: withBytes(data) { hooks.trackListSize?(hooks.engine, $0, $1) ?? 0 } ?? 0)
    }
    func padDocument(slot: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data? {
        documentBlob(size: Self.withOptionalCString(presetFolder) { folder in
            Self.withOptionalCString(name) { name in
                hooks.padDocumentSize?(hooks.engine, Int32(slot), folder, consolidate ? 1 : 0, name) ?? 0
            }
        })
    }
    func kitDocument(engine: Int, presetFolder: String?, consolidate: Bool, name: String?) -> Data? {
        documentBlob(size: Self.withOptionalCString(presetFolder) { folder in
            Self.withOptionalCString(name) { name in
                hooks.kitDocumentSize?(hooks.engine, Int32(engine), folder, consolidate ? 1 : 0, name) ?? 0
            }
        })
    }
    func patternDocument(engine: Int) -> Data? {
        documentBlob(size: hooks.patternDocumentSize?(hooks.engine, Int32(engine)) ?? 0)
    }
    func sequencerClipboard(engine: Int, kind: DrumsSequencerClipboard, pattern: Int, pad: Int) -> Data? {
        documentBlob(size: hooks.sequencerClipboardSize?(hooks.engine, Int32(engine), Int32(kind.rawValue),
                                                         Int32(pattern), Int32(pad)) ?? 0)
    }
    func pasteSequencerClipboard(_ data: Data, engine: Int, kind: DrumsSequencerClipboard, pattern: Int, pad: Int) -> Int32 {
        withBytes(data) { bytes, count in
            hooks.pasteSequencerClipboard?(hooks.engine, Int32(engine), Int32(kind.rawValue), Int32(pattern), Int32(pad),
                                           bytes, count) ?? 3
        } ?? 2
    }
    func patternEdit(engine: Int, command: Int, _ a: Int32, _ b: Int32, _ c: Int32, _ d: Int32, _ e: Int32) -> Int32 {
        hooks.patternEdit?(hooks.engine, Int32(engine), Int32(command), a, b, c, d, e) ?? 0
    }
    func resolvePendingLaunches() -> Bool { (hooks.resolvePendingLaunches?(hooks.engine) ?? 0) != 0 }
    func drainRecordedHits() -> Bool { (hooks.drainRecordedHits?(hooks.engine) ?? 0) == 1 }
    func historyUndoDepth() -> Int { Int(hooks.historyUndoDepth?(hooks.engine) ?? 0) }
    func historyPushCount() -> Int { Int(hooks.historyPushCount?(hooks.engine) ?? 0) }
    func historyCanRedo() -> Bool { (hooks.historyCanRedo?(hooks.engine) ?? 0) != 0 }
    func historyUndo() -> Bool { (hooks.historyUndo?(hooks.engine) ?? 0) != 0 }
    func historyRedo() -> Bool { (hooks.historyRedo?(hooks.engine) ?? 0) != 0 }

    /// The engine pulls the panel's blob lazily at getState time through two
    /// C callbacks; `self` rides along as the context.
    func setBlobProvider(_ provider: DrumsBlobProvider?) {
        self.provider = provider
        guard provider != nil else {
            hooks.setBlobProvider?(hooks.engine, nil, nil, nil)
            return
        }
        let context = Unmanaged.passUnretained(self).toOpaque()
        hooks.setBlobProvider?(hooks.engine, context, { context in
            guard let context else { return 0 }
            let engine = Unmanaged<OxoVst3DrumsEngine>.fromOpaque(context).takeUnretainedValue()
            engine.providerBlobCache = engine.provider?()
            return Int32(engine.providerBlobCache?.count ?? 0)
        }, { context, dst, capacity in
            guard let context else { return 0 }
            let engine = Unmanaged<OxoVst3DrumsEngine>.fromOpaque(context).takeUnretainedValue()
            guard let blob = engine.providerBlobCache, !blob.isEmpty else { return 0 }
            let count = min(blob.count, Int(capacity))
            blob.withUnsafeBytes { (raw: UnsafeRawBufferPointer) in
                guard let base = raw.baseAddress else { return }
                dst.update(from: base.assumingMemoryBound(to: UInt8.self), count: count)
            }
            engine.providerBlobCache = nil
            return Int32(count)
        })
    }
}
