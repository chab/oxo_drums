//
//  OxoLayout.swift
//  Shared between the standalone app and the AU extension.
//
//  SINGLE SOURCE OF TRUTH for UI geometry.
//
//  Every rect below is an ABSOLUTE frame in the 1024x335 design space,
//  measured on the running HTML prototype (headless Chrome,
//  getBoundingClientRect relative to `.app`). Nothing in the UI uses stack
//  spacing / padding for placement any more: views are laid out in one flat
//  ZStack with `.oxoPlace(rect)`, so moving one element can never move
//  another.
//
//  Coordinates are top-left based, in points (1 CSS px = 1 pt).
//
//  Reference grid used when discussing positions:
//  columns A..P = 64pt each, rows 1..10 = 33.5pt each.
//

import SwiftUI

// MARK: - Rect

struct OxoRect: Equatable {
    var x: CGFloat
    var y: CGFloat
    var w: CGFloat
    var h: CGFloat

    init(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) {
        self.x = x
        self.y = y
        self.w = w
        self.h = h
    }

    var midX: CGFloat { x + w / 2 }
    var midY: CGFloat { y + h / 2 }
    var maxX: CGFloat { x + w }
    var maxY: CGFloat { y + h }
    var size: CGSize { CGSize(width: w, height: h) }

    func offsetBy(dx: CGFloat = 0, dy: CGFloat = 0) -> OxoRect {
        OxoRect(x + dx, y + dy, w, h)
    }

    func insetBy(dx: CGFloat = 0, dy: CGFloat = 0) -> OxoRect {
        OxoRect(x + dx, y + dy, w - dx * 2, h - dy * 2)
    }

    func with(w newW: CGFloat) -> OxoRect { OxoRect(x, y, newW, h) }
    func with(h newH: CGFloat) -> OxoRect { OxoRect(x, y, w, newH) }

    /// Rounds the edges onto the device pixel grid. Without this a 1pt border
    /// at a fractional host scale spreads over two device pixels at partial
    /// coverage, which reads as a blurry edge.
    func snapped(to grid: CGFloat) -> OxoRect {
        guard grid > 0 else { return self }
        let left = (x * grid).rounded() / grid
        let top = (y * grid).rounded() / grid
        let right = (maxX * grid).rounded() / grid
        let bottom = (maxY * grid).rounded() / grid
        return OxoRect(left, top, max(right - left, 1 / grid), max(bottom - top, 1 / grid))
    }
}

// MARK: - Pixel grid

/// Device pixels per design point (host fit scale x display scale).
/// 0 means "unknown" and disables snapping.
private struct OxoPixelGridKey: EnvironmentKey {
    static let defaultValue: CGFloat = 0
}

private struct OxoHostedZoomScaleKey: EnvironmentKey {
    static let defaultValue: CGFloat = 1
}

private struct OxoSampleZoneLeadingInsetKey: EnvironmentKey {
    static let defaultValue: CGFloat = 0
}

/// OXO DRUMS: the Simple panel's y offset in the Drums canvas (its x offset is
/// `drumsSampleZoneLeadingInset`): anchors the wave strip computes from `OxoL`
/// rects (`.beside`) are shifted by both.
private struct OxoSampleZoneTopInsetKey: EnvironmentKey {
    static let defaultValue: CGFloat = 0
}

/// OXO DRUMS: how far the top bar's left group (logo...) was shifted from
/// the Simple panel's x offset (`OxoTopBar.leftGroupShift`), so the `.logo`
/// dropdown anchor hangs under the drawn logo.
private struct OxoTopBarLeftShiftKey: EnvironmentKey {
    static let defaultValue: CGFloat = 0
}

/// OXO DRUMS iPAD: canvas rect -> dialog layer rect. The iPad shows the
/// canvas' zones apart, each at its own scale (and the column scrolled), so
/// a dropdown anchored to a canvas element must be moved onto it. Identity
/// on the plug-in (one canvas, the layer over it at its origin).
struct DrumsCanvasToLayer {
    var map: (CGRect) -> CGRect = { $0 }
}

private struct DrumsCanvasToLayerKey: EnvironmentKey {
    static let defaultValue = DrumsCanvasToLayer()
}

extension EnvironmentValues {
    var drumsCanvasToLayer: DrumsCanvasToLayer {
        get { self[DrumsCanvasToLayerKey.self] }
        set { self[DrumsCanvasToLayerKey.self] = newValue }
    }
    var oxoPixelGrid: CGFloat {
        get { self[OxoPixelGridKey.self] }
        set { self[OxoPixelGridKey.self] = newValue }
    }
    var drumsHostedZoomScale: CGFloat {
        get { self[OxoHostedZoomScaleKey.self] }
        set { self[OxoHostedZoomScaleKey.self] = newValue }
    }
    var drumsSampleZoneLeadingInset: CGFloat {
        get { self[OxoSampleZoneLeadingInsetKey.self] }
        set { self[OxoSampleZoneLeadingInsetKey.self] = newValue }
    }
    var drumsSampleZoneTopInset: CGFloat {
        get { self[OxoSampleZoneTopInsetKey.self] }
        set { self[OxoSampleZoneTopInsetKey.self] = newValue }
    }
    var drumsTopBarLeftShift: CGFloat {
        get { self[OxoTopBarLeftShiftKey.self] }
        set { self[OxoTopBarLeftShiftKey.self] = newValue }
    }
}

/// Rounds a stroke width to a whole number of device pixels (min one), so
/// hairlines stay crisp at any host scale.
func oxoSnapStroke(_ width: CGFloat, grid: CGFloat) -> CGFloat {
    guard grid > 0 else { return width }
    return max((width * grid).rounded(), 1) / grid
}

private struct OxoPlaceModifier: ViewModifier {
    let rect: OxoRect
    let alignment: Alignment
    @Environment(\.oxoPixelGrid) private var grid

    func body(content: Content) -> some View {
        let snapped = rect.snapped(to: grid)
        content
            .frame(width: snapped.w, height: snapped.h, alignment: alignment)
            .position(x: snapped.midX, y: snapped.midY)
    }
}

extension View {
    /// Places the view at an absolute rect of the 1024x335 design space.
    /// Must be used inside a container that offers the full design size.
    func oxoPlace(_ rect: OxoRect, _ alignment: Alignment = .center) -> some View {
        modifier(OxoPlaceModifier(rect: rect, alignment: alignment))
    }
}

// MARK: - Layout table

enum OxoL {
    static let app = OxoRect(0, 0, 1024, 335)

    // MARK: Chrome

    /// Rounded panel behind everything below the top bar.
#if os(iOS)
    /// OXO DRUMS iPAD: 10 wider, its right edge on the sequencer plate's
    /// (the canvas edge); only the plate background reads the width.
    static let panel = OxoRect(10, 49.98, 1014, 275.02)
#else
    static let panel = OxoRect(10, 49.98, 1004, 275.02)
#endif
    static let panelCornerRadius: CGFloat = 8
    /// Vertical rules of the main row. The Simple mockup has none: the
    /// waveform strip spans the width between the rec group and the
    /// START/END/LOOP column.
    static let mainDividers: [OxoRect] = []

    // MARK: Top bar

    enum TopBar {
        /// oxo_steps geometry: 28pt-high row centred at y=25 (11pt margins to
        /// the panel edge), 10pt gaps.
        static let logo = OxoRect(17, 5, 95, 40)
        /// The drawn wordmark inside the logo hit zone (mockup ~68 x 18, grown
        /// ~15%; vertically centred on the top-bar row at y 25).
        static let logoMark = OxoRect(20, 16, 74, 18)
        /// Play button (hold = note on at ROOT, velocity 100; release = note
        /// off), in the gap between the logo hit zone (which keeps the zoom
        /// dropdown on the VST3) and the preset name. Hit zone is the row
        /// height; the drawn triangle is `playGlyphSize`.
        static let play = OxoRect(118, 11, 40, 28)
        static let playGlyphSize: CGFloat = 12
        /// AUv3 hit zone: the logo has no zoom dropdown there, so the whole
        /// logo + play span is the button (the triangle stays drawn at `play`).
        static let playTouch = OxoRect(logo.x, logo.y, play.maxX - logo.x, logo.h)
        /// MIDI IN Capture toggle, in the gap between the logo and
        /// the preset name column.
        static let midiInCapture = OxoRect(128, 11, 36, 28)
        static let lastChangedInfo = OxoRect(20, 35, 210, 14)
        /// Current preset name: X aligned with the slot 1 column, Y centred in the row.
        static let presetName = OxoRect(Slots.firstX, 11, 305, 28)
        /// Preset size, right under the name (lastChangedInfo geometry).
        static let presetSize = OxoRect(Slots.firstX, 35, 210, 14)
        // OXO SIMPLE: no Rec / Sequencer chips, so volume...redo pack right
        // against Presets with the row's 10pt gaps (mockup).
        static let voiceMode = OxoRect(700, 11, 88, 28)
        // 2026-09: the EQ chip took the slot before Presets, then the VOICE
        // TUNING chip the one before EQ; everything from the MIDI-learn exit
        // chip to redo moved left by a chip width + gap (42) each time.
        // 2026-12: the HQ chip's slot (before VOICE TUNING) closed, so they
        // moved right by 42 again.
        static let volume = OxoRect(584, 11, 36, 28)
        /// Global SOLO indicator (only while a slot is solo'd). Shares its
        /// RIGHT edge with the MIDI-learn exit chip, at the very end of the
        /// preset-name zone (whose tail it hides behind its solid body). It is
        /// drawn BEFORE the exit chip and rides the same recSlotShift, so learn
        /// mode simply covers it — accepted: learn mode is a rare, temporary
        /// state, and the solos are still visible per slot.
        static let soloClear = OxoRect(526, 11, 32, 28)
        /// MIDI-learn exit button (learn mode only). Sits left of the volume
        /// knob, over the tail of the preset-name zone (solid background).
        /// OXO DRUMS ignores it: its chip spans undo / redo / REC instead
        /// (`OxoTopBar.exitMIDILearnRect`).
        static let exitMIDILearn = OxoRect(442, 11, 116, 28)
        static let undo = OxoRect(630, 11, 32, 28)
        static let redo = OxoRect(672, 11, 32, 28)
        /// VOICE TUNING dialog (tuning-fork icon), lit while the table is live.
        static let voiceTuning = OxoRect(714, 11, 32, 28)
        /// EQ dialog (full canvas, `EqHost`), lit while the EQ is ON.
        static let eq = OxoRect(756, 11, 32, 28)
        /// Live step-record toggle (sequencer ON only), left of the Sequencer
        /// chip. Hidden with the sequencer OFF: everything LEFT of it shifts
        /// right by its width + gap so the row shows no hole.
        static let rec = OxoRect(630, 11, 60, 28)
        static let presets = OxoRect(798, 11, 88, 28)
        static let save = OxoRect(896, 11, 76, 28)
        static let menu = OxoRect(982, 11, 32, 28)
    }

    // MARK: Rec group (meter / input toggle / input + monitor knobs)

    enum Rec {
        /// Bare LED meter: 7 segments, 11.33 wide, 2.39 gap, centred on the
        /// column (x 86.02). No scale, no ticks, no well (mockup).
        static let meterBars = OxoRect(39.19, 78, 93.67, 3)
        static let meterBarCount = 7
        static let meterBarWidth: CGFloat = 11.33
        static let meterBarStride: CGFloat = 13.72
        /// Instrument-AU notice ("cannot record") takes the meter's band and
        /// the free space above it, up to the panel's top padding: three
        /// 7.2pt lines, the advice ("insert as an effect") on the last.
        static let inputNotice = OxoRect(28.59, 56, 114.86, 34)
        static let inputToggle = OxoRect(28.59, 95, 114.86, 20)
        /// Knob bottoms (173.8) sit on the waveform block's bottom edge.
        static let knobInput = OxoRect(35.59, 127, 33, 46.8)
        static let knobMonitor = OxoRect(103.59, 127, 33, 46.8)
        /// Record button: full column width, on the wave-button row, same
        /// chrome as the wave buttons ("Rec" + red dot; red while recording).
        static let recordButton = OxoRect(28.59, Wave.buttonY, 114.86, Wave.buttonHeight)
    }

    // MARK: Slots (6 columns)

    enum Slots {
        static let firstX: CGFloat = 185.34
        static let stride: CGFloat = 39.985
        static let columnWidth: CGFloat = 30.39
        static let columnCount = SamplePreset.slotCount

        static func column(_ index: Int) -> CGFloat { firstX + stride * CGFloat(index) }

        static func selectLED(_ index: Int) -> OxoRect {
            OxoRect(column(index) + 7.19, 72.98, 16, 4)
        }
        static func selectPad(_ index: Int) -> OxoRect {
            OxoRect(column(index), 79.98, columnWidth, 28.8)
        }
        static func midiActivity(_ index: Int) -> OxoRect {
            OxoRect(column(index) + 7.19, 112.78, 16, 4)
        }
        static func triggerLED(_ index: Int) -> OxoRect {
            OxoRect(column(index) + 7.19, 126.37, 16, 4)
        }
        static func triggerPad(_ index: Int) -> OxoRect {
            OxoRect(column(index), 133.37, columnWidth, 28.8)
        }
        static func muteButton(_ index: Int) -> OxoRect {
            OxoRect(column(index), 185.78, columnWidth, 19.2)
        }
        static let muteDragZone = OxoRect(firstX, 185.78, stride * CGFloat(columnCount - 1) + columnWidth, 19.2)
    }

    /// Free-tier lock: covers the LFO, FILTER and ENV groups (mini row to
    /// just under the knobs), leaving TUNE and OUTPUT usable.
    static let unlockOverlay = OxoRect(
        Controls.speedKnob.x - 9, Controls.miniY - 3,
        Controls.releaseKnob.maxX + 14 - (Controls.speedKnob.x - 9),
        Controls.knobY + Controls.knobCellSize.height + 10 - (Controls.miniY - 3))

    // MARK: Sample group

    enum Sample {
        static let modelLabel = OxoRect(461.55, 77.98, 214.55, 28)
        static let modelFontSize: CGFloat = 26
        /// Preview affordance: a dim play triangle left of the SAMPLE label,
        /// hinting that pressing the title auditions the slot. Icon + label are
        /// ONE press target, LEADING-aligned in a row that starts icon + gap
        /// LEFT of `modelLabel.x`: "SAMPLE n" keeps the group's left edge
        /// (461.55, shared with the sample name and COPY below it) and the icon
        /// hangs off to its left, in the free space after the slot columns
        /// (they end at ~415.7, the group divider is at 438.16). Anchoring the
        /// group's RIGHT edge instead moved the icon whenever the slot digit's
        /// glyph width changed.
        static let modelPlayIconSize: CGFloat = 9
        static let modelPlayIconGap: CGFloat = 6
        /// Headroom on the RIGHT of the label column. "SAMPLE 4" measures ~208pt
        /// at Michroma 26 with the design's kerning, so the column alone
        /// (214.55, shared with the sample name below) left under a POINT of
        /// slack once the stroke bleed is counted — and the slot digit clipped
        /// at some window scales. The digit cannot be flush right anyway (the
        /// digits differ in width), so spend the free space here. Ceiling: the
        /// group divider at 698.59.
        static let modelLabelSlack: CGFloat = 20
        static let modelLabelRow = modelLabel
            .offsetBy(dx: -(modelPlayIconSize + modelPlayIconGap))
            .with(w: modelLabel.w + modelPlayIconSize + modelPlayIconGap + modelLabelSlack)
        static let nameZone = OxoRect(461.55, 135.98, 214.55, 19.19)
        static let editButton = OxoRect(633.55, 135.98, 42.55, 19.19)
        static let copyButton = OxoRect(461.55, 176.98, 48.17, 28)
        static let clearButton = OxoRect(516.11, 176.98, 52.98, 28)
        static let loadButton = OxoRect(575.48, 176.98, 47.59, 28)
        static let saveButton = OxoRect(629.47, 176.98, 46.63, 28)
    }

    // MARK: Sliders group (START / END / LOOP)

    enum Sliders {
        static let startLabel = OxoRect(721.98, 75.98, 273.42, 11)
        static let startTrack = OxoRect(721.98, 90.97, 232.42, 12.8)
        static let randomKnob = OxoRect(970.41, 90.38, 14, 14)
        static let randomLabel = OxoRect(959.41, 79.17, 36, 7.2)

        static let endLabel = OxoRect(721.98, 120.3, 273.42, 11)
        static let endTrack = OxoRect(721.98, 136.28, 232.42, 12.8)
        static let loopModeButton = OxoRect(963.41, 134.69, 28, 16)

        static let loopLabel = OxoRect(721.98, 166.61, 273.42, 11)
        static let loopTrack = OxoRect(721.98, 181.59, 232.42, 12.8)
        static let xfadeKnob = OxoRect(970.41, 181, 14, 14)
        static let xfadeLabel = OxoRect(959.41, 169.8, 36, 7.2)

        /// Handle: horizontal cap 20.8 x 6.4, centred on the track line.
        static let handleSize = CGSize(width: 20.8, height: 8)
        /// Ruler: inset 3.4 horizontally, 2.59 below the track.
        static func ruler(for track: OxoRect) -> OxoRect {
            OxoRect(track.x + 3.4, track.maxY + 2.59, track.w - 6.78, 6.39)
        }
    }

    // MARK: Controls row

    enum Controls {
        /// Knob cell: 33 wide, label (10) + 8 gap + dial (28.8).
        static let knobCellSize = CGSize(width: 33, height: 46.8)
        static let knobY: CGFloat = 263.2
        /// No row divider any more: the group labels moved up into the air.
        static let groupLabelY: CGFloat = 230
        static let groupLabelHeight: CGFloat = 9
        /// Mini toggles / mini knobs sit in the band between the group label
        /// and the knob labels, centred on the knob below (Sample rule).
        static let miniY: CGFloat = 245.2
        /// Knob stride inside a group (Sample).
        static let knobStride: CGFloat = 53

        static func knob(_ x: CGFloat) -> OxoRect {
            OxoRect(x, knobY, knobCellSize.width, knobCellSize.height)
        }
        static func groupLabel(_ x: CGFloat, _ w: CGFloat) -> OxoRect {
            OxoRect(x, groupLabelY, w, groupLabelHeight)
        }
        /// 49x14 chip centred over the knob cell at `knobX`.
        static func miniToggle(over knobX: CGFloat) -> OxoRect {
            OxoRect(knobX + (knobCellSize.width - 49) / 2, miniY, 49, 14)
        }
        /// 14x14 mini knob centred over the knob cell at `knobX`.
        static func miniKnob(over knobX: CGFloat) -> OxoRect {
            OxoRect(knobX + (knobCellSize.width - 14) / 2, miniY, 14, 14)
        }

        // Groups are laid out from the mockup: the first knob's x anchors the
        // group label, which runs to the last knob's right edge; the five
        // groups share the 28.59...995.41 span with ~30pt gaps between them.

        // MIDI (hidden in Simple: omni)
        static let midiLabel = groupLabel(28.59, 100)
        static let midiSeg = OxoRect(28.59, 257, 48, 35)
        static let midiSegLabel = OxoRect(28.59, 300, 48, 10)
        static let muteButton = OxoRect(96.59, 257.5, 48, 20)
        static let soloButton = OxoRect(96.59, 289.5, 48, 20)

        // TUNE: ROOT 7-seg in the MIDI 7-seg's column, then OCTAVE COARSE FINE.
        static let tuneLabel = groupLabel(28.59, 182.41)
        static let rootLabel = OxoRect(28.59, knobY, 27.33, 10)
        static let rootSeg = OxoRect(28.59, 283, 27.2, 25)
        static let octaveKnob = knob(72)
        static let coarseKnob = knob(72 + knobStride)
        static let fineKnob = knob(72 + knobStride * 2)
        /// ANALOG (VOICE TUNING amount), over FINE.
        static let analogKnob = miniKnob(over: fineKnob.x)
        // POLY/MONO over OCTAVE; PORTAMENTO (hidden) over COARSE.
        static let voiceModeToggle = miniToggle(over: octaveKnob.x)
        static let portamentoKnob = miniKnob(over: coarseKnob.x)
        /// POLY voice count chip (4 / 6 / 8), the same spot when POLY.
        static let voiceCountToggle = miniToggle(over: coarseKnob.x)

        // LFO (DELAY + FREE/TRIG hidden; SPEED/DEPTH/target stay)
        static let speedKnob = knob(241.5)
        static let depthKnob = knob(241.5 + knobStride)
        static let lfoLabel = groupLabel(speedKnob.x, depthKnob.maxX - speedKnob.x)
        static let lfoPhaseToggle = miniToggle(over: speedKnob.x)
        static let lfoTargetToggle = miniToggle(over: depthKnob.x)
        static let delayKnob = knob(depthKnob.x + knobStride)

        // FILTER
        static let hpfKnob = knob(358)
        static let gainKnob = knob(358 + knobStride)
        static let lpfKnob = knob(358 + knobStride * 2)
        static let resoKnob = knob(358 + knobStride * 3)
        static let envKnob = knob(358 + knobStride * 4)
        static let filterLabel = groupLabel(hpfKnob.x, envKnob.maxX - hpfKnob.x)
        /// FILTER ON/OFF (whole section bypass), over HPF.
        static let filterBypassToggle = miniToggle(over: hpfKnob.x)
        /// LPF slope chip (24 / 18 / 12 dB/oct), over GAIN.
        static let lpfSlopeToggle = miniToggle(over: gainKnob.x)
        /// KEY > LPF (keyboard tracking), over LPF.
        static let lpfKeyKnob = miniKnob(over: lpfKnob.x)
        /// TEMP debug: ladder bass compensation amount, over RES.
        static let bassCompKnob = miniKnob(over: resoKnob.x)
        /// VEL > ENV (velocity scales the filter ENV amount), over ENV.
        static let envVelKnob = miniKnob(over: envKnob.x)

        // SHAPE — ADSR
        static let attackKnob = knob(634)
        static let decayKnob = knob(634 + knobStride)
        static let sustainKnob = knob(634 + knobStride * 2)
        static let releaseKnob = knob(634 + knobStride * 3)
        static let shapeLabel = groupLabel(attackKnob.x, releaseKnob.maxX - attackKnob.x)
        /// ENV2 (the filter's own ADSR): one mini knob over each amp stage.
        static let env2AttackKnob = miniKnob(over: attackKnob.x)
        static let env2DecayKnob = miniKnob(over: decayKnob.x)
        static let env2SustainKnob = miniKnob(over: sustainKnob.x)
        static let env2ReleaseKnob = miniKnob(over: releaseKnob.x)
        /// The ENV knob's label strip: a tap cycles ENV / ENV2 / -ENV2.
        static let envSourceLabel = OxoRect(envKnob.x - 4, knobY, knobCellSize.width + 8, 11)

        // OUTPUT (Sample's positions)
        static let spreadKnob = knob(856.41)
        static let panKnob = knob(856.41 + knobStride)
        static let levelKnob = knob(856.41 + knobStride * 2)
        static let outputLabel = groupLabel(spreadKnob.x, levelKnob.maxX - spreadKnob.x)
        /// SAMPLE DELAY (one side delayed, bipolar), over PAN (the pad's
        /// output bus lives in the MIXER).
        static let sampleDelayKnob = miniKnob(over: panKnob.x)
        /// JUNO chorus mode chip (OFF / I / II), over SPREAD.
        static let chorusToggle = miniToggle(over: spreadKnob.x)
        static let levelVelKnob = miniKnob(over: levelKnob.x)
    }

    // MARK: Waveform strip (always visible) + START / END / LOOP column

    enum Wave {
        /// Marker gutter (18, arrows) + wave: 54...165. The Sample dialog's
        /// editor, inline (OxoInlineWaveform).
        static let areaHeight: CGFloat = 111
        /// The editor block: wave area + the info line under it (file name
        /// left, stats right), top-aligned.
        /// Right edge 893: leaves air before the START/END/LOOP labels,
        /// whose knobs share PAN's column (x 909.41).
        static let block = OxoRect(175, 54, 718, 126)
        /// "recording" pill, centred on the wave (gutter 18 + wave 93).
        static let recordingBadge = OxoRect(block.x + block.w / 2 - 120, block.y + 18 + 93 / 2 - 28, 240, 56)
        /// MIDI-learn hotspots for the TRIM START / TRIM END markers: the
        /// markers travel with the trim, so the zones sit at the two ends of
        /// the marker gutter (18 pt, top of the block) instead.
        static let trimStartLearn = OxoRect(block.x, block.y, 60, 18)
        static let trimEndLearn = OxoRect(block.maxX - 60, block.y, 60, 18)
        static let buttonY: CGFloat = 190
        static let buttonHeight: CGFloat = 26
        static let buttonCornerRadius: CGFloat = 2
        /// EDIT (opens the full-size audio editor; replaced Mono + Trim).
        static let edit = OxoRect(175, buttonY, 60, buttonHeight)
        /// OXO DRUMS: TRIM (the sample cut to its START / END markers), 6pt
        /// after EDIT; the row after it moved right by Clear's 66pt (Clear is
        /// hidden, `SimpleFeatures.showsWaveClearLoadButtons`).
        static let trim = OxoRect(241, buttonY, 60, buttonHeight)
        /// Sample dialog's GAIN drag field (no label), 6pt after TRIM.
        static let gain = OxoRect(307, buttonY, 96, buttonHeight)
        /// "Single cycle" wavetable-browsing field (lock icon + OFF/256…4096), 6pt after GAIN.
        static let singleCycle = OxoRect(409, buttonY, 84, buttonHeight)
        /// Wave POSITION slider (wavetable mode only): Sample's START slider
        /// chrome (track + ruler below, `OxoL.Sliders`), filling the air
        /// between the single-cycle chip (ends 493) and EQ (753) with 12pt
        /// margins, track + ruler centred on the button row. No label.
        static let wavePositionTrack = OxoRect(
            505, buttonY + (buttonHeight - (12.8 + 2.59 + 6.39)) / 2, 236, 12.8)
        static let clear = OxoRect(687, buttonY, 60, buttonHeight)
        static let load = OxoRect(753, buttonY, 60, buttonHeight)
        static let prev = OxoRect(819, buttonY, 34, buttonHeight)
        static let next = OxoRect(859, buttonY, 34, buttonHeight)
        // Purple knobs in PAN's column (same x as Controls.panKnob): START
        // flush with the wave top, LOOP's dial bottom on the button row's
        // bottom, END half-way. RANDOM / loop mode / X-FADE minis share a
        // column centred at x 980.5 and sit on the dial centres (knob y + 32.4).
        static let knobX: CGFloat = 909.41
        static let startKnob = OxoRect(knobX, 54, 33, 46.8)
        static let endKnob = OxoRect(knobX, 112.6, 33, 46.8)
        static let loopKnob = OxoRect(knobX, 171.2, 33, 46.8)
        static let randomLabel = OxoRect(962.5, 68.4, 36, 7.2)
        static let randomKnob = OxoRect(973.5, 79.4, 14, 14)
        static let loopMode = OxoRect(966.5, 137, 28, 16)
        static let xfadeLabel = OxoRect(962.5, 185.6, 36, 7.2)
        static let xfadeKnob = OxoRect(973.5, 196.6, 14, 14)
    }
}
