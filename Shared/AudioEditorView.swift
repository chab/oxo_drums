//
//  AudioEditorView.swift
//  Audio editor — the full-size destructive editor (top bar of actions,
//  time ruler, level ruler, waveform with cursor + selection).
//
//  Plugin-independent: the host creates an `AudioEditorModel`, feeds it a
//  buffer (`load`), its live playheads (`playheads`) and a theme, and listens
//  to `onAudioChanged` / `onClose`. Nothing here knows about the plugin's
//  store, layout table or theme enum. Depends on AudioEditorCore.swift and
//  WaveformSamplesView.swift only.
//
//  Coordinates: the view is laid out in the host's design space (the host
//  scales it); every gesture callback reports design points of the area it
//  belongs to, the model converts to frames with the area's width.
//

import SwiftUI
#if canImport(UIKit)
import UIKit
#else
import AppKit
import UniformTypeIdentifiers
#endif

/// What the drag handle carries, built by the host on pick-up: the WAV
/// bytes, the file name a target should see, and where real-file-only
/// targets get it written (nil = promise only).
struct AudioEditorDragExport {
    var fileName: String
    var data: Data
    var persistentFolder: URL?
}

/// Design metrics the host passes so the editor's top bar matches its own.
struct AudioEditorLayout {
    var topBarHeight: CGFloat = 50
    var buttonHeight: CGFloat = 28
    /// Spectral mode's bar, under the top bar.
    var spectralBarHeight: CGFloat = 40
    /// Cancel / OK in the dialogs share this width.
    var dialogButtonWidth: CGFloat = 72
    var buttonGap: CGFloat = 7
    /// The top bar's own gap (crowded: tighter than the dialogs').
    var topBarGap: CGFloat = 5
    var buttonFontSize: CGFloat = 11
    var buttonPadding: CGFloat = 10
    var sideMargin: CGFloat = 10
    var timeRulerHeight: CGFloat = 20
    var levelRulerWidth: CGFloat = 24
}

// MARK: - Model

@Observable
final class AudioEditorModel {
    private(set) var buffer = AudioEditorBuffer()
    /// One deinterleaved lane per channel, for drawing.
    private(set) var lanes: [[Float]] = []
    /// Bumped on every buffer change (Spectral mode's sessions follow it).
    private(set) var generation = 0
    /// The red line: always present, in frames (0...frameCount).
    private(set) var cursorFrame = 0
    /// Highlighted frames; nil = act on the whole buffer.
    private(set) var selection: Range<Int>? {
        didSet { if let s = selection { lastSelection = s } }
    }
    /// The most recent non-nil selection: the view fades it out instead of
    /// dropping it, so a cancelled press (late second finger) barely flashes.
    private(set) var lastSelection: Range<Int>?
    /// Host-driven, purely visual.
    var playheads: [AudioEditorPlayhead] = []

    // Viewport: zoom 1 = whole buffer across the wave area.
    private(set) var zoom: CGFloat = 1
    private(set) var centerFrame: CGFloat = 0

    enum Dialog { case gain, normalize, mono, timeStretch }
    var dialog: Dialog?
    /// Convert to Mono: the last choice applied (`settingsDefaults`).
    var monoSource: AudioEditorMonoSource = .mix
    var gainDb = 0
    var normalizeDb = AudioEditorModel.normalizeDefaultDb
    /// TS algorithm: Clean = WSOLA + Hermite pitch, S950 = the Akai cyclic
    /// splice (CYCLE / Auto apply to it only). Session state.
    enum StretchMode { case clean, s950 }
    var stretchMode: StretchMode = .clean
    var stretchTimePercent = 100
    var stretchCycle = AudioEditorOps.stretchCycleDefault
    var stretchSemitones = 0
    var stretchCents = 0

    /// Ruler + readout unit; a click on the time ruler toggles it.
    var timeUnit: AudioEditorTimeUnit = .seconds

    /// MIDI capture toggle (top bar, left): while ON the host plays
    /// `activeRange` from its MIDI input instead of its instrument. The host
    /// seeds it (a user preference) and hears every flip.
    var midiCaptureEnabled = false
    @ObservationIgnored var onMidiCaptureChanged: ((Bool) -> Void)?

    func toggleMidiCapture() {
        midiCaptureEnabled.toggle()
        onMidiCaptureChanged?(midiCaptureEnabled)
    }

    /// Loop toggle next to it: the played range repeats while the key is
    /// held, and Play runs forever; same host contract.
    var loopEnabled = false
    @ObservationIgnored var onLoopChanged: ((Bool) -> Void)?

    func toggleLoop() {
        loopEnabled.toggle()
        onLoopChanged?(loopEnabled)
    }

    /// Play (top bar, far left): the host previews `activeRange` raw, to its
    /// end or forever with Loop ON. Host-driven: the host sets it, and clears
    /// it when the preview ran out.
    var previewPlaying = false
    @ObservationIgnored var onPreviewChanged: ((Bool) -> Void)?

    func togglePreview() {
        onPreviewChanged?(!previewPlaying)
    }

    /// Editor → host: the buffer after every edit (incl. undo / redo), with
    /// how the frames moved (`.none` when the length did not change or the
    /// mapping is unknown — undo / redo).
    @ObservationIgnored var onAudioChanged: ((AudioEditorBuffer, AudioEditorLengthChange) -> Void)?
    /// Editor → host: the Close button.
    @ObservationIgnored var onClose: (() -> Void)?
    /// Editor → host: the drag handle was picked up — encode `activeRange`
    /// for the drag (Finder, a DAW's arrangement); nil = nothing to drag.
    /// Nothing touches the disk here: the drag session writes on demand.
    /// Desktop only.
    @ObservationIgnored var onDragExport: ((Range<Int>) -> AudioEditorDragExport?)?

    /// Editor → host: the audio to HEAR while a spectral stroke paints (no
    /// edit yet: the release's `onAudioChanged` follows); nil = the stroke
    /// was cancelled, back to the editor's buffer.
    @ObservationIgnored var onSpectralPreview: ((AudioEditorBuffer?) -> Void)?

    /// Spectral mode: the wave area shows the spectrum of the audio the mode
    /// started from, the brushes paint a gain mask over it, heard while
    /// painting and rendered into the audio at the release (one undo step).
    private(set) var spectralEnabled = false
    /// The session: nil / out of step with the buffer = a new one starts
    /// from the current audio (`syncSpectral`). In the undo snapshots.
    private(set) var spectral: AudioEditorSpectral.State?
    /// Bumped on every mask change (the spectrogram's redraw key).
    private(set) var spectralRevision = 0
    /// The session original's spectrogram (built off the main thread).
    private(set) var spectralAnalysis: AudioEditorSpectral.Analysis?
    @ObservationIgnored private var spectralAnalyzing = false
    @ObservationIgnored private var spectralStroke: AudioEditorSpectral.Stroke?
    /// While a stroke paints: the audio through its mask so far (heard, not
    /// the buffer), when it was last rendered, how long between two renders
    /// (longer when they cost more).
    @ObservationIgnored private var spectralPreview: AudioEditorBuffer?
    @ObservationIgnored private var spectralPreviewTime: TimeInterval = 0
    @ObservationIgnored private var spectralPreviewInterval: TimeInterval = 0.04
    @ObservationIgnored private var spectralPreviewScheduled = false
    /// The brush outline's centre on the wave area (nil = pointer away).
    var spectralBrushPoint: CGPoint?
    /// Brush, size (diameter, points), intensity: the size and intensity
    /// shared by both brushes, remembered in the host's `settingsDefaults`
    /// (none = session only).
    var spectralBrush: AudioEditorSpectral.Brush = .attenuate {
        didSet { settingsDefaults?.set(spectralBrush.rawValue, forKey: "audio_editor_spectral_brush") }
    }
    var spectralBrushSize = AudioEditorModel.spectralDefaultSize {
        didSet { settingsDefaults?.set(spectralBrushSize, forKey: "audio_editor_spectral_size") }
    }
    var spectralIntensity = AudioEditorModel.spectralDefaultIntensity {
        didSet { settingsDefaults?.set(spectralIntensity, forKey: "audio_editor_spectral_intensity") }
    }
    static let spectralSizeRange = 4...400
    static let spectralIntensityRange = 0...100
    static let spectralDefaultSize = 40
    static let spectralDefaultIntensity = 50

    /// Where the editor's settings live (the host's own defaults: a plugin
    /// must not write into its host app's); set = they are read back.
    @ObservationIgnored var settingsDefaults: UserDefaults? {
        didSet {
            guard let d = settingsDefaults else { return }
            func int(_ key: String, _ range: ClosedRange<Int>) -> Int? {
                (d.object(forKey: key) as? Int).map { min(max($0, range.lowerBound), range.upperBound) }
            }
            if let brush = d.string(forKey: "audio_editor_spectral_brush").flatMap(AudioEditorSpectral.Brush.init) {
                spectralBrush = brush
            }
            if let v = int("audio_editor_spectral_size", Self.spectralSizeRange) { spectralBrushSize = v }
            if let v = int("audio_editor_spectral_intensity", Self.spectralIntensityRange) { spectralIntensity = v }
            if let source = d.string(forKey: "audio_editor_mono_source").flatMap(AudioEditorMonoSource.init) {
                monoSource = source
            }
        }
    }

    /// `buffer == nil` = a selection-only step (the audio did not change).
    /// `spectral`: the spectral session that buffer came from (audio steps
    /// only; nil = none in step with it).
    private struct Snapshot {
        var buffer: AudioEditorBuffer?
        var cursor: Int
        var selection: Range<Int>?
        var spectral: AudioEditorSpectral.State?
    }
    private var undoStack: [Snapshot] = []
    private var redoStack: [Snapshot] = []
    private static let undoDepthLimit = 24
    private static let undoByteLimit = 256 << 20

    /// One clipboard per process: copy in one instance, paste in another.
    private static var clipboard: AudioEditorBuffer?

    private enum PointerMode {
        case cursor(anchor: Int)
        case edge(fixed: Int)
    }
    @ObservationIgnored private var pointerMode: PointerMode? {
        didSet {
            var resizing = false
            if case .edge = pointerMode { resizing = true }
            if resizing != resizingEdge { resizingEdge = resizing }
        }
    }
    /// True while a selection edge is being dragged (the view shows a resize
    /// chip on the moving edge, which is `cursorFrame`).
    private(set) var resizingEdge = false
    /// Cursor / selection as they were before the current press, restored
    /// when the press is cancelled (touch: a second finger = pinch / scroll).
    @ObservationIgnored private var pressSnapshot: (cursor: Int, selection: Range<Int>?)?
    @ObservationIgnored private var rulerDrag: (anchorFrame: CGFloat, startZoom: CGFloat, start: CGPoint, moved: Bool)?
    @ObservationIgnored private var magnifyStartZoom: CGFloat?

    static let gainRange = -12...12
    static let normalizeRange = -12...0
    /// Headroom for the filter's resonance / GAIN drive downstream.
    static let normalizeDefaultDb = -3
    /// Points around a selection edge that grab the edge instead of starting
    /// a new selection.
    static let edgeGrabWidth: CGFloat = 15
    static let minVisibleFrames: CGFloat = 16
    static let dragZoomPointsPerDouble: CGFloat = 64
    static let wheelZoomPointsPerDouble: CGFloat = 240

    // MARK: Host API

    /// New material from the host: history is dropped, the viewport shows
    /// everything, the cursor / selection land where the host asks (clamped).
    func load(_ newBuffer: AudioEditorBuffer, selection: Range<Int>? = nil, cursor: Int = 0) {
        setBuffer(newBuffer)
        undoStack.removeAll()
        redoStack.removeAll()
        lastSelection = nil
        self.selection = selection.flatMap { buffer.clampedRange($0) }
        cursorFrame = buffer.clampedFrame(cursor)
        zoom = 1
        centerFrame = CGFloat(buffer.frameCount) / 2
        dialog = nil
        pointerMode = nil
        spectral = nil
        spectralStroke = nil
        spectralPreview = nil
        spectralAnalysis = nil
        spectralRevision += 1
        syncSpectral()
    }

    func close() {
        dialog = nil
        onClose?()
    }

    // MARK: State

    var hasSelection: Bool { selection != nil }
    /// Cut never empties the buffer (the host has no use for a 0-frame sample).
    var canCut: Bool { selection.map { $0.count < buffer.frameCount } ?? false }
    var canPaste: Bool { Self.clipboard.map { !$0.isEmpty } ?? false }
    var canUndo: Bool { !undoStack.isEmpty }
    var canRedo: Bool { !redoStack.isEmpty }
    var isStereo: Bool { buffer.channels > 1 }
    /// What the actions act on: the selection, else everything.
    var activeRange: Range<Int>? { selection ?? (buffer.isEmpty ? nil : 0..<buffer.frameCount) }

    // MARK: Actions

    func cut() {
        guard canCut, let range = selection else { return }
        Self.clipboard = AudioEditorOps.slice(buffer, range)
        commit(AudioEditorOps.removing(buffer, range), cursor: range.lowerBound, selection: nil, change: .removed(range))
    }

    func copy() {
        guard let range = selection else { return }
        Self.clipboard = AudioEditorOps.slice(buffer, range)
    }

    func paste() {
        guard let clip = Self.clipboard, !clip.isEmpty else { return }
        var base = buffer
        var at = cursorFrame
        var change = AudioEditorLengthChange.inserted(at: at, count: clip.frameCount)
        if let range = selection {
            base = AudioEditorOps.removing(base, range)
            at = range.lowerBound
            change = .replaced(range, withCount: clip.frameCount)
        }
        at = base.clampedFrame(at)
        commit(AudioEditorOps.inserting(base, clip, at: at), cursor: at + clip.frameCount, selection: nil, change: change)
    }

    func trim() {
        guard let range = selection else { return }
        commit(AudioEditorOps.trimmed(buffer, to: range), cursor: 0, selection: nil, change: .kept(range))
    }

    func silence() {
        guard let range = selection else { return }
        commit(AudioEditorOps.silenced(buffer, range), cursor: cursorFrame, selection: selection)
    }

    /// Reverse acts on the selection, else the whole buffer (like Gain).
    func reverse() {
        guard let range = activeRange else { return }
        commit(AudioEditorOps.reversed(buffer, range), cursor: cursorFrame, selection: selection)
    }

    func fadeIn() {
        guard let range = selection else { return }
        commit(AudioEditorOps.fadeIn(buffer, range), cursor: cursorFrame, selection: selection)
    }

    func fadeOut() {
        guard let range = selection else { return }
        commit(AudioEditorOps.fadeOut(buffer, range), cursor: cursorFrame, selection: selection)
    }

    func dragExport() -> AudioEditorDragExport? {
        guard let range = activeRange else { return nil }
        return onDragExport?(range)
    }

    func openGainDialog() {
        guard activeRange != nil else { return }
        gainDb = 0
        dialog = .gain
    }

    func openNormalizeDialog() {
        guard activeRange != nil else { return }
        normalizeDb = Self.normalizeDefaultDb
        dialog = .normalize
    }

    /// Convert to Mono: opens on the last choice applied.
    func openMonoDialog() {
        guard isStereo else { return }
        dialog = .mono
    }

    func openStretchDialog() {
        guard activeRange != nil else { return }
        stretchTimePercent = 100
        stretchSemitones = 0
        stretchCents = 0
        dialog = .timeStretch
    }

    /// AUTO-D: pitch-synchronous cycle for the material under the action.
    func autoStretchCycle() {
        guard let range = activeRange else { return }
        stretchCycle = AudioEditorOps.autoCycle(buffer, range)
    }

    func confirmDialog() {
        guard let dialog, let range = activeRange else { self.dialog = nil; return }
        switch dialog {
        case .gain:
            commit(AudioEditorOps.gain(buffer, range, db: Double(gainDb)), cursor: cursorFrame, selection: selection)
        case .normalize:
            commit(AudioEditorOps.normalized(buffer, range, maxDb: Double(normalizeDb)),
                   cursor: cursorFrame, selection: selection)
        case .mono:
            settingsDefaults?.set(monoSource.rawValue, forKey: "audio_editor_mono_source")
            commit(AudioEditorOps.mono(buffer, monoSource), cursor: cursorFrame, selection: selection)
        case .timeStretch:
            let next: AudioEditorBuffer
            switch stretchMode {
            case .clean:
                next = AudioEditorOps.cleanStretched(buffer, range, timePercent: stretchTimePercent,
                                                     semitones: stretchSemitones, cents: stretchCents)
            case .s950:
                next = AudioEditorOps.timeStretched(buffer, range, timePercent: stretchTimePercent,
                                                    cycle: stretchCycle, semitones: stretchSemitones, cents: stretchCents)
            }
            let outCount = next.frameCount - (buffer.frameCount - range.count)
            let stretched = range.lowerBound..<(range.lowerBound + outCount)
            commit(next, cursor: stretched.upperBound, selection: selection == nil ? nil : stretched,
                   change: .replaced(range, withCount: outCount))
        }
        self.dialog = nil
    }

    func cancelDialog() { dialog = nil }

    /// Double-click on the wave: whole buffer selected AND shown.
    func selectAll() {
        guard !buffer.isEmpty else { return }
        recordSelectionStep(from: (cursorFrame, selection), to: (buffer.frameCount, 0..<buffer.frameCount))
        selection = 0..<buffer.frameCount
        cursorFrame = buffer.frameCount
        zoom = 1
        centerFrame = CGFloat(buffer.frameCount) / 2
    }

    func toggleTimeUnit() {
        timeUnit = timeUnit == .seconds ? .samples : .seconds
    }

    func undo() {
        guard let snapshot = undoStack.popLast() else { return }
        redoStack.append(currentSnapshot(withBuffer: snapshot.buffer != nil))
        restore(snapshot)
    }

    func redo() {
        guard let snapshot = redoStack.popLast() else { return }
        undoStack.append(currentSnapshot(withBuffer: snapshot.buffer != nil))
        restore(snapshot)
    }

    private func currentSnapshot(withBuffer: Bool) -> Snapshot {
        Snapshot(buffer: withBuffer ? buffer : nil, cursor: cursorFrame, selection: selection,
                 spectral: spectral.flatMap { $0.generation == generation ? $0 : nil })
    }

    /// `spectral`: the session state `next` was rendered from (a spectral
    /// edit); else a session in progress restarts from `next`.
    private func commit(_ next: AudioEditorBuffer, cursor: Int, selection: Range<Int>?,
                        change: AudioEditorLengthChange = .none, spectral nextSpectral: AudioEditorSpectral.State? = nil) {
        push(currentSnapshot(withBuffer: true))
        apply(next, cursor: cursor, selection: selection, change: change)
        if var state = nextSpectral {
            state.generation = generation
            spectral = state
            spectralRevision += 1
        }
        syncSpectral()
    }

    /// A selection change made by hand (click, drag, double-click) is an
    /// undo step of its own, so a misclick that drops a fine-tuned selection
    /// is one Undo away. Cursor-only moves are not recorded.
    private func recordSelectionStep(from: (cursor: Int, selection: Range<Int>?),
                                     to: (cursor: Int, selection: Range<Int>?)) {
        guard from.selection != to.selection else { return }
        push(Snapshot(buffer: nil, cursor: from.cursor, selection: from.selection))
    }

    private func push(_ snapshot: Snapshot) {
        undoStack.append(snapshot)
        redoStack.removeAll()
        while undoStack.count > Self.undoDepthLimit
            || (undoStack.count > 1 && undoStack.reduce(0) { total, step in
                total + (step.buffer.map { $0.byteCount + (step.spectral?.mask.byteCount ?? 0) } ?? 0)
            } > Self.undoByteLimit) {
            undoStack.removeFirst()
        }
    }

    private func restore(_ snapshot: Snapshot) {
        guard let next = snapshot.buffer else {
            cursorFrame = buffer.clampedFrame(snapshot.cursor)
            selection = snapshot.selection.flatMap { buffer.clampedRange($0) }
            return
        }
        spectralStroke = nil
        spectralPreview = nil
        apply(next, cursor: snapshot.cursor, selection: snapshot.selection, change: .none)
        // The spectral session that audio came from (its mask), in step again.
        spectral = snapshot.spectral.map { var state = $0; state.generation = generation; return state }
        spectralRevision += 1
        syncSpectral()
    }

    private func apply(_ next: AudioEditorBuffer, cursor: Int, selection: Range<Int>?, change: AudioEditorLengthChange) {
        setBuffer(next)
        cursorFrame = buffer.clampedFrame(cursor)
        self.selection = selection.flatMap { buffer.clampedRange($0) }
        onAudioChanged?(buffer, change)
    }

    private func setBuffer(_ next: AudioEditorBuffer) {
        buffer = next
        generation &+= 1
        let c = buffer.channels
        let frames = buffer.frameCount
        lanes = (0..<c).map { ch in
            var lane = [Float](repeating: 0, count: frames)
            for f in 0..<frames { lane[f] = buffer.samples[f * c + ch] }
            return lane
        }
    }

    // MARK: Spectral (a drag paints the brush, heard while it paints; the
    // audio is rebuilt and becomes an undo step at the release)

    func toggleSpectral() {
        spectralEnabled.toggle()
        if spectralEnabled {
            syncSpectral()
        } else {
            spectralStroke = nil
            if endSpectralPreview() != nil { onSpectralPreview?(nil) }
            spectralBrushPoint = nil
        }
    }

    /// The mask on screen: the stroke's while painting.
    var spectralMask: AudioEditorSpectral.Mask? { spectralStroke?.mask ?? spectral?.mask }

    var spectralStroking: Bool { spectralStroke != nil }

    var canClearSpectrum: Bool { spectralEnabled && !buffer.isEmpty && spectral?.mask.uniform != 0 }
    var canResetSpectrum: Bool { spectralEnabled && spectral.map { $0.mask.uniform != 1 } ?? false }

    /// Every frequency out (the brushes then paint some back).
    func clearSpectrum() { setSpectrum(0) }

    /// The audio as Spectral mode found it.
    func resetSpectrum() { setSpectrum(1) }

    private func setSpectrum(_ value: Float) {
        guard spectralEnabled else { return }
        syncSpectral()
        guard let state = spectral, state.mask.uniform != value else { return }
        spectralStroke = nil
        spectralPreview = nil
        applySpectral(AudioEditorSpectral.Mask(columns: state.geometry.columns, value: value),
                      columns: 0...(state.geometry.columns - 1))
    }

    /// A session in step with the buffer (Spectral mode only): the audio
    /// changed by other means (an edit, undo past the session) = a new one
    /// from the current audio.
    private func syncSpectral() {
        guard spectralEnabled, !buffer.isEmpty else { return }
        if spectral?.generation != generation {
            spectral = AudioEditorSpectral.State(original: buffer, generation: generation)
            spectralRevision += 1
        }
        analyzeSpectral()
    }

    /// The session original's spectrogram, one at a time, off the main thread.
    private func analyzeSpectral() {
        guard !spectralAnalyzing, let state = spectral, spectralAnalysis?.stateID != state.id else { return }
        spectralAnalyzing = true
        DispatchQueue.global(qos: .userInitiated).async { [weak self] in
            let analysis = AudioEditorSpectral.analyze(state)
            DispatchQueue.main.async {
                guard let self else { return }
                self.spectralAnalyzing = false
                if self.spectral?.id == state.id { self.spectralAnalysis = analysis }
                if self.spectralEnabled { self.analyzeSpectral() }
            }
        }
    }

    /// `mask` rendered into `base` (default: the buffer) around `columns`
    /// (nil = `base` is already that audio): one undo step.
    private func applySpectral(_ mask: AudioEditorSpectral.Mask, columns: ClosedRange<Int>?, into base: AudioEditorBuffer? = nil) {
        guard var state = spectral else { return }
        let base = base ?? buffer
        let next = columns.map { AudioEditorSpectral.render(state, mask: mask, columns: $0, into: base) } ?? base
        state.mask = mask
        commit(next, cursor: cursorFrame, selection: selection, spectral: state)
    }

    /// Live preview: the columns painted since the last render, rendered
    /// into the preview and handed to the host — at most every
    /// `spectralPreviewInterval` (a trailing render catches a pause).
    private func updateSpectralPreview() {
        guard onSpectralPreview != nil, let stroke = spectralStroke, let state = spectral, stroke.pending != nil else { return }
        let now = ProcessInfo.processInfo.systemUptime
        let wait = spectralPreviewTime + spectralPreviewInterval - now
        guard wait <= 0 else {
            guard !spectralPreviewScheduled else { return }
            spectralPreviewScheduled = true
            DispatchQueue.main.asyncAfter(deadline: .now() + wait) { [weak self] in
                self?.spectralPreviewScheduled = false
                self?.updateSpectralPreview()
            }
            return
        }
        guard let columns = stroke.takePending() else { return }
        let next = AudioEditorSpectral.render(state, mask: stroke.mask, columns: columns, into: spectralPreview ?? buffer)
        spectralPreview = next
        onSpectralPreview?(next)
        let done = ProcessInfo.processInfo.systemUptime
        spectralPreviewTime = done
        spectralPreviewInterval = max(0.04, 2 * (done - now))
    }

    /// The preview ends (the stroke's release / cancel).
    private func endSpectralPreview() -> AudioEditorBuffer? {
        defer { spectralPreview = nil }
        return spectralPreview
    }

    /// Wave-area points (`height` = the spectrum's). `otherBrush` (a right
    /// drag): the brush not chosen, with the chosen one's size / intensity.
    func spectralPointerDown(x: CGFloat, y: CGFloat, width: CGFloat, height: CGFloat, otherBrush: Bool = false) {
        dialog = nil
        syncSpectral()
        guard let state = spectral else { return }
        let brush: AudioEditorSpectral.Brush = otherBrush ? (spectralBrush == .attenuate ? .accentuate : .attenuate) : spectralBrush
        spectralStroke = AudioEditorSpectral.Stroke(base: state.mask, brush: brush,
                                                   factor: AudioEditorSpectral.factor(brush, intensity: spectralIntensity))
        spectralPaint(to: CGPoint(x: x, y: y), width: width, height: height)
    }

    func spectralPointerDragged(x: CGFloat, y: CGFloat, width: CGFloat, height: CGFloat) {
        spectralPaint(to: CGPoint(x: x, y: y), width: width, height: height)
    }

    /// The stroke becomes the edit: the preview (when one played) plus what
    /// was painted since, else the whole stroke.
    func spectralPointerUp() {
        guard let stroke = spectralStroke else { return }
        spectralStroke = nil
        let preview = endSpectralPreview()
        guard let dirty = stroke.dirty else { spectralRevision += 1; return }
        stroke.mask.updateUniform()
        if let preview {
            applySpectral(stroke.mask, columns: stroke.takePending(), into: preview)
        } else {
            applySpectral(stroke.mask, columns: dirty)
        }
    }

    func spectralPointerCancelled() {
        spectralStroke = nil
        if endSpectralPreview() != nil { onSpectralPreview?(nil) }
        spectralRevision += 1
    }

    /// Dabs from the last point to `point`, a quarter of the radius apart:
    /// a round brush on screen, whatever the zoom.
    private func spectralPaint(to point: CGPoint, width: CGFloat, height: CGFloat) {
        guard let stroke = spectralStroke, let g = spectral?.geometry, width > 0, height > 0 else { return }
        spectralBrushPoint = point
        let radius = CGFloat(spectralBrushSize) / 2
        let bandsPerPoint = Double(AudioEditorSpectral.bands - 1) / Double(height)
        let columnsPerPoint = Double(viewport().length / width) / Double(g.columnFrames)
        let rc = max(Double(radius) * columnsPerPoint, 0.75), rb = max(Double(radius) * bandsPerPoint, 0.75)
        let from = stroke.lastPoint ?? point
        let steps = max(Int(ceil(hypot(point.x - from.x, point.y - from.y) / max(radius / 4, 1))), 1)
        for i in 1...steps {
            let t = CGFloat(i) / CGFloat(steps)
            let p = CGPoint(x: from.x + (point.x - from.x) * t, y: from.y + (point.y - from.y) * t)
            stroke.dab(column: g.column(frame: Double(frame(atX: p.x, width: width))),
                       band: (1 - Double(p.y / height)) * Double(AudioEditorSpectral.bands - 1),
                       radiusColumns: rc, radiusBands: rb)
        }
        stroke.lastPoint = point
        spectralRevision += 1
        updateSpectralPreview()
    }

    // MARK: Viewport

    var totalFrames: CGFloat { CGFloat(max(buffer.frameCount, 1)) }
    private var maxZoom: CGFloat { max(1, totalFrames / Self.minVisibleFrames) }

    /// First visible frame and visible length, for a wave area `width` wide.
    func viewport() -> (start: CGFloat, length: CGFloat) {
        let z = min(max(zoom, 1), maxZoom)
        let length = max(totalFrames / z, 1)
        let start = min(max(centerFrame - length / 2, 0), max(totalFrames - length, 0))
        return (start, length)
    }

    func x(forFrame frame: CGFloat, width: CGFloat) -> CGFloat {
        let v = viewport()
        return (frame - v.start) / v.length * width
    }

    func frame(atX x: CGFloat, width: CGFloat) -> CGFloat {
        let v = viewport()
        return v.start + x / max(width, 1) * v.length
    }

    private func frameIndex(atX x: CGFloat, width: CGFloat) -> Int {
        buffer.clampedFrame(Int(frame(atX: x, width: width).rounded()))
    }

    /// Multiplies the zoom, keeping the frame under `anchorX` in place.
    func zoom(by factor: CGFloat, anchorX: CGFloat, width: CGFloat) {
        setZoom(zoom * factor, keeping: frame(atX: anchorX, width: width), atX: anchorX, width: width)
    }

    private func setZoom(_ next: CGFloat, keeping frame: CGFloat, atX x: CGFloat, width: CGFloat) {
        zoom = min(max(next, 1), maxZoom)
        let length = max(totalFrames / zoom, 1)
        centerFrame = frame - x / max(width, 1) * length + length / 2
    }

    /// Scrolls by `dx` points (content follows the pointer).
    func pan(byPoints dx: CGFloat, width: CGFloat) {
        centerFrame -= dx / max(width, 1) * viewport().length
    }

    func wheel(deltaX: CGFloat, deltaY: CGFloat, x: CGFloat, width: CGFloat) {
        if deltaY != 0 {
            zoom(by: pow(2, deltaY / Self.wheelZoomPointsPerDouble), anchorX: x, width: width)
        }
        if deltaX != 0 {
            pan(byPoints: deltaX, width: width)
        }
    }

    func magnify(scale: CGFloat, x: CGFloat, width: CGFloat) {
        if magnifyStartZoom == nil { magnifyStartZoom = zoom }
        setZoom((magnifyStartZoom ?? zoom) * scale, keeping: frame(atX: x, width: width), atX: x, width: width)
    }

    func magnifyEnded() { magnifyStartZoom = nil }

    // MARK: Wave pointer (click = cursor, drag = selection, edge drag = resize)

    /// x positions (wave area points) of the selection edges, for the hover cursor.
    func selectionEdgeXs(width: CGFloat) -> [CGFloat] {
        guard let s = selection else { return [] }
        return [x(forFrame: CGFloat(s.lowerBound), width: width), x(forFrame: CGFloat(s.upperBound), width: width)]
            .filter { $0 >= 0 && $0 <= width }
    }

    func wavePointerDown(x: CGFloat, width: CGFloat) {
        dialog = nil
        pressSnapshot = (cursorFrame, selection)
        if let s = selection {
            let x0 = self.x(forFrame: CGFloat(s.lowerBound), width: width)
            let x1 = self.x(forFrame: CGFloat(s.upperBound), width: width)
            // Grabbing an edge parks the cursor on it right away (the resize
            // chip sits on the cursor).
            if abs(x - x1) <= Self.edgeGrabWidth {
                pointerMode = .edge(fixed: s.lowerBound); cursorFrame = s.upperBound; return
            }
            if abs(x - x0) <= Self.edgeGrabWidth {
                pointerMode = .edge(fixed: s.upperBound); cursorFrame = s.lowerBound; return
            }
        }
        let frame = frameIndex(atX: x, width: width)
        pointerMode = .cursor(anchor: frame)
        cursorFrame = frame
        selection = nil
    }

    func wavePointerDragged(x: CGFloat, width: CGFloat) {
        guard let mode = pointerMode else { return }
        let frame = frameIndex(atX: min(max(x, 0), width), width: width)
        let other: Int
        switch mode {
        case .cursor(let anchor): other = anchor
        case .edge(let fixed): other = fixed
        }
        cursorFrame = frame
        selection = frame == other ? nil : min(frame, other)..<max(frame, other)
    }

    func wavePointerUp() {
        if let snap = pressSnapshot { recordSelectionStep(from: snap, to: (cursorFrame, selection)) }
        pointerMode = nil
        pressSnapshot = nil
    }

    /// The press turned out to be the first finger of a two-finger gesture:
    /// undo whatever the contact did.
    func wavePointerCancelled() {
        if let snap = pressSnapshot {
            cursorFrame = snap.cursor
            selection = snap.selection
        }
        wavePointerUp()
    }

    // MARK: Ruler pointer (drag down = zoom in, up = out, left / right =
    // scroll; a plain click toggles the unit)

    func rulerPointerDown(x: CGFloat, y: CGFloat, width: CGFloat) {
        rulerDrag = (frame(atX: x, width: width), zoom, CGPoint(x: x, y: y), false)
    }

    func rulerPointerDragged(x: CGFloat, y: CGFloat, width: CGFloat) {
        guard var drag = rulerDrag else { return }
        if !drag.moved, hypot(x - drag.start.x, y - drag.start.y) < 3 { return }
        drag.moved = true
        rulerDrag = drag
        let next = drag.startZoom * pow(2, (y - drag.start.y) / Self.dragZoomPointsPerDouble)
        setZoom(next, keeping: drag.anchorFrame, atX: x, width: width)
    }

    func rulerPointerUp() {
        if let drag = rulerDrag, !drag.moved { toggleTimeUnit() }
        rulerDrag = nil
    }

    /// Cancelled press (second finger): no unit toggle.
    func rulerPointerCancelled() { rulerDrag = nil }
}

// MARK: - View

struct AudioEditorView: View {
    @Bindable var model: AudioEditorModel
    let theme: AudioEditorTheme
    var layout = AudioEditorLayout()

    var body: some View {
        GeometryReader { geo in
            let barH = model.spectralEnabled ? layout.spectralBarHeight : 0
            ZStack(alignment: .topLeading) {
                theme.topbarBg
                if barH > 0 {
                    spectralBar
                        .frame(width: geo.size.width, height: barH)
                        .offset(y: layout.topBarHeight)
                }
                topBar
                    .frame(width: geo.size.width, height: layout.topBarHeight)
                    .zIndex(1)   // the drag handle's tooltip hangs over the ruler
                editorBody(width: geo.size.width, height: geo.size.height - layout.topBarHeight - barH)
                    .offset(y: layout.topBarHeight + barH)
                if model.dialog != nil {
                    // Above the top bar's zIndex(1): a tall dialog
                    // (Timestretch) overlaps the bar.
                    Color.black.opacity(0.35)
                        .onTapGesture { model.cancelDialog() }
                        .zIndex(2)
                    dialogPanel
                        .frame(width: geo.size.width, height: geo.size.height)
                        .zIndex(3)
                }
            }
        }
    }

    // MARK: Top bar

    private var topBar: some View {
        HStack(spacing: layout.topBarGap) {
            // Play + play modes (Loop + MIDI capture), set apart from the actions.
            HStack(spacing: layout.topBarGap) {
                playButton
                loopToggle
                midiCaptureToggle
            }
            .padding(.trailing, layout.topBarGap * 1.5)
            actionIcon("scissors", enabled: model.canCut) { model.cut() }
            actionIcon("doc.on.doc", enabled: model.hasSelection) { model.copy() }
            actionIcon("doc.on.clipboard", enabled: model.canPaste && !model.buffer.isEmpty) { model.paste() }
            action("Mono", enabled: model.isStereo) { model.openMonoDialog() }
            action("Trim", enabled: model.hasSelection) { model.trim() }
            action("Gain", enabled: model.activeRange != nil) { model.openGainDialog() }
            action("Norm.", enabled: model.activeRange != nil) { model.openNormalizeDialog() }
            action("Rev.", enabled: model.activeRange != nil) { model.reverse() }
            action("F. in", enabled: model.hasSelection) { model.fadeIn() }
            action("F. out", enabled: model.hasSelection) { model.fadeOut() }
            action("P/T", enabled: model.activeRange != nil) { model.openStretchDialog() }
            action("Spectral", enabled: !model.buffer.isEmpty, active: model.spectralEnabled) { model.toggleSpectral() }
            Spacer(minLength: 0)
            #if os(macOS)
            // Drag-out (replaces the old "Save sel." button): centred in the
            // gap between the actions and undo / redo / Close, round so it
            // reads as a category of its own.
            dragHandle
            Spacer(minLength: 0)
            #endif
            general(enabled: model.canUndo, action: { model.undo() }) { _ in
                Image(systemName: "arrow.uturn.backward").font(.system(size: layout.buttonFontSize + 1, weight: .semibold))
            }
            general(enabled: model.canRedo, action: { model.redo() }) { _ in
                Image(systemName: "arrow.uturn.forward").font(.system(size: layout.buttonFontSize + 1, weight: .semibold))
            }
            general(enabled: true, action: { model.close() }) { _ in
                HStack(spacing: 5) {
                    Image(systemName: "xmark").font(.system(size: layout.buttonFontSize - 2, weight: .bold))
                    Text("Close").font(.system(size: layout.buttonFontSize, weight: .semibold))
                }
            }
        }
        .padding(.horizontal, layout.sideMargin)
        .frame(height: layout.buttonHeight)
        .frame(maxHeight: .infinity, alignment: .center)
    }

    // MARK: Spectral bar

    /// Brush | size | intensity (+ one pass's level), both brushes' | Clear,
    /// Reset | a hint at the right.
    private var spectralBar: some View {
        let brush = model.spectralBrush
        return HStack(spacing: layout.buttonGap) {
            HStack(spacing: 4) {
                radio("Attenuate", selected: brush == .attenuate) { model.spectralBrush = .attenuate }
                radio("Accentuate", selected: brush == .accentuate) { model.spectralBrush = .accentuate }
            }
            barLabel("SIZE").padding(.leading, 12)
            stepper($model.spectralBrushSize, AudioEditorModel.spectralSizeRange, reset: AudioEditorModel.spectralDefaultSize,
                    step: 2, pointsPerStep: 2) { "\($0) pt" }
            barLabel("INTENSITY").padding(.leading, 12)
            stepper($model.spectralIntensity, AudioEditorModel.spectralIntensityRange,
                    reset: AudioEditorModel.spectralDefaultIntensity, pointsPerStep: 2) { "\($0) %" }
            barLabel(AudioEditorSpectral.levelText(brush, intensity: model.spectralIntensity))
                .frame(width: 54, alignment: .leading)
            general(enabled: model.canClearSpectrum, action: { model.clearSpectrum() }) { _ in
                Text("Clear").font(.system(size: layout.buttonFontSize, weight: .semibold))
            }
            .padding(.leading, 12)
            general(enabled: model.canResetSpectrum, action: { model.resetSpectrum() }) { _ in
                Text("Reset").font(.system(size: layout.buttonFontSize, weight: .semibold))
            }
            Spacer(minLength: 8)
            barLabel(model.spectralAnalysis == nil ? "Analyzing…" : Self.spectralHint)
        }
        .padding(.horizontal, layout.sideMargin)
        .frame(maxHeight: .infinity)
        .background(theme.topbarBg)
        .overlay(alignment: .top) { theme.topbarButtonText.opacity(0.1).frame(height: 1) }
    }

    #if os(macOS)
    private static let spectralHint = "Drag = paint · right drag = other brush · ⌥ drag = select"
    #else
    private static let spectralHint = "Drag = paint"
    #endif

    private func barLabel(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 10, weight: .bold))
            .kerning(0.6)
            .foregroundStyle(theme.infoText)
            .lineLimit(1)
            .fixedSize()
    }

    /// Not an action: a mode. Outlined like undo / redo / Close when OFF,
    /// filled (inverted top-bar colours) when ON.
    private var midiCaptureToggle: some View {
        general(enabled: true, active: model.midiCaptureEnabled, action: { model.toggleMidiCapture() }) { color in
            AudioEditorKeyboardIcon(color: color)
        }
    }

    /// Loop: same chrome / lit state as the MIDI toggle (Ableton's glyph).
    private var loopToggle: some View {
        general(enabled: true, active: model.loopEnabled, action: { model.toggleLoop() }) { color in
            AudioEditorLoopIcon(color: color)
        }
    }

    /// Play / stop the raw preview; lit while it plays.
    private var playButton: some View {
        general(enabled: model.activeRange != nil, active: model.previewPlaying, action: { model.togglePreview() }) { _ in
            Image(systemName: "play.fill").font(.system(size: layout.buttonFontSize, weight: .semibold))
        }
    }

    #if os(macOS)
    /// Not a button: a drag source. Same chrome as undo / redo / Close but a
    /// full circle; picking it up starts an AppKit drag of `activeRange` as
    /// a WAV file (`AudioEditorDragSource`, written on the target's first
    /// read into `Dragged Samples`) to Finder or a DAW's arrangement.
    private var dragHandle: some View {
        let enabled = model.activeRange != nil
        let size = layout.buttonHeight
        return AudioEditorDragIcon(color: theme.topbarButtonText, knockout: theme.topbarButtonBg)
            .frame(width: size, height: size)
            .background(theme.topbarButtonBg)
            .overlay(Circle().strokeBorder(theme.topbarButtonBorder, lineWidth: 1))
            .clipShape(Circle())
            .overlay(AudioEditorDragSource(model: model, enabled: enabled))
            .opacity(enabled ? 1 : 0.35)
            .onHover { dragHandleHovered = $0 }
            .task(id: dragHandleHovered) {
                // Native-tooltip cadence: shows after a short dwell, hides at once.
                dragHandleTipShown = false
                guard dragHandleHovered else { return }
                try? await Task.sleep(for: .milliseconds(600))
                if !Task.isCancelled { dragHandleTipShown = true }
            }
            .overlay(alignment: .top) {
                if dragHandleTipShown {
                    Text("Drag and drop this sample")
                        .font(.system(size: 10, weight: .medium))
                        .foregroundStyle(.white)
                        .padding(.horizontal, 7)
                        .padding(.vertical, 4)
                        .background(Color.black, in: RoundedRectangle(cornerRadius: 3))
                        .fixedSize()
                        .offset(y: size + 6)
                        .allowsHitTesting(false)
                }
            }
    }

    @State private var dragHandleHovered = false
    @State private var dragHandleTipShown = false
    #endif

    private func action(_ title: String, enabled: Bool, active: Bool = false, _ perform: @escaping () -> Void) -> some View {
        AudioEditorButton(enabled: enabled, bg: theme.topbarActionBg, text: theme.topbarActionText,
                          border: theme.topbarActionBorder, accentBg: theme.accentBg, accentFg: theme.accentFg,
                          active: active, radius: theme.buttonRadius, height: layout.buttonHeight,
                          padding: layout.buttonPadding, action: perform) { _ in
            Text(title).font(.system(size: layout.buttonFontSize, weight: .semibold))
        }
    }

    /// Cut / Copy / Paste: a glyph instead of a word, the bar is crowded.
    private func actionIcon(_ systemName: String, enabled: Bool, _ perform: @escaping () -> Void) -> some View {
        AudioEditorButton(enabled: enabled, bg: theme.topbarActionBg, text: theme.topbarActionText,
                          border: theme.topbarActionBorder, accentBg: theme.accentBg, accentFg: theme.accentFg,
                          radius: theme.buttonRadius, height: layout.buttonHeight, padding: layout.buttonPadding,
                          action: perform) { _ in
            Image(systemName: systemName).font(.system(size: layout.buttonFontSize + 1, weight: .semibold))
        }
    }

    private func general<Label: View>(enabled: Bool, active: Bool = false, minWidth: CGFloat? = nil,
                                      action perform: @escaping () -> Void,
                                      @ViewBuilder label: @escaping (Color) -> Label) -> some View {
        AudioEditorButton(enabled: enabled, bg: theme.topbarButtonBg, text: theme.topbarButtonText,
                          border: theme.topbarButtonBorder, accentBg: theme.accentBg, accentFg: theme.accentFg,
                          active: active, radius: theme.buttonRadius, height: layout.buttonHeight,
                          padding: layout.buttonPadding, minWidth: minWidth, action: perform, label: label)
    }

    // MARK: Editor body

    private func editorBody(width: CGFloat, height: CGFloat) -> some View {
        let rulerW = layout.levelRulerWidth
        let rulerH = layout.timeRulerHeight
        let waveW = max(width - rulerW, 1)
        let waveH = max(height - rulerH, 1)
        return ZStack(alignment: .topLeading) {
            theme.rulerBg
            Text(model.spectralEnabled ? "Hz" : "dB")
                .font(.system(size: 8, weight: .semibold))
                .foregroundStyle(theme.rulerText)
                .frame(width: rulerW, height: rulerH)
            timeRuler(width: waveW, height: rulerH)
                .frame(width: waveW, height: rulerH)
                .clipped()
                .offset(x: rulerW)
            Group {
                if model.spectralEnabled {
                    frequencyRuler(width: rulerW, height: waveH)
                } else {
                    levelRuler(width: rulerW, height: waveH)
                }
            }
            .frame(width: rulerW, height: waveH)
            .offset(y: rulerH)
            waveArea(width: waveW, height: waveH)
                .frame(width: waveW, height: waveH)
                .clipped()
                .offset(x: rulerW, y: rulerH)
        }
        .frame(width: width, height: height)
    }

    // MARK: Time ruler

    private func timeRuler(width: CGFloat, height: CGFloat) -> some View {
        let v = model.viewport()
        let inSamples = model.timeUnit == .samples
        let unitsPerFrame = inSamples ? 1 : 1 / Double(model.buffer.sampleRate)
        let startUnit = Double(v.start) * unitsPerFrame
        let visibleUnits = Double(v.length) * unitsPerFrame
        let grid = AudioEditorTimeGrid(visibleUnits: visibleUnits, width: width, wholeUnits: inSamples)
        let step = grid.major
        let minor = step / Double(max(grid.minorDivisions, 1))
        let firstMinor = floor(startUnit / minor) * minor
        let count = Int(visibleUnits / minor) + 2
        func xAt(_ t: Double) -> CGFloat { CGFloat((t - startUnit) / visibleUnits) * width }
        let majors: [(x: CGFloat, label: String)] = (0...count).compactMap { i in
            let t = firstMinor + Double(i) * minor
            let k = (t / step).rounded()
            guard abs(t - k * step) < minor * 0.01, t >= -1e-9 else { return nil }
            let label = inSamples
                ? AudioEditorTimeGrid.label(samples: k * step)
                : AudioEditorTimeGrid.label(seconds: k * step, step: step)
            return (xAt(k * step), label)
        }
        return ZStack(alignment: .topLeading) {
            Path { path in
                for i in 0...count {
                    let t = firstMinor + Double(i) * minor
                    guard t >= -1e-9 else { continue }
                    let major = abs(t / step - (t / step).rounded()) < 0.01
                    let x = xAt(t).rounded() + 0.5
                    path.move(to: CGPoint(x: x, y: major ? 0 : height * 0.65))
                    path.addLine(to: CGPoint(x: x, y: height))
                }
            }
            .stroke(theme.rulerText.opacity(0.8), lineWidth: 1)
            ForEach(Array(majors.enumerated()), id: \.offset) { _, m in
                Text(m.label)
                    .font(.system(size: 8.5, weight: .medium).monospacedDigit())
                    .foregroundStyle(theme.rulerText)
                    .lineLimit(1)
                    .fixedSize()
                    .frame(height: height * 0.65, alignment: .center)
                    .offset(x: m.x + 3)
            }
        }
        .contentShape(Rectangle())
        .overlay {
            AudioEditorPointerBridge(
                cursor: .zoom, edgeXs: [],
                onDown: { p in model.rulerPointerDown(x: p.x, y: p.y, width: width) },
                onDrag: { p in model.rulerPointerDragged(x: p.x, y: p.y, width: width) },
                onUp: { model.rulerPointerUp() },
                onCancel: { model.rulerPointerCancelled() },
                onWheel: { dx, dy, p in model.wheel(deltaX: dx, deltaY: dy, x: p.x, width: width) },
                onMagnify: { s, p in model.magnify(scale: s, x: p.x, width: width) },
                onMagnifyEnd: { model.magnifyEnded() })
        }
        .audioEditorCursor(.zoom)
    }

    // MARK: Level ruler

    private func levelRuler(width: CGFloat, height: CGFloat) -> some View {
        let lanes = max(model.lanes.count, 1)
        let laneH = height / CGFloat(lanes)
        let marks = AudioEditorLevelGrid.marks(halfHeight: laneH / 2)
        return ZStack(alignment: .topLeading) {
            ForEach(0..<lanes, id: \.self) { lane in
                let centerY = laneH * (CGFloat(lane) + 0.5)
                ForEach(Array(marks.enumerated()), id: \.offset) { _, m in
                    ForEach([-1, 1], id: \.self) { sign in
                        // Above the centre the label hangs under its mark,
                        // below it sits on top, so 0 dB stays inside the lane.
                        let y = centerY - CGFloat(sign) * m.offset
                        Text(m.db == 0 ? "0" : String(format: "%.0f", m.db))
                            .font(.system(size: 7.5, weight: .medium).monospacedDigit())
                            .foregroundStyle(theme.rulerText)
                            .lineLimit(1)
                            .fixedSize()
                            .frame(width: width - 4, height: 9, alignment: .trailing)
                            .offset(y: sign > 0 ? y : y - 9)
                        // Tick at the ruler's edge, on the mark itself.
                        theme.rulerText.opacity(0.8)
                            .frame(width: 3, height: 1)
                            .offset(x: width - 3, y: min(max(y.rounded(), 0), height - 1))
                    }
                }
            }
        }
        .frame(width: width, height: height, alignment: .topLeading)
        .clipped()
    }

    // MARK: Frequency ruler (Spectral mode)

    /// The spectrum's frequencies that fit (log scale, top = Nyquist), with
    /// their y on an area `height` tall.
    private func frequencyMarks(height: CGFloat) -> [(label: String, y: CGFloat)] {
        let g = model.spectral?.geometry
            ?? AudioEditorSpectral.Geometry(frameCount: model.buffer.frameCount, sampleRate: model.buffer.sampleRate)
        var marks: [(label: String, y: CGFloat)] = []
        for f in [50.0, 100, 200, 500, 1000, 2000, 5000, 10000, 20000] where f < g.maxFrequency * 0.97 {
            let y = (1 - CGFloat(g.bandPosition(frequency: f)) / CGFloat(AudioEditorSpectral.bands - 1)) * height
            guard marks.last.map({ $0.y - y >= 12 }) ?? true else { continue }
            marks.append((f >= 1000 ? "\(Int(f / 1000))k" : "\(Int(f))", y.rounded()))
        }
        return marks
    }

    private func frequencyRuler(width: CGFloat, height: CGFloat) -> some View {
        ZStack(alignment: .topLeading) {
            ForEach(Array(frequencyMarks(height: height).enumerated()), id: \.offset) { _, m in
                Text(m.label)
                    .font(.system(size: 7.5, weight: .medium).monospacedDigit())
                    .foregroundStyle(theme.rulerText)
                    .lineLimit(1)
                    .fixedSize()
                    .frame(width: width - 5, height: 9, alignment: .trailing)
                    .offset(y: min(max(m.y - 4.5, 0), height - 9))
                theme.rulerText.opacity(0.8)
                    .frame(width: 3, height: 1)
                    .offset(x: width - 3, y: min(max(m.y, 0), height - 1))
            }
        }
        .frame(width: width, height: height, alignment: .topLeading)
        .clipped()
    }

    // MARK: Wave

    private func waveArea(width: CGFloat, height: CGFloat) -> some View {
        let v = model.viewport()
        let lanes = model.lanes
        let laneH = height / CGFloat(max(lanes.count, 1))
        // A vanished selection keeps its last geometry and fades out; a new
        // one appears instantly.
        let hasSelection = model.selection != nil
        let selectionXs: (CGFloat, CGFloat)? = (model.selection ?? model.lastSelection).map { s in
            (min(max(model.x(forFrame: CGFloat(s.lowerBound), width: width), 0), width),
             min(max(model.x(forFrame: CGFloat(s.upperBound), width: width), 0), width))
        }
        let cursorX = model.x(forFrame: CGFloat(model.cursorFrame), width: width)
        let spectralOn = model.spectralEnabled
        let edgeXs = spectralOn ? [] : model.selectionEdgeXs(width: width)
        return ZStack(alignment: .topLeading) {
            theme.waveBg
            if let sel = selectionXs, sel.1 > sel.0 {
                theme.waveSelection
                    .frame(width: sel.1 - sel.0, height: height)
                    .offset(x: sel.0)
                    .opacity(hasSelection ? 1 : 0)
                    .animation(hasSelection ? nil : .easeOut(duration: 0.5), value: hasSelection)
            }
            // Vertical grid: the buffer in 16ths, full height. Quarters in
            // `wave_grid`, eighths at 75 %, sixteenths at 50 % of its alpha.
            ForEach(Self.verticalGridLines(frameCount: model.buffer.frameCount, model: model, width: width)) { line in
                theme.waveGrid
                    .opacity(line.opacity)
                    .frame(width: 1, height: height)
                    .offset(x: line.x)
            }
            if spectralOn {
                AudioEditorSpectrumHost(model: model, theme: theme)
                    .frame(width: width, height: height)
                ForEach(Array(frequencyMarks(height: height).enumerated()), id: \.offset) { _, m in
                    Color.white.opacity(0.08)
                        .frame(width: width, height: 1)
                        .offset(y: m.y)
                }
                // Over the (opaque) spectrum: the selection colour at 30 %
                // at most (themes may make it opaque) + its edges.
                if let sel = selectionXs, sel.1 > sel.0, hasSelection {
                    let alpha = Double(theme.rgba(.waveSelection) & 0xFF) / 255
                    theme.waveSelection
                        .opacity(min(1, 0.3 / max(alpha, 0.01)))
                        .frame(width: sel.1 - sel.0, height: height)
                        .offset(x: sel.0)
                    ForEach([sel.0, sel.1 - 1], id: \.self) { x in
                        theme.waveSelection
                            .opacity(min(1, 0.9 / max(alpha, 0.01)))
                            .frame(width: 1, height: height)
                            .offset(x: x.rounded())
                    }
                }
            } else {
                VStack(spacing: 0) {
                    ForEach(Array(lanes.enumerated()), id: \.offset) { _, lane in
                        ZStack(alignment: .topLeading) {
                            theme.waveFg.opacity(0.25)
                                .frame(width: width, height: 1)
                                .offset(y: (laneH / 2).rounded())
                            // Faint level lines at -3 / -6 dB, both halves (the ruler
                            // keeps its -9 / -12 marks).
                            ForEach(Self.levelLineDbs, id: \.self) { db in
                                let offset = CGFloat(pow(10, db / 20)) * laneH / 2
                                ForEach([-1, 1], id: \.self) { sign in
                                    theme.waveGrid
                                        .frame(width: width, height: 1)
                                        .offset(y: (laneH / 2 - CGFloat(sign) * offset).rounded())
                                }
                            }
                            WaveformSamplesView(
                                samples: lane,
                                startSample: v.start,
                                endSample: v.start + v.length,
                                gainLinear: 1,
                                color: theme.waveFg)
                        }
                        .frame(width: width, height: laneH)
                    }
                }
            }
            if cursorX >= 0 && cursorX <= width {
                theme.waveCursor
                    .frame(width: 1, height: height)
                    .offset(x: min(cursorX.rounded(), width - 1))
                if model.resizingEdge {
                    // Bottom edge on the first lane's upper -3 dB grid line.
                    let chipW: CGFloat = 22, chipH: CGFloat = 12
                    let minus3Y = (laneH / 2 - CGFloat(pow(10, -3.0 / 20)) * laneH / 2).rounded()
                    AudioEditorResizeArrow()
                        .stroke(.white, style: StrokeStyle(lineWidth: 1.1, lineCap: .round, lineJoin: .round))
                        .padding(.horizontal, 4)
                        .padding(.vertical, 3.5)
                        .frame(width: chipW, height: chipH)
                        .background(theme.waveCursor, in: RoundedRectangle(cornerRadius: 3))
                        .offset(x: min(max(cursorX.rounded() - chipW / 2, 0), width - chipW),
                                y: max(minus3Y - chipH, 0))
                        .allowsHitTesting(false)
                }
            }
            AudioEditorPlayheadsOverlay(model: model, width: width, color: theme.wavePlayhead)
                .frame(width: width, height: height)
                .allowsHitTesting(false)
            if spectralOn {
                AudioEditorBrushOutline(model: model)
                    .frame(width: width, height: height)
                    .allowsHitTesting(false)
            }
            // Spectral mode: a press paints (mac: right = the other brush,
            // ⌥ = the selection as usual).
            AudioEditorPointerBridge(
                cursor: spectralOn ? .crosshair : .iBeam, edgeXs: edgeXs,
                onDown: { p in
                    if model.spectralEnabled, !Self.spectralSelects {
                        model.spectralPointerDown(x: p.x, y: p.y, width: width, height: height)
                    } else {
                        model.wavePointerDown(x: p.x, width: width)
                    }
                },
                onDrag: { p in
                    model.spectralStroking ? model.spectralPointerDragged(x: p.x, y: p.y, width: width, height: height)
                        : model.wavePointerDragged(x: p.x, width: width)
                },
                onUp: { model.spectralStroking ? model.spectralPointerUp() : model.wavePointerUp() },
                onCancel: { model.spectralStroking ? model.spectralPointerCancelled() : model.wavePointerCancelled() },
                onWheel: { dx, dy, p in model.wheel(deltaX: dx, deltaY: dy, x: p.x, width: width) },
                onMagnify: { s, p in model.magnify(scale: s, x: p.x, width: width) },
                onMagnifyEnd: { model.magnifyEnded() },
                onDoubleClick: { _ in if !model.spectralEnabled || Self.spectralSelects { model.selectAll() } },
                onRightDown: { p in
                    guard model.spectralEnabled, !Self.spectralSelects else { return false }
                    model.spectralPointerDown(x: p.x, y: p.y, width: width, height: height, otherBrush: true)
                    return true
                })
                .audioEditorCursor(spectralOn ? .crosshair : .iBeam, edgeXs: edgeXs) { [model] p in
                    if model.spectralEnabled, !model.spectralStroking { model.spectralBrushPoint = p }
                }
            readout
                .padding(6)
                .frame(width: width, height: height, alignment: .bottomTrailing)
                .allowsHitTesting(false)
        }
    }

    /// Spectral mode, mac: ⌥ held = the pointer selects instead of painting.
    private static var spectralSelects: Bool {
        #if os(macOS)
        NSEvent.modifierFlags.contains(.option)
        #else
        false
        #endif
    }

    private static let levelLineDbs: [Double] = [-3, -6]

    static let verticalGridDivisions = 16

    struct VerticalGridLine: Identifiable {
        var x: CGFloat
        var opacity: Double
        var id: CGFloat { x }
    }

    /// The 15 inner division lines that fall inside the viewport, x rounded
    /// to the point so a 1 pt line sits on one column.
    static func verticalGridLines(frameCount: Int, model: AudioEditorModel, width: CGFloat) -> [VerticalGridLine] {
        guard frameCount > 0 else { return [] }
        return (1..<verticalGridDivisions).compactMap { k in
            let frame = CGFloat(frameCount) * CGFloat(k) / CGFloat(verticalGridDivisions)
            let x = model.x(forFrame: frame, width: width).rounded()
            guard x >= 0, x < width else { return nil }
            return VerticalGridLine(x: x, opacity: k % 4 == 0 ? 1 : k % 2 == 0 ? 0.75 : 0.5)
        }
    }

    /// Bottom-right readout: cursor, selection start / end / length, in the
    /// ruler's unit.
    private var readout: some View {
        let rate = model.buffer.sampleRate
        func fmt(_ frames: Int?) -> String {
            frames.map { model.timeUnit.format(frames: Double($0), sampleRate: rate) } ?? "–"
        }
        let s = model.selection
        return HStack(spacing: 10) {
            field("Cursor", fmt(model.cursorFrame))
            field("Start", fmt(s?.lowerBound))
            field("End", fmt(s?.upperBound))
            field("Length", fmt(s?.count))
        }
        .foregroundStyle(theme.infoText)
    }

    private func field(_ label: String, _ value: String) -> some View {
        HStack(spacing: 4) {
            Text(label).opacity(0.6)
            Text(value).monospacedDigit()
        }
        .font(.system(size: 9, weight: .medium))
        .lineLimit(1)
        .fixedSize()
    }

    // MARK: Gain / Normalize dialog

    @ViewBuilder
    private var dialogPanel: some View {
        VStack(spacing: 14) {
            switch model.dialog {
            case .gain: dialogTitle("Gain")
            case .normalize: dialogTitle("Normalize")
            case .mono: dialogTitle("Convert to Mono")
            case .timeStretch: dialogTitle("Pitch / Time")
            case nil: EmptyView()
            }
            // Label | field | extra columns: every row lines up whatever
            // it carries (the CYCLE row's Auto button widens only column 3).
            Grid(alignment: .leading, horizontalSpacing: 12, verticalSpacing: 14) {
                switch model.dialog {
                case .gain:
                    dialogRow("GAIN") {
                        stepper($model.gainDb, AudioEditorModel.gainRange) { String(format: "%+d dB", $0) }
                    }
                case .normalize:
                    dialogRow("MAX LEVEL") {
                        stepper($model.normalizeDb, AudioEditorModel.normalizeRange) { String(format: "%+d dB", $0) }
                    }
                case .mono:
                    dialogRow("SOURCE") {
                        HStack(spacing: layout.buttonGap) {
                            ForEach(AudioEditorMonoSource.allCases, id: \.self) { source in
                                radio(source.title, selected: model.monoSource == source) { model.monoSource = source }
                            }
                        }
                        .gridCellColumns(2)
                    }
                case .timeStretch:
                    dialogRow("MODE") {
                        HStack(spacing: layout.buttonGap) {
                            radio("Clean", selected: model.stretchMode == .clean) { model.stretchMode = .clean }
                            radio("S950", selected: model.stretchMode == .s950) { model.stretchMode = .s950 }
                        }
                        .gridCellColumns(2)
                    }
                    dialogRow("TIME") {
                        stepper($model.stretchTimePercent, AudioEditorOps.stretchTimeRange, reset: 100,
                                pointsPerStep: 2) { "\($0) %" }
                    }
                    dialogRow("PITCH") {
                        stepper($model.stretchSemitones, AudioEditorOps.stretchSemitoneRange) { String(format: "%+d st", $0) }
                        stepper($model.stretchCents, AudioEditorOps.stretchCentRange, pointsPerStep: 2) { String(format: "%+d ct", $0) }
                    }
                    // Always there, dimmed for Clean: a row that comes and
                    // goes with the mode would move the dialog under the finger.
                    let cyclic = model.stretchMode == .s950
                    dialogRow("CYCLE", enabled: cyclic) {
                        stepper($model.stretchCycle, AudioEditorOps.stretchCycleRange,
                                reset: AudioEditorOps.stretchCycleDefault, step: 10, pointsPerStep: 1) { "\($0)" }
                            .opacity(cyclic ? 1 : 0.35)
                            .disabled(!cyclic)
                        action("Auto", enabled: cyclic) { model.autoStretchCycle() }
                    }
                case nil:
                    EmptyView()
                }
                // Cancel / OK: both in the top-bar button chrome, same width,
                // one cell across the grid anchored right, set apart from the
                // fields.
                GridRow {
                    HStack(spacing: layout.buttonGap) {
                        general(enabled: true, minWidth: layout.dialogButtonWidth, action: { model.cancelDialog() }) { _ in
                            Text("Cancel").font(.system(size: layout.buttonFontSize, weight: .semibold))
                        }
                        general(enabled: true, minWidth: layout.dialogButtonWidth, action: { model.confirmDialog() }) { _ in
                            Text("OK").font(.system(size: layout.buttonFontSize, weight: .semibold))
                        }
                    }
                    .padding(.top, 10)
                    .gridCellColumns(3)
                    .gridCellAnchor(.trailing)
                }
            }
        }
        .padding(20)
        .background(theme.dialogBg)
        .overlay(RoundedRectangle(cornerRadius: 6).strokeBorder(theme.topbarButtonBorder, lineWidth: 1))
        .clipShape(RoundedRectangle(cornerRadius: 6))
        .shadow(color: .black.opacity(0.35), radius: 12, y: 4)
    }

    private func dialogTitle(_ title: String) -> some View {
        Text(title)
            .font(.system(size: 13, weight: .semibold))
            .foregroundStyle(theme.dialogText)
    }

    /// One grid row: the label cell + the row's controls, one cell each.
    private func dialogRow<Content: View>(_ label: String, enabled: Bool = true,
                                          @ViewBuilder content: () -> Content) -> some View {
        GridRow {
            Text(label)
                .font(.system(size: 10, weight: .bold))
                .kerning(0.8)
                .foregroundStyle(theme.dialogText)
                .opacity(enabled ? 1 : 0.35)
                .frame(minWidth: 70, alignment: .leading)
            content()
        }
    }

    /// Radio choice: the top-bar button chrome, accent when selected.
    private func radio(_ title: String, selected: Bool, _ perform: @escaping () -> Void) -> some View {
        general(enabled: true, active: selected, action: perform) { _ in
            Text(title).font(.system(size: layout.buttonFontSize, weight: .semibold))
        }
    }

    private func stepper(_ value: Binding<Int>, _ range: ClosedRange<Int>, reset: Int = 0, step: Int = 1,
                         pointsPerStep: CGFloat = 10, format: @escaping (Int) -> String) -> some View {
        AudioEditorStepperField(value: value, range: range, resetValue: reset, step: step,
                                pointsPerStep: pointsPerStep, format: format,
                                bg: theme.topbarActionBg, text: theme.topbarActionText, radius: theme.buttonRadius)
    }
}

// MARK: - Button

/// Top-bar / dialog button. `active` (a mode that is ON, a selected radio)
/// and the pressed state both paint the ACCENT pair — bg `accentBg`, text
/// and border `accentFg` / `accentBg` — so a press visibly does something.
/// The label gets the effective text colour (custom glyphs need it).
private struct AudioEditorButton<Label: View>: View {
    let enabled: Bool
    let bg: Color
    let text: Color
    let border: Color
    let accentBg: Color
    let accentFg: Color
    var active = false
    let radius: CGFloat
    let height: CGFloat
    let padding: CGFloat
    var minWidth: CGFloat? = nil
    let action: () -> Void
    @ViewBuilder let label: (Color) -> Label

    var body: some View {
        Button(action: action) { EmptyView() }
            .buttonStyle(Style(button: self))
            .opacity(enabled ? 1 : 0.35)
            .disabled(!enabled)
    }

    private struct Style: ButtonStyle {
        let button: AudioEditorButton

        func makeBody(configuration: Configuration) -> some View {
            let lit = button.active || configuration.isPressed
            let text = lit ? button.accentFg : button.text
            button.label(text)
                .foregroundStyle(text)
                .lineLimit(1)
                .fixedSize()
                .allowsHitTesting(false)
                .padding(.horizontal, button.padding)
                .frame(minWidth: button.minWidth)
                .frame(height: button.height)
                .background(lit ? button.accentBg : button.bg)
                .overlay(RoundedRectangle(cornerRadius: button.radius)
                    .strokeBorder(lit ? button.accentBg : button.border, lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: button.radius))
                .contentShape(Rectangle())
        }
    }
}

/// Mono keyboard glyph for the MIDI capture toggle: 3 outlined white keys +
/// 2 filled black keys, square corners. All geometry integral so both
/// separators render at the same subpixel phase (13x11, 1 pt strokes,
/// separators at x = 4 / 8).
private struct AudioEditorKeyboardIcon: View {
    let color: Color

    var body: some View {
        let width: CGFloat = 13
        let height: CGFloat = 11
        let line: CGFloat = 1
        let blackKeyWidth: CGFloat = 2
        let blackKeyHeight: CGFloat = 6
        ZStack(alignment: .topLeading) {
            Rectangle().strokeBorder(color, lineWidth: line)
            ForEach([CGFloat(4), CGFloat(8)], id: \.self) { x in
                Rectangle().fill(color)
                    .frame(width: line, height: height - line * 2)
                    .offset(x: x, y: line)
                Rectangle().fill(color)
                    .frame(width: blackKeyWidth, height: blackKeyHeight)
                    .offset(x: x - (blackKeyWidth - line) / 2, y: line)
            }
        }
        .frame(width: width, height: height)
    }
}

/// Ableton's loop glyph: a rounded rectangle traced as one closed stroke,
/// a filled arrowhead on its bottom edge pointing left (14x11, the edge at
/// y = 8 so the head hangs below it).
private struct AudioEditorLoopIcon: View {
    let color: Color

    var body: some View {
        ZStack {
            Self.loop.stroke(color, style: StrokeStyle(lineWidth: 1.2, lineCap: .butt, lineJoin: .round))
            Self.head.fill(color)
        }
        .frame(width: 14, height: 11)
    }

    private static let loop: Path = {
        let (l, t, r, b, radius): (CGFloat, CGFloat, CGFloat, CGFloat, CGFloat) = (0.6, 0.6, 13.4, 8, 2.5)
        var path = Path()
        path.move(to: CGPoint(x: 8, y: b))
        path.addArc(tangent1End: CGPoint(x: r, y: b), tangent2End: CGPoint(x: r, y: t), radius: radius)
        path.addArc(tangent1End: CGPoint(x: r, y: t), tangent2End: CGPoint(x: l, y: t), radius: radius)
        path.addArc(tangent1End: CGPoint(x: l, y: t), tangent2End: CGPoint(x: l, y: b), radius: radius)
        path.addArc(tangent1End: CGPoint(x: l, y: b), tangent2End: CGPoint(x: r, y: b), radius: radius)
        path.addLine(to: CGPoint(x: 5, y: b))
        return path
    }()

    private static let head: Path = {
        var path = Path()
        path.move(to: CGPoint(x: 4.6, y: 8))
        path.addLine(to: CGPoint(x: 8.6, y: 5.3))
        path.addLine(to: CGPoint(x: 8.6, y: 10.7))
        path.closeSubpath()
        return path
    }()
}

/// Drag-out glyph: an outlined page with a folded corner and a filled
/// pointer arrow over its lower right, the arrow knocking the page's outline
/// out where they overlap (the pointer is drawn on top with a `knockout`
/// halo in the button's background colour). 14x14 design box.
private struct AudioEditorDragIcon: View {
    let color: Color
    var knockout: Color = .clear

    private static let page: Path = {
        var p = Path()
        p.move(to: CGPoint(x: 1.5, y: 1.5))
        p.addLine(to: CGPoint(x: 7.5, y: 1.5))
        p.addLine(to: CGPoint(x: 11, y: 5))
        p.addLine(to: CGPoint(x: 11, y: 12.5))
        p.addLine(to: CGPoint(x: 1.5, y: 12.5))
        p.closeSubpath()
        p.move(to: CGPoint(x: 7.5, y: 1.5))
        p.addLine(to: CGPoint(x: 7.5, y: 5))
        p.addLine(to: CGPoint(x: 11, y: 5))
        return p
    }()

    private static let pointer: Path = {
        var p = Path()
        p.move(to: CGPoint(x: 5.5, y: 5.5))
        p.addLine(to: CGPoint(x: 5.5, y: 14))
        p.addLine(to: CGPoint(x: 7.6, y: 12.1))
        p.addLine(to: CGPoint(x: 9.1, y: 15))
        p.addLine(to: CGPoint(x: 10.6, y: 14.3))
        p.addLine(to: CGPoint(x: 9.1, y: 11.5))
        p.addLine(to: CGPoint(x: 11.8, y: 11.3))
        p.closeSubpath()
        return p
    }()

    var body: some View {
        ZStack {
            Self.page.stroke(color, style: StrokeStyle(lineWidth: 1.2, lineJoin: .miter))
            Self.pointer.stroke(knockout, lineWidth: 2)
            Self.pointer.fill(color)
        }
        // The glyph's ink (page top-left to pointer tip, strokes included)
        // spans x 0.9…12.4 / y 0.9…15.6: recentre that box on the frame,
        // then shrink a touch so it sits inside the 28 pt circle.
        .offset(x: 1.35, y: -0.75)
        .scaleEffect(0.85)
        .frame(width: 14, height: 15)
    }
}

// MARK: - Stepper field (drag up / down `step` per `pointsPerStep`, double-tap = reset)

private struct AudioEditorStepperField: View {
    @Binding var value: Int
    let range: ClosedRange<Int>
    let resetValue: Int
    let step: Int
    let pointsPerStep: CGFloat
    let format: (Int) -> String
    let bg: Color
    let text: Color
    let radius: CGFloat

    @State private var dragStart: Int?
    @State private var lastTap: Date?

    var body: some View {
        // Chevron pinned at the right, the value right-aligned against it:
        // a change of digit count (99 -> 100) must not shift anything.
        HStack(spacing: 6) {
            Text(format(value))
                .font(.system(size: 12, weight: .semibold).monospacedDigit())
                .frame(maxWidth: .infinity, alignment: .trailing)
            Image(systemName: "chevron.up.chevron.down")
                .font(.system(size: 7, weight: .semibold))
                .opacity(0.9)
        }
        .padding(.horizontal, 12)
        .foregroundStyle(text)
        .frame(width: 96, height: 28)
        .background(bg)
        .clipShape(RoundedRectangle(cornerRadius: radius))
        .contentShape(Rectangle())
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { drag in
                    if dragStart == nil { dragStart = value }
                    let next = (dragStart ?? value) + Int((-drag.translation.height / pointsPerStep).rounded()) * step
                    value = min(max(next, range.lowerBound), range.upperBound)
                }
                .onEnded { drag in
                    let moved = dragStart.map { $0 != value } ?? false
                    dragStart = nil
                    guard !moved, hypot(drag.translation.width, drag.translation.height) < 8 else { lastTap = nil; return }
                    let now = Date()
                    if let lastTap, now.timeIntervalSince(lastTap) < 0.35 {
                        self.lastTap = nil
                        value = min(max(resetValue, range.lowerBound), range.upperBound)
                    } else {
                        lastTap = now
                    }
                })
    }
}

// MARK: - Playheads (CALayers: no SwiftUI geometry churn at 30 Hz)

/// Own view: the host's playhead pushes re-render this body only, not the
/// whole editor around it.
private struct AudioEditorPlayheadsOverlay: View {
    @Bindable var model: AudioEditorModel
    let width: CGFloat
    let color: Color

    var body: some View {
        AudioEditorPlayheadLayerView(
            heads: model.playheads.compactMap { head in
                let x = model.x(forFrame: CGFloat(head.frame), width: width)
                guard x >= 0 && x <= width else { return nil }
                return (min(x.rounded(.down), width - 1), color)
            })
    }
}

// MARK: - Spectrum (Spectral mode)

/// Own view: a brush dab (a mask revision) redraws this, not the editor.
private struct AudioEditorSpectrumHost: View {
    @Bindable var model: AudioEditorModel
    let theme: AudioEditorTheme

    var body: some View {
        let v = model.viewport()
        if let state = model.spectral, let mask = model.spectralMask, let analysis = model.spectralAnalysis,
           analysis.stateID == state.id {
            AudioEditorSpectrogramView(analysis: analysis, mask: mask, geometry: state.geometry,
                                       revision: model.spectralRevision, start: Double(v.start), length: Double(v.length))
                .equatable()
        } else {
            theme.waveBg
                .overlay {
                    Text("Analyzing…")
                        .font(.system(size: 11, weight: .medium))
                        .foregroundStyle(theme.infoText)
                }
        }
    }
}

/// The spectrogram picture, rebuilt only when the mask, the view or the
/// analysis changed (`AudioEditorSpectral.image`, one pixel per point).
private struct AudioEditorSpectrogramView: View, Equatable {
    let analysis: AudioEditorSpectral.Analysis
    let mask: AudioEditorSpectral.Mask
    let geometry: AudioEditorSpectral.Geometry
    let revision: Int
    let start: Double
    let length: Double

    static func == (a: Self, b: Self) -> Bool {
        a.analysis === b.analysis && a.mask === b.mask && a.revision == b.revision && a.start == b.start && a.length == b.length
    }

    var body: some View {
        Canvas { context, size in
            guard let image = AudioEditorSpectral.image(analysis: analysis, mask: mask, geometry: geometry,
                                                        startFrame: start, frameLength: length,
                                                        width: Int(size.width.rounded(.up)),
                                                        height: Int(size.height.rounded(.up))) else { return }
            context.draw(Image(decorative: image, scale: 1).interpolation(.medium), in: CGRect(origin: .zero, size: size))
        }
    }
}

/// The brush on the spectrum: its outline, and a faint inner ring where
/// its full strength ends (the soft edge beyond).
private struct AudioEditorBrushOutline: View {
    @Bindable var model: AudioEditorModel

    var body: some View {
        ZStack(alignment: .topLeading) {
            if let p = model.spectralBrushPoint {
                let d = CGFloat(model.spectralBrushSize)
                ZStack {
                    Circle().stroke(Color.black.opacity(0.55), lineWidth: 3)
                    Circle().stroke(Color.white.opacity(0.9), lineWidth: 1)
                    Circle().stroke(Color.white.opacity(0.35), lineWidth: 1)
                        .frame(width: d * AudioEditorSpectral.brushCore, height: d * AudioEditorSpectral.brushCore)
                }
                .frame(width: d, height: d)
                .position(p)
            }
        }
    }
}

private struct AudioEditorPlayheadLayerView {
    let heads: [(x: CGFloat, color: Color)]

    static func apply(_ layers: inout [CALayer], host: CALayer, heads: [(x: CGFloat, color: Color)], height: CGFloat) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        while layers.count < heads.count {
            let layer = CALayer()
            layer.actions = ["position": NSNull(), "bounds": NSNull(), "hidden": NSNull(), "frame": NSNull()]
            host.addSublayer(layer)
            layers.append(layer)
        }
        for (i, layer) in layers.enumerated() {
            if i < heads.count {
                layer.isHidden = false
                layer.backgroundColor = Self.cgColor(heads[i].color)
                layer.frame = CGRect(x: heads[i].x, y: 0, width: 1, height: height)
            } else {
                layer.isHidden = true
            }
        }
        CATransaction.commit()
    }

    private static func cgColor(_ color: Color) -> CGColor {
#if canImport(UIKit)
        UIColor(color).cgColor
#else
        NSColor(color).cgColor
#endif
    }
}

#if canImport(UIKit)
extension AudioEditorPlayheadLayerView: UIViewRepresentable {
    final class Host: UIView {
        var layers: [CALayer] = []
        var heads: [(x: CGFloat, color: Color)] = []
        override func layoutSubviews() {
            super.layoutSubviews()
            AudioEditorPlayheadLayerView.apply(&layers, host: layer, heads: heads, height: bounds.height)
        }
    }

    func makeUIView(context: Context) -> Host {
        let view = Host()
        view.isUserInteractionEnabled = false
        view.backgroundColor = .clear
        return view
    }

    func updateUIView(_ view: Host, context: Context) {
        view.heads = heads
        Self.apply(&view.layers, host: view.layer, heads: heads, height: view.bounds.height)
    }
}
#else
extension AudioEditorPlayheadLayerView: NSViewRepresentable {
    final class Host: NSView {
        var layers: [CALayer] = []
        var heads: [(x: CGFloat, color: Color)] = []
        override var isFlipped: Bool { true }
        override func hitTest(_ point: NSPoint) -> NSView? { nil }
        override func layout() {
            super.layout()
            AudioEditorPlayheadLayerView.apply(&layers, host: layer!, heads: heads, height: bounds.height)
        }
    }

    func makeNSView(context: Context) -> Host {
        let view = Host()
        view.wantsLayer = true
        return view
    }

    func updateNSView(_ view: Host, context: Context) {
        view.heads = heads
        Self.apply(&view.layers, host: view.layer!, heads: heads, height: view.bounds.height)
    }
}
#endif

// MARK: - Pointer bridge

/// Raw pointer events of one area, in that area's points (y down). `cursor`
/// is the resting mouse cursor; `edgeXs` are the x positions that show the
/// horizontal-resize cursor instead (the selection edges).
/// `<-->` for the selection-edge resize chip: a shaft across the rect with
/// a head at each end.
private struct AudioEditorResizeArrow: Shape {
    func path(in r: CGRect) -> Path {
        var p = Path()
        let y = r.midY, head = r.height / 2
        p.move(to: CGPoint(x: r.minX, y: y)); p.addLine(to: CGPoint(x: r.maxX, y: y))
        p.move(to: CGPoint(x: r.minX + head, y: y - head)); p.addLine(to: CGPoint(x: r.minX, y: y))
        p.addLine(to: CGPoint(x: r.minX + head, y: y + head))
        p.move(to: CGPoint(x: r.maxX - head, y: y - head)); p.addLine(to: CGPoint(x: r.maxX, y: y))
        p.addLine(to: CGPoint(x: r.maxX - head, y: y + head))
        return p
    }
}

struct AudioEditorPointerBridge {
    enum Cursor { case arrow, iBeam, zoom, crosshair }

    let cursor: Cursor
    let edgeXs: [CGFloat]
    let onDown: (CGPoint) -> Void
    let onDrag: (CGPoint) -> Void
    let onUp: () -> Void
    /// Touch only: the press is aborted by a second finger; revert its effect.
    var onCancel: () -> Void = {}
    /// Scroll deltas in points: dx pans, dy zooms.
    let onWheel: (CGFloat, CGFloat, CGPoint) -> Void
    /// Pinch scale relative to the gesture start.
    let onMagnify: (CGFloat, CGPoint) -> Void
    let onMagnifyEnd: () -> Void
    var onDoubleClick: (CGPoint) -> Void = { _ in }
    /// Mac: a right press; true = taken (dragged / released through
    /// `onDrag` / `onUp`), false = ignored.
    var onRightDown: (CGPoint) -> Bool = { _ in false }
}

extension View {
    /// Mac only: the area's mouse cursor (resize arrows near `edgeXs`);
    /// `onHover` gets the pointer (nil = it left).
    @ViewBuilder
    func audioEditorCursor(_ cursor: AudioEditorPointerBridge.Cursor, edgeXs: [CGFloat] = [],
                           onHover: ((CGPoint?) -> Void)? = nil) -> some View {
#if canImport(UIKit)
        self
#else
        modifier(AudioEditorCursorModifier(cursor: cursor, edgeXs: edgeXs, onHover: onHover))
#endif
    }
}

#if canImport(UIKit)
/// Touch: one finger = the pointer (click / drag), pinch = zoom, two
/// fingers = scroll.
extension AudioEditorPointerBridge: UIViewRepresentable {
    final class Host: UIView, UIGestureRecognizerDelegate {
        var bridge: AudioEditorPointerBridge?
        private var lastPan: CGPoint?
        private var pressActive = false

        override init(frame: CGRect) {
            super.init(frame: frame)
            backgroundColor = .clear
            isMultipleTouchEnabled = true
            // One finger behaves like the mouse: down on contact (no travel
            // threshold, so the cursor / edge grab react to a plain press),
            // moves follow, up on release.
            let press = UILongPressGestureRecognizer(target: self, action: #selector(onPress(_:)))
            press.minimumPressDuration = 0
            press.allowableMovement = .greatestFiniteMagnitude
            press.numberOfTouchesRequired = 1
            let two = UIPanGestureRecognizer(target: self, action: #selector(twoPan(_:)))
            two.minimumNumberOfTouches = 2
            two.maximumNumberOfTouches = 2
            let pinch = UIPinchGestureRecognizer(target: self, action: #selector(onPinch(_:)))
            let doubleTap = UITapGestureRecognizer(target: self, action: #selector(onDoubleTap(_:)))
            doubleTap.numberOfTapsRequired = 2
            for g in [press, two, pinch, doubleTap] as [UIGestureRecognizer] {
                g.delegate = self
                g.cancelsTouchesInView = false
                addGestureRecognizer(g)
            }
        }

        required init?(coder: NSCoder) { nil }

        @objc private func onDoubleTap(_ g: UITapGestureRecognizer) {
            bridge?.onDoubleClick(g.location(in: self))
        }

        @objc private func onPress(_ g: UILongPressGestureRecognizer) {
            let p = g.location(in: self)
            switch g.state {
            case .began: pressActive = true; bridge?.onDown(p)
            case .changed: if pressActive { bridge?.onDrag(p) }
            case .ended: if pressActive { pressActive = false; bridge?.onUp() }
            case .cancelled, .failed: cancelPress()
            default: break
            }
        }

        /// A second finger arrived: the contact was not a click after all.
        private func cancelPress() {
            guard pressActive else { return }
            pressActive = false
            bridge?.onCancel()
        }

        @objc private func twoPan(_ g: UIPanGestureRecognizer) {
            let p = g.location(in: self)
            switch g.state {
            case .began: cancelPress(); lastPan = p
            case .changed:
                // `location` is the touches' centroid: when one finger lifts
                // first it jumps to the other finger. Ignore that leg.
                guard g.numberOfTouches == 2 else { lastPan = nil; break }
                if let last = lastPan { bridge?.onWheel(p.x - last.x, 0, p) }
                lastPan = p
            default: lastPan = nil
            }
        }

        @objc private func onPinch(_ g: UIPinchGestureRecognizer) {
            switch g.state {
            case .began: cancelPress(); bridge?.onMagnify(g.scale, g.location(in: self))
            case .changed: bridge?.onMagnify(g.scale, g.location(in: self))
            case .ended, .cancelled, .failed: bridge?.onMagnifyEnd()
            default: break
            }
        }

        func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer,
                               shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool {
            !(gestureRecognizer is UIPanGestureRecognizer && other is UIPanGestureRecognizer)
        }
    }

    func makeUIView(context: Context) -> Host {
        let view = Host(frame: .zero)
        view.bridge = self
        return view
    }

    func updateUIView(_ view: Host, context: Context) { view.bridge = self }
}
#else
extension AudioEditorPointerBridge: NSViewRepresentable {
    final class Host: NSView {
        var bridge: AudioEditorPointerBridge?
        private var dragging = false
        private var magnifyScale: CGFloat = 1

        override var isFlipped: Bool { true }
        // First click in an unfocused editor window acts (like the knobs).
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        /// AppKit has no magnifier cursor: the SF Symbol, white with a dark
        /// outline so it reads on any ruler colour.
        static let zoomCursor: NSCursor = {
            let size = CGSize(width: 18, height: 18)
            let image = NSImage(size: size, flipped: false) { rect in
                guard let symbol = NSImage(systemSymbolName: "magnifyingglass", accessibilityDescription: nil)?
                    .withSymbolConfiguration(.init(pointSize: 13, weight: .bold)) else { return false }
                let inset = rect.insetBy(dx: 1.5, dy: 1.5)
                let outline = symbol.tinted(.black)
                for dx in [-1.0, 1.0] {
                    for dy in [-1.0, 1.0] {
                        outline.draw(in: inset.offsetBy(dx: dx, dy: dy), from: .zero, operation: .sourceOver, fraction: 0.85)
                    }
                }
                symbol.tinted(.white).draw(in: inset, from: .zero, operation: .sourceOver, fraction: 1)
                return true
            }
            return NSCursor(image: image, hotSpot: NSPoint(x: 8, y: 8))
        }()

        override func mouseDown(with event: NSEvent) {
            let point = convert(event.locationInWindow, from: nil)
            if event.clickCount == 2 {
                dragging = false
                bridge?.onDoubleClick(point)
                return
            }
            dragging = true
            bridge?.onDown(point)
        }

        override func mouseDragged(with event: NSEvent) {
            guard dragging else { return }
            bridge?.onDrag(convert(event.locationInWindow, from: nil))
        }

        override func mouseUp(with event: NSEvent) {
            guard dragging else { return }
            dragging = false
            bridge?.onUp()
        }

        override func rightMouseDown(with event: NSEvent) {
            guard let bridge, bridge.onRightDown(convert(event.locationInWindow, from: nil)) else {
                super.rightMouseDown(with: event)
                return
            }
            dragging = true
        }

        override func rightMouseDragged(with event: NSEvent) {
            guard dragging else { return }
            bridge?.onDrag(convert(event.locationInWindow, from: nil))
        }

        override func rightMouseUp(with event: NSEvent) {
            guard dragging else { return }
            dragging = false
            bridge?.onUp()
        }

        /// Precise scrolls (trackpad, Magic Mouse): an axis acts only once its
        /// gesture moved past `scrollDeadZone` points, so a finger brushing the
        /// surface during a click or a drag neither zooms nor pans. Then the
        /// held part goes through at once (no motion lost) and the rest as it comes.
        static let scrollDeadZone: CGFloat = 3
        private struct ScrollGate {
            var held: CGFloat = 0, open = false
            mutating func pass(_ delta: CGFloat) -> CGFloat {
                if open { return delta }
                held += delta
                guard abs(held) > Host.scrollDeadZone else { return 0 }
                open = true
                return held
            }
        }
        private var gateX = ScrollGate(), gateY = ScrollGate()

        override func scrollWheel(with event: NSEvent) {
            var dx = event.scrollingDeltaX, dy = event.oxoDeviceDeltaY
            // Momentum events (no phase) carry on their gesture's gate.
            if event.hasPreciseScrollingDeltas, !event.phase.isEmpty || !event.momentumPhase.isEmpty {
                if event.phase.contains(.began) || event.phase.contains(.mayBegin) { gateX = .init(); gateY = .init() }
                dx = gateX.pass(dx)
                dy = gateY.pass(dy)
            }
            guard dx != 0 || dy != 0 else { return }
            bridge?.onWheel(dx, dy, convert(event.locationInWindow, from: nil))
        }

        override func magnify(with event: NSEvent) {
            switch event.phase {
            case .began:
                magnifyScale = 1
                fallthrough
            case .changed:
                magnifyScale *= (1 + event.magnification)
                bridge?.onMagnify(magnifyScale, convert(event.locationInWindow, from: nil))
            case .ended, .cancelled:
                bridge?.onMagnifyEnd()
            default:
                break
            }
        }
    }

    func makeNSView(context: Context) -> Host {
        let view = Host(frame: .zero)
        view.bridge = self
        return view
    }

    func updateNSView(_ view: Host, context: Context) { view.bridge = self }
}

private final class AudioEditorCursorBox {
    let id = UUID()
    var cursor: AudioEditorPointerBridge.Cursor = .arrow
    var edgeXs: [CGFloat] = []
    var onHover: ((CGPoint?) -> Void)?
    var globalRect: CGRect = .zero
    var layer = 0

    func resolvedCursor(at point: CGPoint) -> NSCursor {
        if edgeXs.contains(where: { abs($0 - point.x) <= AudioEditorModel.edgeGrabWidth }) {
            return .resizeLeftRight
        }
        switch cursor {
        case .arrow: return .arrow
        case .iBeam: return .iBeam
        case .zoom: return AudioEditorPointerBridge.Host.zoomCursor
        case .crosshair: return .crosshair
        }
    }
}

/// Mouse cursor of one area, routed through the root pointer tracker
/// (`OxoTooltipCenter` cursor zones) so it follows `scaleEffect` AND keeps
/// working even if the host window's NSTrackingAreas drop out; falls back to
/// SwiftUI's hover when no tooltip host is present.
struct AudioEditorCursorModifier: ViewModifier {
    let cursor: AudioEditorPointerBridge.Cursor
    let edgeXs: [CGFloat]
    let onHover: ((CGPoint?) -> Void)?
    @Environment(\.oxoTooltipCenter) private var center
    @Environment(\.oxoWheelLayer) private var layer
    @State private var box = AudioEditorCursorBox()

    func body(content: Content) -> some View {
        let _ = {
            box.cursor = cursor
            box.edgeXs = edgeXs
            box.onHover = onHover
            box.layer = layer
        }()
        if let center {
            content
                .onGeometryChange(for: CGRect.self) { $0.frame(in: .global) } action: { rect in
                    box.globalRect = rect
                    register(in: center)
                }
                .onAppear {
                    if box.globalRect != .zero { register(in: center) }
                }
                .onDisappear {
                    center.removeCursorZone(owner: box.id)
                    box.onHover?(nil)
                }
        } else {
            content.onContinuousHover(coordinateSpace: .local) { phase in
                switch phase {
                case .active(let point):
                    box.onHover?(point)
                    box.resolvedCursor(at: point).set()
                case .ended:
                    box.onHover?(nil)
                    NSCursor.arrow.set()
                }
            }
        }
    }

    private func register(in center: OxoTooltipCenter) {
        let box = self.box
        center.updateCursorZone(owner: box.id, globalRect: box.globalRect, layer: box.layer,
                                onMove: { point in
                                    box.onHover?(point)
                                    return box.resolvedCursor(at: point)
                                },
                                onExit: {
                                    box.onHover?(nil)
                                })
    }
}

// MARK: - Drag-out source (macOS)

/// One drag = one session: a REAL file, offered as `.fileURL` plus the legacy
/// `NSFilenamesPboardType`, both produced LAZILY (`.promised` writing option):
/// the WAV is written to the persistent folder the first time a target asks
/// (every host tested — Finder, Live, Logic, Cubase — reads the URL once, on
/// hover, to validate it); a drag that dies in the void writes nothing.
/// File promises were tried and dropped (2026-09): Live and Cubase refuse a
/// pasteboard that carries promise types, Logic takes the promise but files
/// it under /var/folders and loses it after a relaunch; only Finder handles
/// them properly. Hosts reference the dropped file IN PLACE (Live until
/// "Collect All and Save"), so the folder is NEVER swept by us; identical
/// bytes reuse the same file (a Finder drop leaves a duplicate there, the
/// accepted price).
private final class AudioEditorDragSession: NSObject, NSPasteboardWriting {
    private static let legacyFilenames = NSPasteboard.PasteboardType("NSFilenamesPboardType")

    private let export: AudioEditorDragExport
    private var realFileURL: URL?

    init(export: AudioEditorDragExport) {
        self.export = export
        super.init()
    }

    func writableTypes(for pasteboard: NSPasteboard) -> [NSPasteboard.PasteboardType] {
        [.fileURL, Self.legacyFilenames]
    }

    func writingOptions(forType type: NSPasteboard.PasteboardType,
                        pasteboard: NSPasteboard) -> NSPasteboard.WritingOptions {
        .promised
    }

    func pasteboardPropertyList(forType type: NSPasteboard.PasteboardType) -> Any? {
        switch type {
        case .fileURL: return (persistentFileURL() as NSURL?)?.pasteboardPropertyList(forType: type)
        case Self.legacyFilenames: return persistentFileURL().map { [$0.path] }
        default: return nil
        }
    }

    /// Written once per session, on the first request of either type.
    private func persistentFileURL() -> URL? {
        if let realFileURL { return realFileURL }
        guard let folder = export.persistentFolder else { return nil }
        do {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            realFileURL = try Self.write(export.data, named: export.fileName, into: folder)
        } catch {
            realFileURL = nil
        }
        return realFileURL
    }

    /// "name.wav", then "name 2.wav", ...; an existing byte-identical file
    /// is reused (same buffer dragged twice = one file).
    private static func write(_ data: Data, named name: String, into folder: URL) throws -> URL {
        let stem = (name as NSString).deletingPathExtension
        let ext = (name as NSString).pathExtension
        for n in 1...999 {
            let url = folder.appendingPathComponent(n == 1 ? name : "\(stem) \(n).\(ext)")
            if !FileManager.default.fileExists(atPath: url.path) {
                try data.write(to: url, options: .atomic)
                return url
            }
            if let existing = try? Data(contentsOf: url, options: .mappedIfSafe), existing == data { return url }
        }
        throw CocoaError(.fileWriteFileExists)
    }
}

/// The drag handle's dragging source: a drop target of the same window
/// recognises the editor's own selection by it (OXO DRUMS: it lands on
/// another pad, never back on the editor).
protocol AudioEditorDragSourceView: NSView {}

/// The transparent AppKit view over the drag handle: a press that moves
/// ≥ 3 pt starts the drag (`beginDraggingSession`) with a WAV file icon.
private struct AudioEditorDragSource: NSViewRepresentable {
    let model: AudioEditorModel
    let enabled: Bool

    final class Host: NSView, NSDraggingSource, AudioEditorDragSourceView {
        weak var model: AudioEditorModel?
        var enabled = false
        private var pressOrigin: CGPoint?
        private var session: AudioEditorDragSession?

        override var isFlipped: Bool { true }
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        override func mouseDown(with event: NSEvent) {
            pressOrigin = enabled ? convert(event.locationInWindow, from: nil) : nil
        }

        override func mouseDragged(with event: NSEvent) {
            guard let origin = pressOrigin else { return }
            let point = convert(event.locationInWindow, from: nil)
            guard hypot(point.x - origin.x, point.y - origin.y) >= 3 else { return }
            pressOrigin = nil
            guard let export = model?.dragExport() else { return }
            let session = AudioEditorDragSession(export: export)
            self.session = session
            let item = NSDraggingItem(pasteboardWriter: session)
            let iconSize: CGFloat = 32
            item.setDraggingFrame(NSRect(x: point.x - iconSize / 2, y: point.y - iconSize / 2,
                                         width: iconSize, height: iconSize),
                                  contents: NSWorkspace.shared.icon(for: .wav))
            beginDraggingSession(with: [item], event: event, source: self)
        }

        override func mouseUp(with event: NSEvent) { pressOrigin = nil }

        func draggingSession(_ session: NSDraggingSession, sourceOperationMaskFor context: NSDraggingContext) -> NSDragOperation {
            .copy
        }

        func draggingSession(_ session: NSDraggingSession, endedAt screenPoint: NSPoint, operation: NSDragOperation) {
            self.session = nil
        }
    }

    func makeNSView(context: Context) -> Host {
        let view = Host(frame: .zero)
        view.model = model
        view.enabled = enabled
        return view
    }

    func updateNSView(_ view: Host, context: Context) {
        view.model = model
        view.enabled = enabled
    }
}

extension NSImage {
    /// The image's alpha filled with `color` (template-style tint).
    func tinted(_ color: NSColor) -> NSImage {
        NSImage(size: size, flipped: false) { rect in
            self.draw(in: rect)
            color.set()
            rect.fill(using: .sourceAtop)
            return true
        }
    }
}
#endif
