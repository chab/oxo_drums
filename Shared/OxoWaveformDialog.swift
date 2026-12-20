import SwiftUI
#if canImport(UIKit)
import UIKit
#else
import AppKit
#endif

struct OxoWaveformDialogHost: View {
    @Bindable var store: SampleStore
    @StateObject private var keyboard = OxoKeyboardObserver()

    var body: some View {
        GeometryReader { proxy in
            let dialogHeight = OxoTheme.appSize.height * 0.9
            let offsetY = OxoDialogVerticalPlacement.centerOffset(
                availableHeight: proxy.size.height,
                dialogHeight: dialogHeight,
                keyboardHeight: keyboard.height)
            ZStack {
                Color.black.opacity(0.8)
                    .ignoresSafeArea()
                    .onTapGesture { store.closeWaveformDialog() }
                OxoWaveformDialog(store: store)
                    .offset(y: offsetY)
            }
        }
        // SAMPLE-ERA: fills the dialog layer (the visible viewport), which the
        // drums root sizes — a fixed canvas frame would ignore the window.
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .transition(.opacity)
        .animation(.easeOut(duration: 0.2), value: keyboard.height)
    }
}

/// Shared chrome for every button of the waveform dialog: the flat close-button
/// look, lit in the accent colour while the finger is down so a destructive
/// action always shows it fired.
private struct WaveformButtonStyle: ButtonStyle {
    var minWidth: CGFloat = 0
    var height: CGFloat = 30
    var horizontalPadding: CGFloat = 14

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .foregroundStyle(configuration.isPressed ? Color(hex: 0x101012) : Color(hex: 0x7F8592))
            .padding(.horizontal, horizontalPadding)
            .frame(minWidth: minWidth, minHeight: height)
            .background(configuration.isPressed ? OxoTheme.beige : Color(hex: 0x1D1F27))
            .clipShape(RoundedRectangle(cornerRadius: 3))
    }
}

private struct WaveformPlayButton: View {
    let isPlaying: Bool
    let height: CGFloat
    let onPress: () -> Void
    let onRelease: () -> Void

    @State private var pressed = false

    var body: some View {
        VStack(spacing: 3) {
            Text("▶")
                .font(.system(size: 15, weight: .bold))
            Text("PLAY")
                .font(.system(size: 10.0, weight: .bold))
                .kerning(0.8)
        }
            .foregroundStyle(isPlaying ? Color(hex: 0x101012) : Color(hex: 0x7F8592))
            .padding(.horizontal, 14)
            .frame(minWidth: 78, minHeight: height)
            .background(isPlaying ? OxoTheme.beige : Color(hex: 0x1D1F27))
            .clipShape(RoundedRectangle(cornerRadius: 3))
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { _ in
                        guard !pressed else { return }
                        pressed = true
                        onPress()
                    }
                    .onEnded { _ in
                        guard pressed else { return }
                        pressed = false
                        onRelease()
                    }
            )
            .onDisappear {
                if pressed {
                    pressed = false
                    onRelease()
                }
            }
    }
}

/// GAIN field (drag up/down in 1 dB steps, double-tap resets to 0). Internal:
/// Oxo Drums places it on the panel next to TRIM.
struct WaveformGainField: View {
    let value: Int
    var labelWidth: CGFloat? = nil
    var showsLabel = true
    var fieldHeight: CGFloat = 30
    var cornerRadius: CGFloat = 6
    /// Panel placement: same chrome as the Mono / Trim buttons beside it
    /// (WaveStripButtonStyle fill + text, no border) and fills the placed rect.
    var stripStyle = false
    /// Stepper semantics: drag steps `value` through `range`, double-tap
    /// jumps to `resetValue`, `text` renders it. Defaults = the dB gain.
    var range: ClosedRange<Int> = -12...12
    var resetValue = 0
    var text: (Int) -> String = { String(format: "%+d dB", $0) }
    var iconSystemName: String? = nil
    /// Strip style only: lit state (single cycle ≠ OFF) — fill + text colours
    /// replace the button chrome.
    var activeTint: (fill: Color, text: Color)? = nil
    var onDragBegan: (() -> Void)? = nil
    var onDragDelta: ((Int) -> Void)? = nil
    var onDragEnded: (() -> Void)? = nil
    var onDoubleTapReset: (() -> Void)? = nil
    let onCommit: (Int) -> Void

    @Environment(\.oxoTheme) private var theme
    @State private var dragStartValue: Int?
    @State private var transactionActive = false
    @State private var lastTapEndTime: Date?

    private let pixelsPerStep: CGFloat = 10

    private var lit: (fill: Color, text: Color)? { stripStyle ? activeTint : nil }
    private var fillColor: Color { lit?.fill ?? (stripStyle ? theme.color(.buttonBg) : Color(hex: 0x0E1013)) }
    private var textColor: Color {
        lit?.text ?? (stripStyle
                      ? theme.color(.buttonText)
                      : Color(red: 219 / 255, green: 223 / 255, blue: 230 / 255).opacity(0.9))
    }
    private var chevronColor: Color { lit?.text ?? (stripStyle ? theme.color(.buttonText) : Color(hex: 0x6D7480)) }

    var body: some View {
        HStack(spacing: 12) {
            if showsLabel {
                Text("GAIN")
                    .font(.system(size: 10.2, weight: .bold))
                    .kerning(0.8)
                    .foregroundStyle(Color(red: 188 / 255, green: 194 / 255, blue: 203 / 255).opacity(0.85))
                    .frame(width: labelWidth, alignment: .leading)
            }

            HStack(spacing: 6) {
                if let iconSystemName {
                    Image(systemName: iconSystemName)
                        .font(.system(size: 9, weight: .semibold))
                        .foregroundStyle(chevronColor)
                }
                Text(text(value))
                    .font(stripStyle
                          ? .system(size: 10, weight: .semibold).monospacedDigit()
                          : .system(size: 11.8, weight: .regular).monospacedDigit())
                    .foregroundStyle(textColor)
                    .lineLimit(1)
                Image(systemName: "chevron.up.chevron.down")
                    .font(.system(size: 7.0, weight: .semibold))
                    .foregroundStyle(chevronColor)
                    .opacity(0.9)
            }
            .frame(width: stripStyle ? nil : 96, height: fieldHeight)
            .frame(maxWidth: stripStyle ? .infinity : nil)
            .background(fillColor)
            .overlay(
                RoundedRectangle(cornerRadius: cornerRadius)
                    .strokeBorder(Color(red: 99 / 255, green: 109 / 255, blue: 120 / 255).opacity(stripStyle ? 0 : 0.3),
                                  lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: cornerRadius))
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { drag in
                        if dragStartValue == nil {
                            dragStartValue = value
                        }
                        let start = dragStartValue ?? value
                        let delta = Int((-drag.translation.height / pixelsPerStep).rounded())
                        let target = (start + delta).clamped(to: range)
                        if !transactionActive {
                            guard target != start else { return }
                            transactionActive = true
                            onDragBegan?()
                        }
                        if target != value {
                            onDragDelta?(target - start)
                            onCommit(target)
                        }
                    }
                    .onEnded { drag in
                        dragStartValue = nil
                        if transactionActive {
                            transactionActive = false
                            lastTapEndTime = nil
                            onDragEnded?()
                            return
                        }

                        let translation = hypot(drag.translation.width, drag.translation.height)
                        guard translation < 8 else {
                            lastTapEndTime = nil
                            return
                        }

                        let now = Date()
                        if let lastTapEndTime, now.timeIntervalSince(lastTapEndTime) < 0.35 {
                            self.lastTapEndTime = nil
                            if let onDoubleTapReset {
                                onDoubleTapReset()
                            } else {
                                guard value != resetValue else { return }
                                onCommit(resetValue)
                            }
                        } else {
                            lastTapEndTime = now
                        }
                    }
            )
        }
    }
}

private struct WaveformFileNameField: View {
    let value: String
    let onCommit: (String) -> Void

    @State private var draft = ""
    @State private var previousName = ""
    @FocusState private var isFocused: Bool

    var body: some View {
        HStack(spacing: 12) {
            Text("NAME")
                .font(.system(size: 10.2, weight: .bold))
                .kerning(0.8)
                .foregroundStyle(Color(red: 188 / 255, green: 194 / 255, blue: 203 / 255).opacity(0.85))

            ZStack(alignment: .trailing) {
                TextField("sample", text: $draft)
                    .textFieldStyle(.plain)
                    .font(.system(size: 11.6, weight: .regular))
                    .foregroundStyle(Color(red: 219 / 255, green: 223 / 255, blue: 230 / 255).opacity(0.9))
#if !canImport(UIKit)
                    // AppKit field editor draws ~1 px higher than the idle
                    // NSTextField text in this custom styled box; nudge the
                    // focused state down to keep a stable baseline.
                    .offset(y: isFocused ? 1 : 0)
#endif
#if canImport(UIKit)
                    .textInputAutocapitalization(.never)
#endif
                    .autocorrectionDisabled(true)
                    .submitLabel(.done)
                    .padding(.leading, 8)
                    .padding(.trailing, 26)
                    .focused($isFocused)
                    .onChange(of: draft) {
                        commitDraft()
                    }
                    .onSubmit {
                        commitDraft()
                    }
                    .onChange(of: isFocused) {
                        if !isFocused {
                            commitDraft()
                        }
                    }

                if !draft.isEmpty {
                    Button(action: {
                        draft = ""
                        isFocused = true
                    }) {
                        Image(systemName: "xmark.circle.fill")
                            .font(.system(size: 14, weight: .semibold))
                            .foregroundStyle(Color(red: 128 / 255, green: 136 / 255, blue: 147 / 255).opacity(0.78))
                    }
                    .buttonStyle(.plain)
                    .padding(.trailing, 7)
                }
            }
            .frame(width: 188, height: 30)
            .background(Color(hex: 0x0E1013))
            .overlay(
                RoundedRectangle(cornerRadius: 6)
                    .strokeBorder(Color(red: 99 / 255, green: 109 / 255, blue: 120 / 255).opacity(0.3), lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 6))
        }
        .onAppear {
            draft = value
            previousName = value
        }
        .onChange(of: value) {
            previousName = value
            if !isFocused {
                draft = value
            }
        }
    }

    private func commitDraft() {
        let next = draft.isEmpty ? previousName : draft
        guard next != value else { return }
        onCommit(next)
    }
}

private struct WaveformInfoField: Identifiable {
    let label: String
    let value: String
    var id: String { label }
}

/// OXO SIMPLE: the dialog's waveform editor (gutter with START/END arrows and
/// ghosts, pinch/pan/wheel zoom, playhead) plus its info line, placed
/// directly on the panel. Same view, same state, no dialog chrome.
struct OxoInlineWaveform: View {
    @Bindable var store: SampleStore
    /// Total height: marker gutter + wave.
    let waveformHeight: CGFloat

    var body: some View {
        OxoWaveformDialog(store: store, inline: true, inlineWaveformHeight: waveformHeight)
            .coordinateSpace(name: OxoWaveformDialog.blockSpace)
    }
}

private struct OxoWaveformDialog: View {
    @Bindable var store: SampleStore
    var inline = false
    var inlineWaveformHeight: CGFloat = 124

    @Environment(\.oxoTheme) private var theme
    @Environment(\.drumsSampleZoneLeadingInset) private var sampleZoneInset
    @Environment(\.drumsSampleZoneTopInset) private var sampleZoneTopInset
    /// The inline strip's own space (= `OxoL.Wave.block`), so the layer chip
    /// can report where it sits for its menu.
    static let blockSpace = "OxoWaveBlockSpace"
    @State private var layerChipFrame: CGRect = .zero

    private enum Handle {
        case start
        case end
    }

    @State private var draggingHandle: Handle?
    @State private var multiTrimAnchor: (sample: Int, totalLength: Int)?
    @State private var draggingGhostHandle: Handle?
    // Finger-to-line distance captured when a marker is grabbed, applied for
    // the whole drag: with a grab zone wider than the arrow, positioning the
    // marker at the raw finger x would make it jump on touch.
    @State private var dragGrabOffsetX: CGFloat = 0
    @State private var gutterPressMissed = false
    @State private var waveformSamples: [Float] = []
    @State private var waveformSamplesRight: [Float] = [] // stereo only
    @State private var waveformSampleRate = 0
    @State private var waveformSourceKey = ""
    @State private var waveformLoadTask: Task<Void, Never>?
    @State private var waveformZoom: CGFloat = 1
    @State private var pinchStartZoom: CGFloat?
    @State private var pinchAnchorSample: CGFloat?
    @State private var panStartZoom: CGFloat?
    @State private var panAnchorSample: CGFloat?
    @State private var panAnchorY: CGFloat?
    @State private var panTouchCount: Int?
    @State private var waveformCenterSample: CGFloat = 0
    // MONITOR is only interesting while auditioning: it appears with PLAY and
    // fades out shortly after the preview stops.
    @State private var monitorVisible = false
    @State private var monitorHideToken = 0

    private static let monitorLingerDelay: TimeInterval = 3
    private static let monitorFadeDuration: TimeInterval = 0.5

    private static let controlRowHeight: CGFloat = 30
    private static let controlRowSpacing: CGFloat = 13
    private static let controlColumnSpacing: CGFloat = 12
    // Width of the leading label column (GAIN / RESAMPLE), sized on the widest
    // of the two so both rows start their first control on the same x.
    private static let controlLabelWidth: CGFloat = 70
    private static let waveformGutter: CGFloat = 18
    /// Corner radius of the display (everything under the gutter).
    private static let displayCornerRadius: CGFloat = 3
    private static let waveformHeight: CGFloat = 124
    private static let markerWidth: CGFloat = 18
    // Grab zone in the gutter, wider than the drawn 18pt arrow. Its LAYOUT
    // size is folded back to markerWidth (negative padding) so the marker
    // ZStack — which sizes on its largest child — is not widened, which would
    // shift the drawn line off the true bounds position.
    private static let markerHitWidth: CGFloat = 44
    // Zoom is capped by what is worth looking at, not by a flat factor: the
    // deepest view shows this many samples across the viewport.
    private static let waveformMinVisibleSamples: CGFloat = 16
    // One-finger vertical drag: points of travel that double (down) or halve (up) the zoom.
    private static let waveformDragZoomPointsPerDouble: CGFloat = 64
    private static let waveformDragZoomDeadzone: CGFloat = 10
    // Mouse/trackpad wheel: points of vertical scroll to double/halve zoom.
    private static let waveformWheelZoomPointsPerDouble: CGFloat = 240
    // Fallback only: the decoded rate of the edited blob (waveformSampleRate)
    // drives the playhead, since LOFI resampling changes it.
    private static let waveformAuditionFileSampleRate: Double = 44100
    // START / END / LOOP play points: thin dim lines with a letter, read-only
    // (the knobs move them), drawn inside the wave area only. Colours come
    // from the theme (`wave_play_points`, `wave_voice_playhead`).
    private static let playPointLineOpacity: Double = 0.3
    private static let playPointLabelOpacity: Double = 0.5
    // Loop X-FADE ramps (see crossfadeRamp): a touch dimmer than the lines.
    private static let crossfadeRampOpacity: Double = 0.25

    /// Absolute sample positions of the three play points, mirroring the
    /// engine's TranslatePosition (SlotRegion.hpp): trim start + round(pm /
    /// 1000 * usable) + fine offset, clamped into the usable portion.
    private var playPoints: (start: CGFloat, end: CGFloat, loop: CGFloat) {
        let slot = store.selectedSlot
        let b = bounds
        let usable = Double(b.end - b.start)
        func translate(_ pm: Int, _ offset: Int) -> CGFloat {
            let position = Double(b.start) + (Double(pm) / 1000.0 * usable).rounded() + Double(offset)
            return CGFloat(min(max(position, Double(b.start)), Double(b.end)))
        }
        return (
            translate(slot.sampleStartPm, slot.sampleStartOffsetSmpl),
            translate(slot.sampleEndPm, slot.sampleEndOffsetSmpl),
            translate(slot.sampleLoopPm, slot.sampleLoopOffsetSmpl))
    }

    /// Loop X-FADE geometry, mirroring the engine's ResolvePlayRegion
    /// (SlotRegion.hpp): the fade length wanted by the knob (min(perc ×
    /// playable, loop / 2)) and, for each side of the seam, how much of it
    /// the FILE can actually feed — `before` = material ahead of loopMin,
    /// `after` = material past loopMax. Which side the engine blends on is
    /// deliberately NOT shown (too subtle for users). nil = no fade.
    private var loopCrossfade: (before: CGFloat, after: CGFloat, loopMin: CGFloat, loopMax: CGFloat)? {
        let slot = store.selectedSlot
        guard slot.loopMode != .off, slot.loopCrossfadePerc > 0 else { return nil }
        let points = playPoints
        let loopMin = min(points.loop, points.end)
        let loopMax = max(points.loop, points.end)
        let loopLen = loopMax - loopMin
        guard loopLen > 0 else { return nil }
        let wanted = min(CGFloat(slot.loopCrossfadePerc) / 100 * abs(points.end - points.start), loopLen / 2)
        let beforeAvailable = max(loopMin, 0)
        let afterAvailable = max(CGFloat(bounds.totalLength) - loopMax, 0)
        return (min(wanted, beforeAvailable), min(wanted, afterAvailable), loopMin, loopMax)
    }

    private var bounds: (totalLength: Int, start: Int, end: Int) {
        store.selectedSlotWaveformBounds()
    }

    private var titleText: String {
        let base = "SAMPLE \(store.selectedSlotIndex + 1)"
        let fileName = store.selectedSlot.cosmeticFileName
        return fileName.isEmpty ? base : "\(base) : \(fileName)"
    }

    // Sample counts describe the USABLE portion (the trim markers); `size` is
    // the embedded blob as it sits in the preset, so LOFI/trim edits move it.
    private var infoFields: [WaveformInfoField] {
        var fields = [
            WaveformInfoField(label: "start", value: "\(bounds.start)"),
            WaveformInfoField(label: "end", value: "\(bounds.end)"),
            WaveformInfoField(label: "length", value: "\(max(bounds.end - bounds.start, 0))"),
            WaveformInfoField(label: "total", value: "\(bounds.totalLength)"),
        ]
        if waveformSampleRate > 0 {
            fields.append(WaveformInfoField(label: "samplerate", value: "\(waveformSampleRate) Hz"))
        }
        let bytes = store.selectedSlot.sampleData?.count ?? 0
        fields.append(WaveformInfoField(label: "size", value: SampleStore.formattedByteSize(bytes)))
        return fields
    }

    private var waveformGainLinear: CGFloat {
        let db = Double(store.selectedSlot.sampleGainDb.clamped(to: -12...12))
        return CGFloat(pow(10.0, db / 20.0))
    }

    private var currentWaveformSourceKey: String {
        "\(store.selectedSlotIndex)|\(store.selectedSlot.sampleID)|\(store.selectedSlot.sampleLengthSmpl)"
    }

    private var auditionStartDate: Date? {
        store.waveformAuditionStartedAt
    }

    private var auditionSpanSamples: CGFloat {
        CGFloat(max(bounds.end - bounds.start, 0))
    }

    var body: some View {
        Group {
            if inline {
                inlineContent
            } else {
                dialogContent
            }
        }
        .onAppear {
            resetWaveformView()
            scheduleWaveformLoad(force: true)
        }
        .onChange(of: currentWaveformSourceKey) {
            resetWaveformView()
            scheduleWaveformLoad(force: false)
        }
        .onDisappear {
            store.endWaveformAudition()
            waveformLoadTask?.cancel()
            waveformLoadTask = nil
        }
    }

    private var dialogContent: some View {
        VStack(spacing: 6) {
            header
            bodyContent
        }
        .padding(8)
        .frame(width: OxoTheme.appSize.width * 0.8, height: OxoTheme.appSize.height * 0.9)
        .background(Color(hex: 0x141518))
        .overlay(
            RoundedRectangle(cornerRadius: 4)
                .strokeBorder(Color(red: 124 / 255, green: 132 / 255, blue: 144 / 255).opacity(0.4), lineWidth: 1))
        .clipShape(RoundedRectangle(cornerRadius: 4))
        .shadow(color: .black.opacity(0.5), radius: 18, y: 10)
    }

    /// Panel placement: the wave block fills the width it is given; the info
    /// line hangs under it exactly as in the dialog, with the file name on
    /// the left (the dialog shows it in its title).
    private var inlineContent: some View {
        VStack(spacing: 0) {
            waveformArea
            infoRow(leading: store.selectedSlot.cosmeticFileName)
        }
    }

    private var waveformAreaHeight: CGFloat {
        inline ? inlineWaveformHeight : Self.waveformHeight
    }

    private func infoRow(leading: String? = nil) -> some View {
        HStack(spacing: 12) {
            if let leading, !leading.isEmpty {
                // Click = rename (the dialog editor has a NAME field, the
                // inline strip has only this label).
                Button(action: { store.requestRenameSelectedSample() }) {
                    Text(leading)
                        .foregroundStyle(theme.color(.waveSampleName))
                        .contentShape(Rectangle().inset(by: -3))
                }
                .buttonStyle(.plain)
                layerControls
            }
            // The fields as CATextLayers packed right (see `OxoLayerTextRow`):
            // a trim move rewrites them, and SwiftUI Texts re-laying out
            // reset Live's cursor. Fills the rest of the row, fixed height.
            OxoLayerTextRow(
                segments: infoFields.flatMap { field in
                    [OxoLayerTextRow.Segment(text: field.label, color: theme.color(.waveInfoLabel), gapBefore: 12),
                     OxoLayerTextRow.Segment(text: field.value, color: theme.color(.waveInfoValue), gapBefore: 4)]
                },
                font: Self.infoFont, kerning: 0.35)
                .frame(maxWidth: .infinity)
                .frame(height: OxoLayerTextRow.lineHeight(Self.infoFont))
        }
        .font(.system(size: 8.6, weight: .medium).monospacedDigit())
        .kerning(0.35)
        .lineLimit(1)
        .padding(.top, 3)
    }

    /// ROUND-ROBIN layers (see SampleStore.sampleLayerNames): `n/N ▾` opens
    /// the layer menu (the visible one = the waveform), `+` adds one (Simple
    /// only — SimpleFeatures), `-` removes the visible layer. `+` always
    /// comes first so it never moves; the pair sits tighter than the row.
    /// Nothing shows on a single-sample slot but the `+`.
    @ViewBuilder
    private var layerControls: some View {
        let count = store.sampleLayerNames.count
        let disabled = store.isMultiPadEditing
        if count > 1 {
            layerChip("\(store.visibleSampleLayer + 1)/\(count) \u{25BE}") { openLayerMenu() }
                .opacity(disabled ? 0.35 : 1)
                .allowsHitTesting(!disabled)
                .background(GeometryReader { proxy in
                    Color.clear.preference(key: LayerChipFrameKey.self, value: proxy.frame(in: .named(Self.blockSpace)))
                })
                .onPreferenceChange(LayerChipFrameKey.self) { layerChipFrame = $0 }
        }
        HStack(spacing: 5) {
            if SimpleFeatures.showsSampleLayerAddButton, count < 8 {
                layerSymbolChip("plus") { store.hostedAddSampleLayer?() }
            }
            if count > 1 {
                layerSymbolChip("minus") { store.hostedRemoveSampleLayer?() }
            }
        }
        .opacity(disabled ? 0.35 : 1)
        .allowsHitTesting(!disabled)
    }

    private func layerChip(_ title: String, action: @escaping () -> Void) -> some View {
        layerChipButton(action: action) {
            Text(title)
                .font(.system(size: 8.6, weight: .semibold).monospacedDigit())
                .padding(.horizontal, 4)
                .frame(height: 12)
        }
    }

    /// `+` / `-` as SF Symbols in a square chip: text glyphs sit off-centre
    /// (side bearings + baseline), a symbol image centres exactly.
    private func layerSymbolChip(_ symbol: String, action: @escaping () -> Void) -> some View {
        layerChipButton(action: action) {
            Image(systemName: symbol)
                .font(.system(size: 7, weight: .bold))
                .frame(width: 14, height: 12)
        }
    }

    private func layerChipButton<Label: View>(action: @escaping () -> Void, @ViewBuilder label: () -> Label) -> some View {
        Button(action: action) {
            label()
                .foregroundStyle(theme.color(.waveInfoValue))
                .background(
                    RoundedRectangle(cornerRadius: 2)
                        .strokeBorder(theme.color(.waveInfoLabel).opacity(0.6), lineWidth: 1))
                .contentShape(Rectangle().inset(by: -3))
        }
        .buttonStyle(.plain)
    }

    private func openLayerMenu() {
        let names = store.sampleLayerNames
        let items = names.enumerated().map { index, name in
            DropdownItem(label: "\(index + 1)  \(name)", active: index == store.visibleSampleLayer) {
                store.hostedSelectSampleLayer?(index)
            }
        }
        // To the RIGHT of the chip (`.beside`, Simple's canvas coordinates:
        // the block's origin + the chip's frame in the strip's space), bottom
        // edges lined up and pushed only as far as the layer forces — never
        // over the panels above.
        let block = OxoL.Wave.block
        let chip = layerChipFrame == .zero ? CGRect(x: 70, y: block.h - 12, width: 40, height: 12) : layerChipFrame
        store.dropdown = DropdownRequest(
            items: items, width: 260,
            anchor: .beside(CGRect(x: block.x + chip.minX, y: block.y + chip.minY, width: chip.width, height: chip.height)))
    }

    private struct LayerChipFrameKey: PreferenceKey {
        static let defaultValue: CGRect = .zero
        static func reduce(value: inout CGRect, nextValue: () -> CGRect) { value = nextValue() }
    }

    private static let infoFont = OxoLayerReadout.PlatformFont.monospacedDigitSystemFont(ofSize: 8.6, weight: .medium)

    private var header: some View {
        let history = store.historySize
        return HStack {
            Text(titleText)
                .font(.system(size: 10.6, weight: .bold))
                .kerning(1.3)
                .foregroundStyle(Color(red: 219 / 255, green: 223 / 255, blue: 230 / 255).opacity(0.85))
                .lineLimit(1)
            Spacer(minLength: 0)

            // Silent while the history is small; appears halfway to the limit
            // and turns red once the oldest steps are about to be dropped.
            if history.level != .quiet {
                Button(action: { store.requestClearHistoryPrompt() }) {
                    Text(history.text)
                        .font(.system(size: 8.6, weight: .medium).monospacedDigit())
                        .kerning(0.35)
                        .foregroundStyle(history.level == .critical
                            ? OxoTheme.muteActive
                            : Color(red: 138 / 255, green: 146 / 255, blue: 158 / 255).opacity(0.5))
                        .lineLimit(1)
                        .padding(.horizontal, 6)
                        .frame(height: 30)
                        .contentShape(Rectangle())
                }
                .buttonStyle(OxoInstantButtonStyle())
            }

            actionButton("SAVE SELECTION AS...") {
                store.requestSaveSelectedSlotSelection()
            }

            Button(action: { store.undo() }) {
                Image(systemName: "arrow.uturn.backward")
                    .font(.system(size: 12, weight: .semibold))
                    .opacity(store.canUndo ? 1 : 0.35)
            }
            .buttonStyle(WaveformButtonStyle(minWidth: 44, horizontalPadding: 0))

            Button(action: { store.redo() }) {
                Image(systemName: "arrow.uturn.forward")
                    .font(.system(size: 12, weight: .semibold))
                    .opacity(store.canRedo ? 1 : 0.35)
            }
            .buttonStyle(WaveformButtonStyle(minWidth: 44, horizontalPadding: 0))

            Button(action: { withoutAnimation { store.closeWaveformDialog() } }) {
                HStack(spacing: 10) {
                    Image(systemName: "xmark")
                        .font(.system(size: 9, weight: .semibold))
                    Text("close")
                        .font(.system(size: 11.2, weight: .semibold))
                }
            }
            .buttonStyle(WaveformButtonStyle(minWidth: 81, horizontalPadding: 16))
            .simultaneousGesture(
                TapGesture().onEnded {
                    withoutAnimation { store.closeWaveformDialog() }
                }
            )
        }
        .frame(height: 36)
        .padding(.horizontal, 10)
    }

    /// Appears with no animation (it must be there the instant the preview is
    /// audible), and any pending fade is cancelled by the token bump.
    private func showAuditionMonitor() {
        monitorHideToken &+= 1
        guard !monitorVisible else { return }
        withoutAnimation { monitorVisible = true }
    }

    /// Lingers after the preview so the level stays adjustable between taps,
    /// then fades out.
    private func scheduleAuditionMonitorHide() {
        monitorHideToken &+= 1
        // Still auditioning (the bar was grabbed while PLAY is held): PLAY's
        // own release will start the countdown.
        guard !store.waveformAuditionPlaying else { return }
        let token = monitorHideToken
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.monitorLingerDelay) {
            guard monitorHideToken == token, monitorVisible else { return }
            withAnimation(.easeOut(duration: Self.monitorFadeDuration)) {
                monitorVisible = false
            }
        }
    }

    private var bodyContent: some View {
        VStack(spacing: 18) {
            VStack(spacing: 0) {
                waveformArea
                infoRow()
            }
            // MONITOR floats in the gap right above PLAY. An OVERLAY on the
            // waveform block, not a row: the audition level must not cost the
            // dialog any height (see the info row it hangs off).
            .overlay(alignment: .bottomLeading) {
                if monitorVisible {
                    OxoAuditionMonitorBar(
                        level: Binding(
                            get: { store.auditionMonitorLevel },
                            set: { store.setAuditionMonitorLevel($0) }),
                        // The countdown runs from the LAST release, PLAY's or
                        // the bar's: a held bar never fades under the finger.
                        onInteracting: { active in
                            if active {
                                showAuditionMonitor()
                            } else {
                                scheduleAuditionMonitorHide()
                            }
                        })
                        .offset(y: 15)
                        .transition(.opacity)
                }
            }

            if false {
                VStack(alignment: .leading, spacing: 12) {
                    Text("SLIDERS OFFSET (in samples)")
                        .font(.system(size: 9.9, weight: .bold))
                        .kerning(0.9)
                        .foregroundStyle(Color(red: 150 / 255, green: 158 / 255, blue: 170 / 255).opacity(0.7))

                    HStack(spacing: 26) {
                        WaveformOffsetField(label: "Start", value: store.selectedSlot.sampleStartOffsetSmpl) { next in
                            store.setSelectedSlotSampleOffset(\.sampleStartOffsetSmpl, to: next)
                        }
                        WaveformOffsetField(label: "End", value: store.selectedSlot.sampleEndOffsetSmpl) { next in
                            store.setSelectedSlotSampleOffset(\.sampleEndOffsetSmpl, to: next)
                        }
                        WaveformOffsetField(label: "Loop", value: store.selectedSlot.sampleLoopOffsetSmpl) { next in
                            store.setSelectedSlotSampleOffset(\.sampleLoopOffsetSmpl, to: next)
                        }
                        Spacer(minLength: 0)
                    }
                }
            }

            // One tall PLAY button spanning both control rows.
            HStack(alignment: .top, spacing: 12) {
                WaveformPlayButton(
                    isPlaying: store.waveformAuditionPlaying,
                    height: Self.controlRowHeight * 2 + Self.controlRowSpacing) {
                    store.beginWaveformAudition()
                    showAuditionMonitor()
                } onRelease: {
                    store.endWaveformAudition()
                    scheduleAuditionMonitorHide()
                }

                VStack(alignment: .leading, spacing: Self.controlRowSpacing) {
                    HStack(spacing: Self.controlColumnSpacing) {
                        // Fixed label column so the first control of both rows
                        // (the GAIN field and the 20 KHZ button) starts at the
                        // same x.
                        WaveformGainField(
                            value: store.selectedSlot.sampleGainDb,
                            labelWidth: Self.controlLabelWidth) { next in
                            store.setSelectedSlotSampleGainDb(next)
                        }

                        WaveformFileNameField(value: store.selectedSlot.cosmeticFileName) { next in
                            store.setSelectedSlotDisplayFileName(next)
                        }

                        Spacer(minLength: 0)
                    }
                    .frame(height: Self.controlRowHeight)

                    HStack(spacing: Self.controlColumnSpacing) {
                        Text("RESAMPLE")
                            .font(.system(size: 10.2, weight: .bold))
                            .kerning(0.8)
                            .foregroundStyle(Color(red: 188 / 255, green: 194 / 255, blue: 203 / 255).opacity(0.85))
                            .fixedSize()
                            .frame(width: Self.controlLabelWidth, alignment: .leading)

                        // Resampling UP recovers nothing and only costs RAM, so
                        // a rate at or above the sample's own is disabled.
                        ForEach([20000, 16000, 10000, 8000], id: \.self) { rate in
                            actionButton(
                                "\(rate / 1000) KHZ",
                                disabled: waveformSampleRate > 0 && rate >= waveformSampleRate) {
                                store.applyLofiResample(targetRateHz: rate)
                            }
                        }

                        actionButton("TRIM") {
                            store.trimSelectedSlotToBounds()
                        }

                        Spacer(minLength: 0)
                    }
                    .frame(height: Self.controlRowHeight)
                }
            }
        }
        .padding(.horizontal, 12)
        .padding(.top, 6)
        .padding(.bottom, 10)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    }

    private var waveformArea: some View {
        GeometryReader { geo in
            let width = max(geo.size.width, 1)
            let totalSamples = max(CGFloat(bounds.totalLength), 1)
            let viewport = waveformViewport(totalSamples: totalSamples)
            let viewportStart = viewport.start
            let viewportLength = viewport.length
            let startX = xPosition(
                for: CGFloat(bounds.start),
                viewportStart: viewportStart,
                viewportLength: viewportLength,
                width: width)
            let endX = xPosition(
                for: CGFloat(bounds.end),
                viewportStart: viewportStart,
                viewportLength: viewportLength,
                width: width)
            let clampedStartX = clamp(startX, min: 0, max: width)
            let clampedEndX = clamp(endX, min: 0, max: width)
            let markerColor = theme.color(.waveTrim)
            let startMarkerVisible = startX >= 0 && startX <= width
            let endMarkerVisible = endX >= 0 && endX <= width
            let showStartGhost = bounds.totalLength > 0 && (!startMarkerVisible || draggingGhostHandle == .start)
            let showEndGhost = bounds.totalLength > 0 && (!endMarkerVisible || draggingGhostHandle == .end)
            let auditionStartedAt = auditionStartDate
            let auditionSpan = auditionSpanSamples
            let auditionStartSample = CGFloat(bounds.start)
            let showPlayhead = store.waveformAuditionPlaying
                && bounds.totalLength > 0
                && auditionSpan > 0
                && auditionStartedAt != nil

            let waveHeight = max(geo.size.height - Self.waveformGutter, 1)
            let selectedWidth = max(clampedEndX - clampedStartX, 0)

            ZStack(alignment: .topLeading) {
                // The display: backgrounds, picture, wave and centre line,
                // clipped together to a rounded rect under the gutter (the
                // gutter keeps its square marker arrows). Outside the trim:
                // `wave_bg` / `wave_fg`; between the trim markers: the
                // `_selected` pair. The wave is drawn twice, the selected
                // copy clipped to the trim span.
                ZStack(alignment: .topLeading) {
                    Rectangle()
                        .fill(theme.color(.waveBg))
                        .frame(width: width, height: waveHeight)
                    // Trim-dependent pieces are CALayers (see `OxoLayerView`):
                    // a CC / automation trim move must not change SwiftUI
                    // geometry, or Ableton Live's cursor flickers.
                    selectedBackground(x: clampedStartX, selectedWidth: selectedWidth,
                                       width: width, height: waveHeight)

                    waveformLanes(color: theme.color(.waveFg), laneWidth: width, waveHeight: waveHeight)
                    waveformLanes(color: theme.color(.waveFgSelected), laneWidth: width, waveHeight: waveHeight,
                                  maskX: clampedStartX...max(clampedEndX, clampedStartX))

                    Rectangle()
                        .fill(theme.color(.waveCenterLine))
                        .frame(width: width, height: 1)
                        .offset(y: waveHeight * 0.5)
                }
                .frame(width: width, height: waveHeight)
                .clipShape(RoundedRectangle(cornerRadius: Self.displayCornerRadius))
                .offset(y: Self.waveformGutter)

                if bounds.totalLength > 0 {
                    // Own view: the 30 Hz playhead updates re-render THIS
                    // view only, not the whole editor body around it.
                    VoicePlayheadsOverlay(
                        store: store,
                        color: theme.color(.waveVoicePlayhead),
                        viewportStart: viewportStart,
                        viewportLength: viewportLength,
                        width: width)
                    .frame(width: width, height: max(geo.size.height - Self.waveformGutter, 0))
                    .offset(y: Self.waveformGutter)
                    .allowsHitTesting(false)
                }
                // Play points, X-fade ramps, trim markers and their ghosts:
                // ONE layer host (see the display above). The markers' grab
                // zones are the gutter-wide surface below, so nothing that
                // moves is hit-tested.
                trimOverlay(
                    startX: startX, endX: endX,
                    startMarkerVisible: startMarkerVisible, endMarkerVisible: endMarkerVisible,
                    showStartGhost: showStartGhost, showEndGhost: showEndGhost,
                    viewportStart: viewportStart, viewportLength: viewportLength,
                    width: width, areaHeight: geo.size.height, markerColor: markerColor)

                gutterGrabSurface(
                    startX: startX, endX: endX,
                    startMarkerVisible: startMarkerVisible, endMarkerVisible: endMarkerVisible,
                    width: width, viewportStart: viewportStart, viewportLength: viewportLength,
                    totalLength: bounds.totalLength)

                if showPlayhead, let startedAt = auditionStartedAt {
                    TimelineView(.periodic(from: startedAt, by: 1.0 / 60.0)) { context in
                        let elapsed = max(0, context.date.timeIntervalSince(startedAt))
                        let fileRate = waveformSampleRate > 0
                            ? Double(waveformSampleRate)
                            : Self.waveformAuditionFileSampleRate
                        let progressedSamples = auditionSpan == 1
                            ? auditionSpan
                            : min(auditionSpan, CGFloat(elapsed * fileRate))
                        let playheadSample = auditionStartSample + progressedSamples
                        let playheadX = clamp(
                            xPosition(
                                for: playheadSample,
                                viewportStart: viewportStart,
                                viewportLength: viewportLength,
                                width: width),
                            min: 0,
                            max: width)

                        Rectangle()
                            .fill(theme.color(.waveVoicePlayhead))
                            .frame(width: 2)
                            .frame(height: max(geo.size.height - Self.waveformGutter, 0))
                            .offset(x: playheadX - 1, y: Self.waveformGutter)
                    }
                }

                TwoFingerWaveformGestureOverlay(
                    onPinchChanged: { scale, locationX in
                        handlePinchChanged(
                            scale,
                            pinchLocationX: locationX,
                            width: width,
                            totalSamples: totalSamples)
                    },
                    onPinchEnded: {
                        handlePinchEnded(totalSamples: totalSamples)
                    },
                    onPanChanged: { location, touchCount in
                        handlePanChanged(
                            location: location,
                            touchCount: touchCount,
                            width: width,
                            totalSamples: totalSamples)
                    },
                    onPanEnded: {
                        handlePanEnded(totalSamples: totalSamples)
                    },
                    onDoubleTap: {
                        resetZoomToFull(totalSamples: totalSamples)
                    },
                    onWheelZoom: { deltaY, locationX in
                        handleWheelZoom(
                            deltaY: deltaY,
                            locationX: locationX,
                            width: width,
                            totalSamples: totalSamples)
                    }
                )
                .frame(width: width, height: max(geo.size.height - Self.waveformGutter, 0))
                .offset(y: Self.waveformGutter)
            }
            .coordinateSpace(name: "waveform-area")
            .clipShape(RoundedRectangle(cornerRadius: 0))
        }
        .frame(height: waveformAreaHeight)
    }

    /// The sample lanes in one colour. Mono: one lane. Stereo: left over
    /// right, split by the centre line, each lane centred on its half.
    /// `maskX`: only this x span shows (the selected-colour copy).
    @ViewBuilder
    private func waveformLanes(color: Color, laneWidth: CGFloat, waveHeight: CGFloat,
                               maskX: ClosedRange<CGFloat>? = nil) -> some View {
        let viewport = waveformViewport(totalSamples: max(CGFloat(bounds.totalLength), 1))
        let stereo = !waveformSamplesRight.isEmpty
        let laneHeight = stereo ? waveHeight * 0.5 : waveHeight
        VStack(spacing: 0) {
            WaveformSamplesLayerView(
                samples: waveformSamples,
                startSample: viewport.start,
                endSample: viewport.start + viewport.length,
                gainLinear: waveformGainLinear,
                color: color,
                maskX: maskX)
                .frame(width: laneWidth, height: laneHeight)
            if stereo {
                WaveformSamplesLayerView(
                    samples: waveformSamplesRight,
                    startSample: viewport.start,
                    endSample: viewport.start + viewport.length,
                    gainLinear: waveformGainLinear,
                    color: color,
                    maskX: maskX)
                    .frame(width: laneWidth, height: laneHeight)
            }
        }
    }

    /// `wave_bg_selected` between the trim markers, a layer.
    private func selectedBackground(x: CGFloat, selectedWidth: CGFloat, width: CGFloat, height: CGFloat) -> some View {
        let color = OxoLayerView.cgColor(theme.color(.waveBgSelected))
        return OxoLayerView(staged: false) { layer, size in
            layer.frame = CGRect(origin: .zero, size: size)
            layer.path = CGPath(rect: CGRect(x: x, y: 0, width: selectedWidth, height: size.height), transform: nil)
            layer.fillColor = color
            layer.strokeColor = nil
        }
        .frame(width: width, height: height)
        .allowsHitTesting(false)
    }

    // Layer slots of `trimOverlay`.
    private enum TrimLayer: Int, CaseIterable {
        case lineS, lineE, lineL, letterS, letterE, letterL, rampBefore, rampAfter,
             markerStart, markerEnd, ghostStart, ghostEnd
    }

    private static let playPointLetterFont = OxoLayerReadout.PlatformFont.systemFont(ofSize: 8, weight: .semibold)

    /// START / END / LOOP play-point lines with their letters, the loop
    /// X-fade ramps, both trim markers and the ghost arrows, as CAShapeLayers
    /// in SwiftUI (y-down) coordinates over the whole wave area. Same
    /// geometry as the SwiftUI views this replaced (see git history).
    private func trimOverlay(
        startX: CGFloat, endX: CGFloat,
        startMarkerVisible: Bool, endMarkerVisible: Bool,
        showStartGhost: Bool, showEndGhost: Bool,
        viewportStart: CGFloat, viewportLength: CGFloat,
        width: CGFloat, areaHeight: CGFloat, markerColor: Color
    ) -> some View {
        let hasSample = bounds.totalLength > 0
        let points = playPoints
        let xf = loopCrossfade
        let waveHeight = max(areaHeight - Self.waveformGutter, 0)
        let lineColor = OxoLayerView.cgColor(theme.color(.wavePlayPoints).opacity(Self.playPointLineOpacity))
        let letterColor = OxoLayerView.cgColor(theme.color(.wavePlayPoints).opacity(Self.playPointLabelOpacity))
        let rampColor = OxoLayerView.cgColor(theme.color(.wavePlayPoints).opacity(Self.crossfadeRampOpacity))
        let activeColor = theme.color(.waveVoicePlayhead)
        let startColor = OxoLayerView.cgColor(draggingHandle == .start ? activeColor : markerColor)
        let endColor = OxoLayerView.cgColor(draggingHandle == .end ? activeColor : markerColor)
        let font = Self.playPointLetterFont
        func x(_ sample: CGFloat) -> CGFloat {
            xPosition(for: sample, viewportStart: viewportStart, viewportLength: viewportLength, width: width)
        }
        let playPointXs = [x(points.start), x(points.end), x(points.loop)]
        let ramps: [(far: CGFloat, seam: CGFloat)?] = [
            xf.flatMap { $0.before > 0 ? ($0.loopMin - $0.before, $0.loopMin) : nil },
            xf.flatMap { $0.after > 0 ? ($0.loopMax + $0.after, $0.loopMax) : nil },
        ]

        return OxoLayerView(layerCount: TrimLayer.allCases.count, yDown: true, staged: false) { layers, size in
            func layer(_ slot: TrimLayer) -> CAShapeLayer { layers[slot.rawValue] }
            for l in layers {
                l.frame = CGRect(origin: .zero, size: size)
                l.isHidden = true
            }
            guard hasSample else { return }

            // Play-point lines + letters. The letter sits just under the
            // gutter, on the side that keeps it inside the wave area at
            // either edge; LOOP's letter sits at the bottom so it stays
            // legible when it coincides with START (default).
            let letters = ["S", "E", "L"]
            for i in 0..<3 {
                let px = playPointXs[i]
                guard px >= 0 && px <= width else { continue }
                let line = layer(TrimLayer(rawValue: TrimLayer.lineS.rawValue + i)!)
                line.isHidden = false
                line.path = CGPath(rect: CGRect(x: clamp(px, min: 0, max: width - 1), y: Self.waveformGutter,
                                                width: 1, height: waveHeight), transform: nil)
                line.fillColor = lineColor
                line.strokeColor = nil

                let labelWidth: CGFloat = 8
                let labelHeight: CGFloat = 10
                let labelOnLeft = px + 2 + labelWidth > width
                let labelX = labelOnLeft ? px - 2 - labelWidth : px + 2
                let labelY = i == 2
                    ? Self.waveformGutter + waveHeight - labelHeight - 2
                    : Self.waveformGutter + 2
                let glyphs = oxoGlyphPath(letters[i], font: font)
                let glyphWidth = glyphs.boundingBoxOfPath.maxX
                let originX = labelOnLeft ? labelX + labelWidth - glyphWidth : labelX
                let baseline = labelY + (labelHeight - (font.ascender - font.descender)) / 2 + font.ascender
                var t = CGAffineTransform(translationX: originX, y: baseline)
                let letter = layer(TrimLayer(rawValue: TrimLayer.letterS.rawValue + i)!)
                letter.isHidden = false
                letter.path = glyphs.copy(using: &t)
                letter.fillColor = letterColor
                letter.strokeColor = nil
            }

            // Loop X-FADE ramps: a straight line from the wave's bottom at
            // `far` (the outer end of the blended material, gain 0) to its
            // top at `seam` (the loop boundary, gain 1). Drawn linear on
            // purpose — the engine's curve is equal-power — it only shows
            // WHERE the fade reads and what material it uses.
            for (i, ramp) in ramps.enumerated() {
                guard let ramp else { continue }
                let farX = x(ramp.far), seamX = x(ramp.seam)
                guard max(farX, seamX) >= 0 && min(farX, seamX) <= width && abs(seamX - farX) >= 1 else { continue }
                let l = layer(i == 0 ? .rampBefore : .rampAfter)
                l.isHidden = false
                let path = CGMutablePath()
                path.move(to: CGPoint(x: farX, y: Self.waveformGutter + waveHeight))
                path.addLine(to: CGPoint(x: seamX, y: Self.waveformGutter))
                l.path = path
                l.fillColor = nil
                l.strokeColor = rampColor
                l.lineWidth = 1
            }

            // Trim markers: line + arrow as ONE fill, the marker's frame
            // centred on its x.
            for (slot, mx, color, isStart) in [(TrimLayer.markerStart, startX, startColor, true),
                                               (TrimLayer.markerEnd, endX, endColor, false)] {
                let l = layer(slot)
                l.isHidden = false
                var t = CGAffineTransform(translationX: mx - Self.markerWidth / 2, y: 0)
                l.path = WaveformMarkerHandle.path(
                    isStart: isStart,
                    flag: (width: Self.markerWidth, lineWidth: 2, height: areaHeight)).copy(using: &t)
                l.fillColor = color
                l.strokeColor = nil
            }

            // Ghost arrows at the viewport edges while the real marker is
            // outside it (or being dragged from a ghost).
            for (slot, show, visible, gx, color, isStart) in [
                (TrimLayer.ghostStart, showStartGhost, !startMarkerVisible, CGFloat(0), startColor, true),
                (TrimLayer.ghostEnd, showEndGhost, !endMarkerVisible,
                 max(width - Self.markerWidth, 0) + Self.markerWidth - WaveformMarkerHandle.width, endColor, false),
            ] {
                guard show else { continue }
                let l = layer(slot)
                l.isHidden = false
                var t = CGAffineTransform(translationX: gx, y: 0)
                l.path = WaveformMarkerHandle.path(isStart: isStart, flag: nil).copy(using: &t)
                l.fillColor = color
                l.strokeColor = nil
                l.opacity = visible ? 0.28 : 0
            }
        }
        .frame(width: width, height: areaHeight)
        .allowsHitTesting(false)
    }

    /// The markers' grab zone: ONE gutter-wide surface (constant geometry)
    /// that decides at the press which marker — real or ghost — is taken,
    /// by proximity, END winning a tie like the old ZStack order did.
    private func gutterGrabSurface(
        startX: CGFloat, endX: CGFloat,
        startMarkerVisible: Bool, endMarkerVisible: Bool,
        width: CGFloat, viewportStart: CGFloat, viewportLength: CGFloat, totalLength: Int
    ) -> some View {
        Rectangle()
            .fill(Color.clear)
            .frame(width: width, height: Self.waveformGutter)
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0, coordinateSpace: .named("waveform-area"))
                    .onChanged { value in
                        if draggingHandle == nil {
                            // A press away from both markers stays a miss
                            // for the whole drag: sweeping over a marker
                            // afterwards must not pick it up.
                            guard totalLength > 0, !gutterPressMissed else { gutterPressMissed = true; return }
                            // Grab centres: the marker's x, or the ghost arrow's
                            // centre at the edge when the marker is off-screen.
                            let ghostHalf = WaveformMarkerHandle.width / 2
                            let startGrab = startMarkerVisible ? startX : ghostHalf
                            let endGrab = endMarkerVisible ? endX : width - ghostHalf
                            let px = value.location.x
                            let dStart = abs(px - startGrab), dEnd = abs(px - endGrab)
                            let reach = Self.markerHitWidth / 2
                            let kind: Handle
                            if dEnd <= reach, dEnd <= dStart { kind = .end }
                            else if dStart <= reach { kind = .start }
                            else { gutterPressMissed = true; return }
                            let handle = grabbableHandle(for: kind)
                            let ghost = kind == .start ? !startMarkerVisible : !endMarkerVisible
                            draggingHandle = handle
                            if store.isMultiPadEditing {
                                let anchorSample = handle == .start ? bounds.start : bounds.end
                                multiTrimAnchor = (anchorSample, totalLength)
                                store.beginMultiPadParamGesture()
                            }
                            if ghost {
                                draggingGhostHandle = handle
                                dragGrabOffsetX = 0
                            } else {
                                dragGrabOffsetX = (kind == .start ? startX : endX) - px
                            }
                        }
                        guard let handle = draggingHandle else { return }
                        updateMarkerFromDragLocation(
                            kind: handle,
                            locationX: value.location.x + dragGrabOffsetX,
                            areaWidth: width,
                            viewportStart: viewportStart,
                            viewportLength: viewportLength,
                            totalLength: totalLength)
                    }
                    .onEnded { _ in
                        if multiTrimAnchor != nil {
                            multiTrimAnchor = nil
                            store.endMultiPadParamGesture()
                        }
                        gutterPressMissed = false
                        draggingGhostHandle = nil
                        draggingHandle = nil
                    }
            )
    }

    // Deadlock escape for coincident markers: END's hit zone is on top
    // (added later in the ZStack), so with START and END both parked at the
    // far right every grab caught END — which cannot move (its clamp range
    // start+1...total is a single sample there). When the caught marker is
    // fully locked, hand the grab to the other one; anywhere else the grab
    // is untouched.
    private func grabbableHandle(for kind: Handle) -> Handle {
        switch kind {
        case .end where bounds.start >= bounds.totalLength - 1: return .start
        case .start where bounds.end <= 1: return .end
        default: return kind
        }
    }

    private func updateMarkerFromDragLocation(
        kind: Handle,
        locationX: CGFloat,
        areaWidth: CGFloat,
        viewportStart: CGFloat,
        viewportLength: CGFloat,
        totalLength: Int
    ) {
        guard totalLength > 0 else { return }
        let normalized = clamp(locationX / max(areaWidth, 1), min: 0, max: 1)
        let visibleLength = max(viewportLength, 1)
        let sampleFloat = viewportStart + normalized * visibleLength
        let sample = Int(sampleFloat.rounded()).clamped(to: 0...totalLength)
        if store.isMultiPadEditing, let anchor = multiTrimAnchor {
            switch kind {
            case .start:
                store.setSelectedSlotSampleStartSmplSilently(sample)
                let delta = store.selectedSlot.sampleStartSmpl - anchor.sample
                let ratio = Int((Double(delta) * Double(DrumsPadParam.trimRatioScale) / Double(max(anchor.totalLength, 1))).rounded())
                store.applyMultiPadParam(.trimStartRatio, mode: .relativeFromGesture, value: ratio)
            case .end:
                store.setSelectedSlotSampleEndSmplSilently(sample)
                let delta = store.selectedSlot.sampleEndSmpl - anchor.sample
                let ratio = Int((Double(delta) * Double(DrumsPadParam.trimRatioScale) / Double(max(anchor.totalLength, 1))).rounded())
                store.applyMultiPadParam(.trimEndRatio, mode: .relativeFromGesture, value: ratio)
            }
            return
        }
        switch kind {
        case .start:
            store.setSelectedSlotSampleStartSmpl(sample)
        case .end:
            store.setSelectedSlotSampleEndSmpl(sample)
        }
    }

    private func handlePinchChanged(
        _ scale: CGFloat,
        pinchLocationX: CGFloat,
        width: CGFloat,
        totalSamples: CGFloat
    ) {
        guard totalSamples > 0 else { return }

        if pinchStartZoom == nil {
            pinchStartZoom = waveformZoom
            let viewport = waveformViewport(totalSamples: totalSamples)
            let normalizedX = clamp(pinchLocationX / max(width, 1), min: 0, max: 1)
            pinchAnchorSample = viewport.start + normalizedX * viewport.length
            // The pan recognizer keeps running under the pinch, muted by the guard above. Drop its
            // latch so it re-anchors on whatever is left when the pinch ends.
            clearPanLatch()
        }

        let base = pinchStartZoom ?? waveformZoom
        let nextZoom = clamp(base * scale, min: 1, max: Self.waveformMaxZoom(totalSamples: totalSamples))
        let visibleLength = max(totalSamples / nextZoom, 1)
        let maxStart = max(totalSamples - visibleLength, 0)
        let normalizedX = clamp(pinchLocationX / max(width, 1), min: 0, max: 1)
        let anchorSample = pinchAnchorSample ?? waveformCenterSample
        let start = clamp(anchorSample - normalizedX * visibleLength, min: 0, max: maxStart)

        waveformZoom = nextZoom
        waveformCenterSample = start + visibleLength * 0.5
    }

    private func handlePinchEnded(totalSamples: CGFloat) {
        pinchStartZoom = nil
        pinchAnchorSample = nil
        clearPanLatch()
        waveformZoom = clamp(waveformZoom, min: 1, max: Self.waveformMaxZoom(totalSamples: totalSamples))
        waveformCenterSample = clamp(waveformCenterSample, min: 0, max: totalSamples)
    }

    // One finger: horizontal = pan, vertical = zoom (down zooms in). Both are anchored on the
    // sample under the finger when the drag is picked up, so that spot keeps following it.
    //
    // Everything is driven from the finger's absolute position, NEVER from the recognizer's
    // accumulated translation: the point a pan tracks teleports between the two-finger centroid
    // and a single finger whenever the touch count changes, so translation-based math jumps by
    // half the finger spread. Re-anchoring on a touch count change absorbs that teleport, so the
    // finger left behind by a pinch simply keeps panning from wherever it is (standard iOS
    // handoff), and a second finger landing hands over to the pinch just as cleanly.
    private func handlePanChanged(
        location: CGPoint,
        touchCount: Int,
        width: CGFloat,
        totalSamples: CGFloat
    ) {
        guard totalSamples > 0 else { return }
        guard pinchStartZoom == nil else { return }

        // The grab is NOT clamped to the view: a finger that wanders past an edge must anchor the
        // same way it is applied below, or re-anchoring shifts the viewport by the clamped part.
        let normalizedX = location.x / max(width, 1)

        if panStartZoom == nil || panTouchCount != touchCount {
            let viewport = waveformViewport(totalSamples: totalSamples)
            panStartZoom = waveformZoom
            panAnchorSample = viewport.start + normalizedX * viewport.length
            panAnchorY = location.y
            panTouchCount = touchCount
        }

        // Deadzone so a plain horizontal scroll does not drift the zoom.
        let dragY = location.y - (panAnchorY ?? location.y)
        let zoomTravel = max(abs(dragY) - Self.waveformDragZoomDeadzone, 0) * (dragY < 0 ? -1 : 1)
        let baseZoom = panStartZoom ?? waveformZoom
        // Two fingers down means a pinch is about to take over: pan only, never zoom.
        let nextZoom = touchCount > 1
            ? baseZoom
            : clamp(
                baseZoom * pow(2, zoomTravel / Self.waveformDragZoomPointsPerDouble),
                min: 1,
                max: Self.waveformMaxZoom(totalSamples: totalSamples))
        let visibleLength = max(totalSamples / nextZoom, 1)
        let maxStart = max(totalSamples - visibleLength, 0)
        let anchorSample = panAnchorSample ?? waveformCenterSample
        let start = clamp(anchorSample - normalizedX * visibleLength, min: 0, max: maxStart)

        waveformZoom = nextZoom
        waveformCenterSample = start + visibleLength * 0.5
    }

    private func handlePanEnded(totalSamples: CGFloat) {
        clearPanLatch()
        waveformZoom = clamp(waveformZoom, min: 1, max: Self.waveformMaxZoom(totalSamples: totalSamples))
        waveformCenterSample = clamp(waveformCenterSample, min: 0, max: totalSamples)
    }

    private func handleWheelZoom(
        deltaY: CGFloat,
        locationX: CGFloat,
        width: CGFloat,
        totalSamples: CGFloat
    ) {
        guard totalSamples > 0 else { return }
        let baseZoom = waveformZoom
        let zoomFactor = pow(2, deltaY / Self.waveformWheelZoomPointsPerDouble)
        let nextZoom = clamp(baseZoom * zoomFactor, min: 1, max: Self.waveformMaxZoom(totalSamples: totalSamples))
        guard abs(nextZoom - baseZoom) > 0.0001 else { return }
        let normalizedX = clamp(locationX / max(width, 1), min: 0, max: 1)
        let viewport = waveformViewport(totalSamples: totalSamples)
        let anchorSample = viewport.start + normalizedX * viewport.length
        let visibleLength = max(totalSamples / nextZoom, 1)
        let maxStart = max(totalSamples - visibleLength, 0)
        let start = clamp(anchorSample - normalizedX * visibleLength, min: 0, max: maxStart)
        waveformZoom = nextZoom
        waveformCenterSample = start + visibleLength * 0.5
        pinchStartZoom = nil
        pinchAnchorSample = nil
        clearPanLatch()
    }

    private func clearPanLatch() {
        panStartZoom = nil
        panAnchorSample = nil
        panAnchorY = nil
        panTouchCount = nil
    }

    private func resetZoomToFull(totalSamples: CGFloat) {
        waveformZoom = 1
        pinchStartZoom = nil
        pinchAnchorSample = nil
        clearPanLatch()
        waveformCenterSample = max(totalSamples, 0) * 0.5
    }

    private func resetWaveformView() {
        waveformZoom = 1
        pinchStartZoom = nil
        pinchAnchorSample = nil
        draggingGhostHandle = nil
        clearPanLatch()
        waveformCenterSample = CGFloat(bounds.start + bounds.end) * 0.5
    }

    private static func waveformMaxZoom(totalSamples: CGFloat) -> CGFloat {
        max(1, totalSamples / waveformMinVisibleSamples)
    }

    private func waveformViewport(totalSamples: CGFloat) -> (start: CGFloat, length: CGFloat) {
        let normalizedZoom = clamp(waveformZoom, min: 1, max: Self.waveformMaxZoom(totalSamples: totalSamples))
        let visibleLength = max(totalSamples / normalizedZoom, 1)
        let maxStart = max(totalSamples - visibleLength, 0)
        let center = clamp(waveformCenterSample, min: 0, max: totalSamples)
        let start = clamp(center - visibleLength * 0.5, min: 0, max: maxStart)
        return (start, visibleLength)
    }

    private func xPosition(
        for sample: CGFloat,
        viewportStart: CGFloat,
        viewportLength: CGFloat,
        width: CGFloat
    ) -> CGFloat {
        let normalized = (sample - viewportStart) / max(viewportLength, 1)
        return normalized * width
    }

    private func clamp(_ value: CGFloat, min minValue: CGFloat, max maxValue: CGFloat) -> CGFloat {
        Swift.max(minValue, Swift.min(maxValue, value))
    }

    private func scheduleWaveformLoad(force: Bool) {
        let nextKey = currentWaveformSourceKey
        if !force, waveformSourceKey == nextKey { return }

        waveformSourceKey = nextKey
        waveformLoadTask?.cancel()
        let sampleData = store.selectedSlot.sampleData
        waveformLoadTask = Task(priority: .utility) {
            let loaded = Self.loadWaveformSamples(sampleData: sampleData)
            guard !Task.isCancelled else { return }
            await MainActor.run {
                guard waveformSourceKey == nextKey else { return }
                waveformSamples = loaded.samples
                waveformSamplesRight = loaded.right
                waveformSampleRate = loaded.sampleRate
            }
        }
    }

    /// Mono: one lane (`samples`), `right` empty. Stereo: left in `samples`,
    /// right in `right`, drawn as two lanes.
    private static func loadWaveformSamples(sampleData: Data?) -> (samples: [Float], right: [Float], sampleRate: Int) {
        guard let sampleData, let decoded = SampleWaveCodec.decode(sampleData) else { return ([], [], 0) }
        guard decoded.channels > 1 else {
            return (SampleWaveCodec.floatSamples(decoded), [], decoded.sampleRate)
        }
        return (SampleWaveCodec.channelFloatSamples(decoded, channel: 0),
                SampleWaveCodec.channelFloatSamples(decoded, channel: 1),
                decoded.sampleRate)
    }

    private func actionButton(
        _ label: String,
        disabled: Bool = false,
        action: @escaping () -> Void
    ) -> some View {
        Button(action: action) {
            Text(label)
                .font(.system(size: 10.4, weight: .bold))
                .kerning(0.8)
                .lineLimit(1)
                .opacity(disabled ? 0.35 : 1)
        }
        .buttonStyle(WaveformButtonStyle(height: Self.controlRowHeight))
        .disabled(disabled)
    }
}

#if canImport(UIKit)
private struct TwoFingerWaveformGestureOverlay: UIViewRepresentable {
    let onPinchChanged: (CGFloat, CGFloat) -> Void
    let onPinchEnded: () -> Void
    let onPanChanged: (CGPoint, Int) -> Void
    let onPanEnded: () -> Void
    let onDoubleTap: () -> Void
    let onWheelZoom: (CGFloat, CGFloat) -> Void

    func makeCoordinator() -> Coordinator {
        Coordinator(
            onPinchChanged: onPinchChanged,
            onPinchEnded: onPinchEnded,
            onPanChanged: onPanChanged,
            onPanEnded: onPanEnded,
            onDoubleTap: onDoubleTap,
            onWheelZoom: onWheelZoom)
    }

    func makeUIView(context: Context) -> UIView {
        let view = GestureBridgeView(frame: .zero)
        view.backgroundColor = .clear
        view.isOpaque = false
        view.isUserInteractionEnabled = true
        view.isMultipleTouchEnabled = true
        view.coordinator = context.coordinator
        context.coordinator.attachIfNeeded(from: view)
        return view
    }

    func updateUIView(_ uiView: UIView, context: Context) {
        context.coordinator.updateCallbacks(
            onPinchChanged: onPinchChanged,
            onPinchEnded: onPinchEnded,
            onPanChanged: onPanChanged,
            onPanEnded: onPanEnded,
            onDoubleTap: onDoubleTap,
            onWheelZoom: onWheelZoom)
        context.coordinator.attachIfNeeded(from: uiView)
    }

    static func dismantleUIView(_ uiView: UIView, coordinator: Coordinator) {
        coordinator.detach()
    }

    final class GestureBridgeView: UIView {
        weak var coordinator: Coordinator?

        override func didMoveToSuperview() {
            super.didMoveToSuperview()
            coordinator?.attachIfNeeded(from: self)
        }
    }

    final class Coordinator: NSObject, UIGestureRecognizerDelegate {
        private var onPinchChanged: (CGFloat, CGFloat) -> Void
        private var onPinchEnded: () -> Void
        private var onPanChanged: (CGPoint, Int) -> Void
        private var onPanEnded: () -> Void
        private var onDoubleTap: () -> Void
        private var onWheelZoom: (CGFloat, CGFloat) -> Void
        private weak var gestureHostView: UIView?

        private lazy var pinch: UIPinchGestureRecognizer = {
            let recognizer = UIPinchGestureRecognizer(target: self, action: #selector(handlePinch(_:)))
            recognizer.delegate = self
            recognizer.cancelsTouchesInView = false
            recognizer.delaysTouchesBegan = false
            recognizer.delaysTouchesEnded = false
            return recognizer
        }()

        private lazy var doubleTap: UITapGestureRecognizer = {
            let recognizer = UITapGestureRecognizer(target: self, action: #selector(handleDoubleTap(_:)))
            recognizer.numberOfTapsRequired = 2
            recognizer.numberOfTouchesRequired = 1
            recognizer.delegate = self
            recognizer.cancelsTouchesInView = false
            return recognizer
        }()

        private lazy var pan: UIPanGestureRecognizer = {
            let recognizer = UIPanGestureRecognizer(target: self, action: #selector(handlePan(_:)))
            recognizer.minimumNumberOfTouches = 1
            recognizer.maximumNumberOfTouches = 2
            recognizer.delegate = self
            recognizer.cancelsTouchesInView = false
            recognizer.delaysTouchesBegan = false
            recognizer.delaysTouchesEnded = false
            return recognizer
        }()

        init(
            onPinchChanged: @escaping (CGFloat, CGFloat) -> Void,
            onPinchEnded: @escaping () -> Void,
            onPanChanged: @escaping (CGPoint, Int) -> Void,
            onPanEnded: @escaping () -> Void,
            onDoubleTap: @escaping () -> Void,
            onWheelZoom: @escaping (CGFloat, CGFloat) -> Void
        ) {
            self.onPinchChanged = onPinchChanged
            self.onPinchEnded = onPinchEnded
            self.onPanChanged = onPanChanged
            self.onPanEnded = onPanEnded
            self.onDoubleTap = onDoubleTap
            self.onWheelZoom = onWheelZoom
        }

        func updateCallbacks(
            onPinchChanged: @escaping (CGFloat, CGFloat) -> Void,
            onPinchEnded: @escaping () -> Void,
            onPanChanged: @escaping (CGPoint, Int) -> Void,
            onPanEnded: @escaping () -> Void,
            onDoubleTap: @escaping () -> Void,
            onWheelZoom: @escaping (CGFloat, CGFloat) -> Void
        ) {
            self.onPinchChanged = onPinchChanged
            self.onPinchEnded = onPinchEnded
            self.onPanChanged = onPanChanged
            self.onPanEnded = onPanEnded
            self.onDoubleTap = onDoubleTap
            self.onWheelZoom = onWheelZoom
        }

        func attachIfNeeded(from bridgeView: UIView) {
            guard gestureHostView !== bridgeView else { return }
            detach()
            bridgeView.addGestureRecognizer(pinch)
            bridgeView.addGestureRecognizer(pan)
            bridgeView.addGestureRecognizer(doubleTap)
            gestureHostView = bridgeView
        }

        func detach() {
            if let host = gestureHostView {
                host.removeGestureRecognizer(pinch)
                host.removeGestureRecognizer(pan)
                host.removeGestureRecognizer(doubleTap)
            }
            gestureHostView = nil
        }

        @objc func handleDoubleTap(_ recognizer: UITapGestureRecognizer) {
            guard recognizer.state == .ended else { return }
            onDoubleTap()
        }

        @objc func handlePinch(_ recognizer: UIPinchGestureRecognizer) {
            switch recognizer.state {
            case .began, .changed:
                guard recognizer.numberOfTouches >= 2 else { return }
                let pinchX: CGFloat
                if let host = gestureHostView {
                    pinchX = recognizer.location(in: host).x
                } else {
                    pinchX = 0
                }
                onPinchChanged(recognizer.scale, pinchX)
            case .ended, .cancelled, .failed:
                onPinchEnded()
            default:
                break
            }
        }

        @objc func handlePan(_ recognizer: UIPanGestureRecognizer) {
            guard let host = gestureHostView else { return }
            switch recognizer.state {
            case .began, .changed:
                onPanChanged(recognizer.location(in: host), recognizer.numberOfTouches)
            case .ended, .cancelled, .failed:
                onPanEnded()
            default:
                break
            }
        }

        func gestureRecognizer(
            _ gestureRecognizer: UIGestureRecognizer,
            shouldRecognizeSimultaneouslyWith otherGestureRecognizer: UIGestureRecognizer
        ) -> Bool {
            true
        }
    }
}
#else
// macOS bridge: trackpad magnification = pinch (zoom around the pointer),
// mouse drag = one-finger pan (marker drag), double-click = double-tap.
// Wheel scroll zooms around the pointer (up in, down out).
private struct TwoFingerWaveformGestureOverlay: NSViewRepresentable {
    let onPinchChanged: (CGFloat, CGFloat) -> Void
    let onPinchEnded: () -> Void
    let onPanChanged: (CGPoint, Int) -> Void
    let onPanEnded: () -> Void
    let onDoubleTap: () -> Void
    let onWheelZoom: (CGFloat, CGFloat) -> Void

    func makeNSView(context: Context) -> GestureBridgeView {
        let view = GestureBridgeView(frame: .zero)
        view.updateCallbacks(
            onPinchChanged: onPinchChanged,
            onPinchEnded: onPinchEnded,
            onPanChanged: onPanChanged,
            onPanEnded: onPanEnded,
            onDoubleTap: onDoubleTap,
            onWheelZoom: onWheelZoom)
        return view
    }

    func updateNSView(_ view: GestureBridgeView, context: Context) {
        view.updateCallbacks(
            onPinchChanged: onPinchChanged,
            onPinchEnded: onPinchEnded,
            onPanChanged: onPanChanged,
            onPanEnded: onPanEnded,
            onDoubleTap: onDoubleTap,
            onWheelZoom: onWheelZoom)
    }

    final class GestureBridgeView: NSView {
        private var onPinchChanged: ((CGFloat, CGFloat) -> Void)?
        private var onPinchEnded: (() -> Void)?
        private var onPanChanged: ((CGPoint, Int) -> Void)?
        private var onPanEnded: (() -> Void)?
        private var onDoubleTap: (() -> Void)?
        private var onWheelZoom: ((CGFloat, CGFloat) -> Void)?
        private var magnifyActive = false
        private var dragActive = false

        override var isFlipped: Bool { true } // match UIKit's y-down space

        // Click-through, like the knobs (OxoVst3HostingView): the first
        // click in an unfocused editor window starts the pan / zoom drag
        // instead of only activating the window. Per-view in AppKit, so the
        // hosting view's override does not cover this one.
        override func acceptsFirstMouse(for event: NSEvent?) -> Bool { true }

        func updateCallbacks(
            onPinchChanged: @escaping (CGFloat, CGFloat) -> Void,
            onPinchEnded: @escaping () -> Void,
            onPanChanged: @escaping (CGPoint, Int) -> Void,
            onPanEnded: @escaping () -> Void,
            onDoubleTap: @escaping () -> Void,
            onWheelZoom: @escaping (CGFloat, CGFloat) -> Void
        ) {
            self.onPinchChanged = onPinchChanged
            self.onPinchEnded = onPinchEnded
            self.onPanChanged = onPanChanged
            self.onPanEnded = onPanEnded
            self.onDoubleTap = onDoubleTap
            self.onWheelZoom = onWheelZoom
        }

        // Trackpad pinch: UIKit reports a scale relative to gesture start;
        // AppKit reports an increment per event. Accumulate to match.
        private var magnifyScale: CGFloat = 1

        override func magnify(with event: NSEvent) {
            switch event.phase {
            case .began:
                magnifyActive = true
                magnifyScale = 1
                fallthrough
            case .changed:
                guard magnifyActive else { break }
                magnifyScale *= (1 + event.magnification)
                let x = convert(event.locationInWindow, from: nil).x
                onPinchChanged?(magnifyScale, x)
            case .ended, .cancelled:
                magnifyActive = false
                onPinchEnded?()
            default:
                break
            }
        }

        override func mouseDown(with event: NSEvent) {
            if event.clickCount == 2 {
                onDoubleTap?()
                return
            }
            dragActive = true
            onPanChanged?(convert(event.locationInWindow, from: nil), 1)
        }

        override func mouseDragged(with event: NSEvent) {
            guard dragActive else { return }
            onPanChanged?(convert(event.locationInWindow, from: nil), 1)
        }

        override func mouseUp(with event: NSEvent) {
            guard dragActive else { return }
            dragActive = false
            onPanEnded?()
        }

        // Mouse/trackpad wheel: vertical scroll zooms around the pointer.
        override func scrollWheel(with event: NSEvent) {
            let location = convert(event.locationInWindow, from: nil)
            onWheelZoom?(event.oxoDeviceDeltaY, location.x)
        }
    }
}
#endif

/// Live voice playheads. Own view, so their 30 Hz changes re-render only this
/// (Observation tracks per view body), and on the mac drawn by CALayers, NOT
/// SwiftUI: any per-tick SwiftUI geometry change (ForEach of Rectangles,
/// Canvas, Path) in the hosted editor made AppKit re-evaluate the key
/// window's cursor rects and reset the process-wide cursor to the arrow —
/// in Ableton Live the plugin window stays key while the mouse is over the
/// arrangement, so Live's own cursors flickered whenever a note played.
/// Colour-only changes (meter LEDs) are fine. Keep animations out of SwiftUI.
private struct VoicePlayheadsOverlay: View {
    @Bindable var store: SampleStore
    let color: Color
    let viewportStart: CGFloat
    let viewportLength: CGFloat
    let width: CGFloat

    private var xs: [CGFloat] {
        store.voicePlayheads.compactMap { position in
            let x = (CGFloat(position) - viewportStart) / max(viewportLength, 1) * width
            guard x >= 0 && x <= width else { return nil }
            return min(max(x, 0), width - 1).rounded(.down)
        }
    }

    var body: some View {
        PlayheadLayerView(xs: xs, color: color)
    }
}

/// One CALayer per voice, moved directly (see VoicePlayheadsOverlay). Same
/// on both platforms: the 30 Hz update is a handful of layer frame writes,
/// no SwiftUI drawing pass.
private enum PlayheadLayers {
    static func make(in host: CALayer) -> [CALayer] {
        (0..<SamplePreset.voicesPerSlot).map { _ in
            let layer = CALayer()
            layer.actions = ["position": NSNull(), "bounds": NSNull(), "hidden": NSNull(), "frame": NSNull()]
            host.addSublayer(layer)
            return layer
        }
    }

    static func apply(_ bars: [CALayer], xs: [CGFloat], color: CGColor, height: CGFloat) {
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for (i, bar) in bars.enumerated() {
            bar.backgroundColor = color
            if i < xs.count {
                bar.isHidden = false
                bar.frame = CGRect(x: xs[i], y: 0, width: 1, height: height)
            } else {
                bar.isHidden = true
            }
        }
        CATransaction.commit()
    }
}

#if canImport(UIKit)
private struct PlayheadLayerView: UIViewRepresentable {
    let xs: [CGFloat]
    let color: Color

    final class LayerHost: UIView {
        var bars: [CALayer] = []
        var xs: [CGFloat] = []
        var barColor: CGColor = UIColor.clear.cgColor

        override func layoutSubviews() {
            super.layoutSubviews()
            PlayheadLayers.apply(bars, xs: xs, color: barColor, height: bounds.height)
        }
    }

    func makeUIView(context: Context) -> LayerHost {
        let view = LayerHost()
        view.isUserInteractionEnabled = false
        view.backgroundColor = .clear
        view.bars = PlayheadLayers.make(in: view.layer)
        return view
    }

    func updateUIView(_ view: LayerHost, context: Context) {
        view.xs = xs
        view.barColor = UIColor(color).cgColor
        PlayheadLayers.apply(view.bars, xs: xs, color: view.barColor, height: view.bounds.height)
    }
}
#else
private struct PlayheadLayerView: NSViewRepresentable {
    let xs: [CGFloat]
    let color: Color

    final class LayerHost: NSView {
        var bars: [CALayer] = []
        var xs: [CGFloat] = []
        var barColor: CGColor = NSColor.clear.cgColor

        override var isFlipped: Bool { true }
        override func hitTest(_ point: NSPoint) -> NSView? { nil }

        override func layout() {
            super.layout()
            PlayheadLayers.apply(bars, xs: xs, color: barColor, height: bounds.height)
        }
    }

    func makeNSView(context: Context) -> LayerHost {
        let view = LayerHost()
        view.wantsLayer = true
        view.bars = PlayheadLayers.make(in: view.layer!)
        return view
    }

    func updateNSView(_ view: LayerHost, context: Context) {
        view.xs = xs
        view.barColor = NSColor(color).cgColor
        PlayheadLayers.apply(view.bars, xs: xs, color: view.barColor, height: view.bounds.height)
    }
}
#endif

private struct WaveformMarkerHandle: View {
    static let width: CGFloat = 9
    static let height: CGFloat = 16

    let isStart: Bool
    let color: Color
    /// Full marker: the arrow plus a centred vertical line of `lineWidth`
    /// down to `height`, as ONE fill inside a `width`-wide frame (START's
    /// arrow points right, END's left). The arrow's vertical edge sits on the
    /// line's OUTER edge and the line starts `lineTopInset` below the apex,
    /// so the line is wholly inside the arrow: no nub above the tip, no
    /// line-only strip beside the edge. nil = the bare arrow (ghost markers).
    var flag: (width: CGFloat, lineWidth: CGFloat, height: CGFloat)? = nil

    static let lineTopInset: CGFloat = 3

    /// The marker as a y-down CGPath at origin (also drawn by the panel
    /// strip's CAShapeLayers, see `trimOverlay`).
    static func path(isStart: Bool, flag: (width: CGFloat, lineWidth: CGFloat, height: CGFloat)?) -> CGPath {
        let lineX = flag.map { ($0.width - $0.lineWidth) * 0.5 } ?? 0
        // Arrow extent along x: [left, right]; the apex keeps its place, the
        // arrow grows toward the line by the line's half width.
        let left = flag == nil ? 0 : (isStart ? lineX : 0)
        let right = flag.map { isStart ? $0.width : lineX + $0.lineWidth } ?? Self.width
        let path = CGMutablePath()
        if let flag {
            path.addRect(CGRect(x: lineX, y: Self.lineTopInset,
                                width: flag.lineWidth, height: max(flag.height - Self.lineTopInset, 0)))
        }
        if isStart {
            path.move(to: CGPoint(x: left, y: 0))
            path.addLine(to: CGPoint(x: right, y: 7))
            path.addLine(to: CGPoint(x: left, y: 14))
        } else {
            // Same (clockwise) winding as the rect: a non-zero fill of
            // opposite windings would punch a hole where they overlap.
            path.move(to: CGPoint(x: right, y: 0))
            path.addLine(to: CGPoint(x: right, y: 14))
            path.addLine(to: CGPoint(x: left, y: 7))
        }
        path.closeSubpath()
        return path
    }

    var body: some View {
        Path(Self.path(isStart: isStart, flag: flag))
            .fill(color, style: FillStyle(eoFill: false))
            .frame(width: flag?.width ?? Self.width, height: flag?.height ?? Self.height)
    }
}

private struct WaveformOffsetField: View {
    let label: String
    let value: Int
    let onCommit: (Int) -> Void

    @State private var dragStartValue: Int?
    @State private var transactionActive = false
    @State private var lastTapEndTime: Date?

    private let pixelsPerStep: CGFloat = 10

    var body: some View {
        HStack(spacing: 10) {
            Text(label)
                .font(.system(size: 11.2, weight: .semibold))
                .kerning(0.55)
                .foregroundStyle(Color(red: 188 / 255, green: 194 / 255, blue: 203 / 255).opacity(0.85))

            HStack(spacing: 6) {
                Text("\(value)")
                    .font(.system(size: 12.5, weight: .regular).monospacedDigit())
                    .foregroundStyle(Color(red: 219 / 255, green: 223 / 255, blue: 230 / 255).opacity(0.9))
                    .lineLimit(1)
                Image(systemName: "chevron.up.chevron.down")
                    .font(.system(size: 7.4, weight: .semibold))
                    .foregroundStyle(Color(hex: 0x6D7480))
                    .opacity(0.9)
            }
            .frame(width: 92, height: 30)
            .background(Color(hex: 0x0E1013))
            .overlay(
                RoundedRectangle(cornerRadius: 6)
                    .strokeBorder(Color(red: 99 / 255, green: 109 / 255, blue: 120 / 255).opacity(0.3), lineWidth: 1))
            .clipShape(RoundedRectangle(cornerRadius: 6))
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { drag in
                        if dragStartValue == nil {
                            dragStartValue = value
                        }
                        let start = dragStartValue ?? value
                        let delta = Int((-drag.translation.height / pixelsPerStep).rounded())
                        let target = start + delta
                        if !transactionActive {
                            guard target != start else { return }
                            transactionActive = true
                        }
                        if target != value {
                            onCommit(target)
                        }
                    }
                    .onEnded { drag in
                        dragStartValue = nil
                        if transactionActive {
                            transactionActive = false
                            lastTapEndTime = nil
                            return
                        }

                        let translation = hypot(drag.translation.width, drag.translation.height)
                        guard translation < 8 else {
                            lastTapEndTime = nil
                            return
                        }

                        let now = Date()
                        if let lastTapEndTime, now.timeIntervalSince(lastTapEndTime) < 0.35 {
                            self.lastTapEndTime = nil
                            guard value != 0 else { return }
                            onCommit(0)
                        } else {
                            lastTapEndTime = now
                        }
                    }
            )
        }
    }
}
