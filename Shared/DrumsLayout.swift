//
//  DrumsLayout.swift
//  Oxo Drums — SINGLE SOURCE OF TRUTH for the Drums canvas geometry.
//
//  Absolute rects in the Drums design space, like Simple's `OxoL` (which
//  stays the truth INSIDE the Simple panel: that panel is Simple's 1024x335
//  canvas at 100 %, offset to `simpleOrigin`, its own top bar hidden — the
//  Drums top bar spans the whole width and draws Simple's chips itself).
//
//  Canvas (see AGENTS.md "Step 6 plan"): a pads column on the left (Browser
//  above the 4 x 4 Pads grid) and the 1024-wide Simple panel bottom-right
//  under the Sequencer.
//
//    0        336                                  1360
//    +--------+-----------------------------------+  0
//    | OXO name | M S [1] .. M S [4]  rec presets |  50   top bar
//    +--------+-----------------------------------+
//    | Browser| Resync swing [Scene 1..8] grid Copy Swap |  98   scene bar
//    |        +-----------------------------------+
//    |        |            Sequencer              |
//    +--------+-----------------------------------+  568
//    | Pads   |          Oxo Simple panel         |
//    +--------+-----------------------------------+  853
//

import SwiftUI

enum DrumsL {
#if os(iOS)
    /// iPAD: a VIRTUAL canvas (`DrumsPadRootView` shows its zones apart):
    /// the plug-in's columns, the sequencer taller (`DrumsPadL`), the 8 x 2
    /// pads under everything (full width) — every zone a distinct rect, so
    /// a canvas point names its zone (`DrumsPadZoneMap`).
    static let canvasWidth: CGFloat = 1360
    static var canvas: OxoRect { OxoRect(0, 0, canvasWidth, pads.maxY) }
#else
    static let canvas = OxoRect(0, 0, 1360, 805 + sceneBarHeight)
#endif

    /// The Drums top bar is Simple's row (its panel starts at y 49.98).
    static let topBarHeight: CGFloat = OxoL.panel.y
    static let padsColumnWidth: CGFloat = 336
    /// The SCENE BAR (Sample's scene row) sits between the top bar and the
    /// Sequencer, over the sequencer column only; the Browser runs beside it.
    static let sceneBarHeight: CGFloat = 48
#if os(iOS)
    /// iPAD: under the PATTERNS row (the plug-in's 568 with its row sizes).
    static var bottomZoneY: CGFloat { Sequencer.patternsY + Sequencer.rowChipHeight + 16 }
#else
    static let bottomZoneY: CGFloat = 520 + sceneBarHeight
#endif
    /// Where the panels start (under the top bar).
    static let panelsY: CGFloat = topBarHeight
    static let sequencerY: CGFloat = panelsY + sceneBarHeight

    // MARK: Zones

#if os(iOS)
    static var topBar: OxoRect { OxoRect(0, 0, canvasWidth, topBarHeight) }
    /// iPAD: as tall as the room between the top bar and the pads.
    static var browser: OxoRect { OxoRect(0, panelsY, padsColumnWidth, DrumsPadL.browserDesignHeight) }
    static var sceneBar: OxoRect { OxoRect(padsColumnWidth, panelsY, canvasWidth - padsColumnWidth, sceneBarHeight) }
    static var sequencer: OxoRect {
        OxoRect(padsColumnWidth, sequencerY, canvasWidth - padsColumnWidth, bottomZoneY - sequencerY)
    }
    /// iPAD: 8 x 2, full width, under the sampler.
    static var pads: OxoRect { OxoRect(0, simplePanel.maxY, canvasWidth, DrumsPadL.padsHeight) }
    /// iPAD: the scrolled SEQUENCER + SAMPLER column (scene bar to the
    /// Simple panel's bottom).
    static var column: OxoRect { OxoRect(padsColumnWidth, panelsY, canvasWidth - padsColumnWidth, simplePanel.maxY - panelsY) }

    static var simpleOrigin: CGPoint { CGPoint(x: padsColumnWidth, y: bottomZoneY - OxoL.panel.y) }
    static var simplePanel: OxoRect { OxoRect(simpleOrigin.x, simpleOrigin.y, OxoL.app.w, OxoL.app.h) }
    static var samplerZone: OxoRect {
        OxoRect(padsColumnWidth, bottomZoneY, canvasWidth - padsColumnWidth, OxoL.app.h - OxoL.panel.y)
    }
#else
    static let topBar = OxoRect(0, 0, canvas.w, topBarHeight)
    static let browser = OxoRect(0, panelsY, padsColumnWidth, bottomZoneY - panelsY)
    static let sceneBar = OxoRect(padsColumnWidth, panelsY, canvas.w - padsColumnWidth, sceneBarHeight)
    static let sequencer = OxoRect(padsColumnWidth, sequencerY, canvas.w - padsColumnWidth, bottomZoneY - sequencerY)
    static let pads = OxoRect(0, bottomZoneY, padsColumnWidth, canvas.h - bottomZoneY)

    /// Where Simple's canvas origin lands: its panel plate (y 49.98) on the
    /// bottom zone's top edge, its right edge on the canvas' right edge.
    static let simpleOrigin = CGPoint(x: padsColumnWidth, y: bottomZoneY - OxoL.panel.y)
    static let simplePanel = OxoRect(simpleOrigin.x, simpleOrigin.y, OxoL.app.w, OxoL.app.h)
    /// The VISIBLE sampler zone (the plate, below the sequencer): the EQ and
    /// audio editor fill this, not the whole canvas.
    static let samplerZone = OxoRect(padsColumnWidth, bottomZoneY, canvas.w - padsColumnWidth, canvas.h - bottomZoneY)
#endif

    /// A Simple-canvas rect in Drums coordinates.
    static func simple(_ rect: OxoRect) -> OxoRect {
        rect.offsetBy(dx: simpleOrigin.x, dy: simpleOrigin.y)
    }

    // MARK: Top bar

    enum TopBar {
        /// Simple's `OxoTopBar` is placed at the panel's x offset (so its
        /// right-hand chips + dropdown anchors line up with the canvas edge)
        /// and its left group shifted back to the canvas' left edge.
        static let simpleBarX: CGFloat = DrumsL.padsColumnWidth
        static let leftGroupShift: CGFloat = -DrumsL.padsColumnWidth
        /// The right group, from the right edge with the row's 10 pt gaps:
        /// menu, Save (Simple's, at their OxoL places; the Presets button is
        /// GONE and its slot closed — `presetsSlotShift`), then the Drums
        /// chips MIDI IN CAPTURE (Sample's keyboard glyph, `OxoL.TopBar
        /// .midiInCapture` size) and REC (live step record; RESYNC moved to
        /// the scene bar), then Simple's redo / undo / volume / exit-MIDI-
        /// learn, which `OxoTopBar` slides left by `insertedChipsWidth` and
        /// right by the closed slots (see its `recSlotShift`).
        static let chipGap: CGFloat = 10
        /// Simple's Presets chip slot, closed: everything left of Save moves
        /// right by this much.
        static let presetsSlotShift: CGFloat = OxoL.TopBar.presets.w + chipGap
        static let midiInCapture = OxoRect(simpleBarX + OxoL.TopBar.save.x - chipGap - OxoL.TopBar.midiInCapture.w,
                                           OxoL.TopBar.menu.y, OxoL.TopBar.midiInCapture.w, OxoL.TopBar.menu.h)
        static let rec = OxoRect(midiInCapture.x - chipGap - 52, OxoL.TopBar.menu.y, 52, OxoL.TopBar.menu.h)
        static let insertedChipsWidth: CGFloat = midiInCapture.w + chipGap + rec.w + chipGap
        /// The preset name sits over the Browser's FILES column: same left
        /// edge, same width — Simple's rect is replaced
        /// (`OxoTopBar.presetNameRect`). No size line under it (removed
        /// 2026-09-29).
        static var presetName: OxoRect { OxoRect(Browser.filesColumn.x, OxoL.TopBar.presetName.y, Browser.filesColumn.w, OxoL.TopBar.presetName.h) }
    }

    // MARK: Engines (M [1] o ... M [4] o in the top bar, from the sequencer's left edge)

    enum Engines {
        static let count = DrumsStore.engineCount
        /// The chips share the top-bar row (UNDO's height). A square M
        /// (no track SOLO: 4 tracks, mute the others) left of each tab, a
        /// bit shorter than it; the ENGINE LEVEL knob (the master volume's
        /// 16 pt knob in a 20 pt hit box) after the tab. The first M lines
        /// up with the sequencer's left edge (the pad names).
        static let row = TrackRow(
            left: DrumsL.Sequencer.left, chipY: OxoL.TopBar.undo.y, chipHeight: OxoL.TopBar.undo.h,
            toggleSize: 22, toggleGap: 6,
            tabWidth: 69, levelGap: 4, levelWidth: 20, groupGap: 22)
        static var chipHeight: CGFloat { row.chipHeight }
        static var levelWidth: CGFloat { row.levelWidth }
        static func tab(_ engine: Int) -> OxoRect { row.tab(engine) }
        /// The track tab under a canvas point, if any (a `.oxdtrack` drop).
        static func track(at point: CGPoint) -> Int? { row.track(at: point) }
        static var surface: OxoRect { row.surface }

        /// The MIXER button, one group gap after track 4's level knob.
        static var mixerButton: OxoRect { OxoRect(surface.maxX + row.groupGap, row.chipY, 32, chipHeight) }
    }

    /// The 4 track groups (square M, tab, level knob) of a row: the top
    /// bar's (`Engines.row`) and the mixer's roomier one (`Mixer.trackRow`).
    struct TrackRow {
        var left: CGFloat
        let chipY: CGFloat
        let chipHeight: CGFloat
        let toggleSize: CGFloat
        let toggleGap: CGFloat
        let tabWidth: CGFloat
        let levelGap: CGFloat
        let levelWidth: CGFloat
        let groupGap: CGFloat

        var count: Int { DrumsStore.engineCount }
        var groupWidth: CGFloat { toggleSize + toggleGap + tabWidth + levelGap + levelWidth }
        var width: CGFloat { CGFloat(count) * groupWidth + CGFloat(count - 1) * groupGap }
        func groupX(_ engine: Int) -> CGFloat { left + CGFloat(engine) * (groupWidth + groupGap) }
        func level(_ engine: Int) -> OxoRect {
            OxoRect(groupX(engine) + toggleSize + toggleGap + tabWidth + levelGap, chipY, levelWidth, chipHeight)
        }
        func mute(_ engine: Int) -> OxoRect {
            OxoRect(groupX(engine), chipY + (chipHeight - toggleSize) / 2, toggleSize, toggleSize)
        }
        func tab(_ engine: Int) -> OxoRect { OxoRect(groupX(engine) + toggleSize + toggleGap, chipY, tabWidth, chipHeight) }
        func track(at point: CGPoint) -> Int? {
            (0..<count).first { engine in
                let rect = tab(engine)
                return point.x >= rect.x && point.x < rect.maxX && point.y >= rect.y && point.y < rect.maxY
            }
        }
        /// One gesture surface over the whole row (press + horizontal drag
        /// paints M across engines, like the sequencer's columns).
        var surface: OxoRect { OxoRect(left, chipY, width, chipHeight) }

        enum Part { case mute, tab }
        /// The engine whose group holds the surface-local x (gaps count for
        /// the group on their left so a swipe never drops out).
        func engine(atX x: CGFloat) -> Int? {
            guard x >= 0 else { return nil }
            let index = Int(x / (groupWidth + groupGap))
            return index < count ? index : nil
        }
        /// A surface-local point's part: M up to halfway into the gap.
        func part(at point: CGPoint) -> Part {
            let localX = point.x - CGFloat(engine(atX: point.x) ?? 0) * (groupWidth + groupGap)
            return localX < toggleSize + toggleGap / 2 ? .mute : .tab
        }
    }

    // MARK: Mixer (over the scene bar + sequencer: the 4 tracks, the selected
    // track's 16 pad rows, its kit's 3 send effects)

    enum Mixer {
        /// The scene bar AND the sequencer (the scene bar hides under it):
        /// from the Browser plate's top (the scene chips' top - 2) down.
        static var plate: OxoRect {
            let top = Scenes.chipY - 2
            return OxoRect(Sequencer.plate.x, top, Sequencer.plate.w, Sequencer.plate.maxY - top)
        }
        /// The track row: 4 roomier groups than the top bar's, centred, each
        /// tab with its OUTPUT chip above it.
        static let outputChipHeight: CGFloat = 13
        static let outputChipGap: CGFloat = 8
        static var tracksY: CGFloat { plate.y + 39 }
        /// The OUTPUT chips' / EQ buttons' row, above the tabs.
        static var outputY: CGFloat { tracksY - outputChipHeight - outputChipGap }
        static var trackRow: TrackRow {
            var row = TrackRow(
                left: 0, chipY: tracksY, chipHeight: Engines.chipHeight, toggleSize: 22, toggleGap: 8,
                tabWidth: 92, levelGap: 8, levelWidth: 24, groupGap: 40)
            row.left = plate.x + (plate.w - row.width) / 2
            return row
        }
        static func trackOutput(_ engine: Int) -> OxoRect {
            let tab = trackRow.tab(engine)
            return OxoRect(tab.x, outputY, tab.w, outputChipHeight)
        }
        /// CLOSE (hides the mixer, the top bar's button follows): top-aligned
        /// with the track row's plate, right edge on the scene bar's Swap.
        static var close: OxoRect { OxoRect(DrumsL.Sequencer.right - 64, tracksPlate.y, 64, Scenes.chipHeight) }
        /// The track's EQ button, above its level knob (the OUTPUT chip's row).
        static func trackEq(_ engine: Int) -> OxoRect {
            let level = trackRow.level(engine)
            return OxoRect(level.x, outputY, level.w, outputChipHeight)
        }
        /// The open TRACK EQ over the strips: the sampler zone's size (the
        /// Simple panel's EQ), centred under the track row like the grid.
        static var eq: OxoRect {
            let zone = DrumsL.samplerZone
            return OxoRect(zone.x, tracksPlate.maxY + (plate.maxY - tracksPlate.maxY - zone.h) / 2, zone.w, zone.h)
        }
        /// The open DELAY FEEDBACK EQ: the track EQ's height and place, the
        /// mixer's width.
        static var delayEq: OxoRect { OxoRect(plate.x, eq.y, plate.w, eq.h) }
        /// The top bar's background behind the row (OUTPUT chips included),
        /// so the tabs keep their top-bar contrast.
        static var tracksPlate: OxoRect {
            let surface = trackRow.surface
            return OxoRect(surface.x - 16, outputY - 10, surface.w + 32, surface.maxY - outputY + 20)
        }

        /// The PAD ROWS (the sequencer's order: Pad 16 on top) under a
        /// column header, filling the plate under the track row: name, M,
        /// S (the sequencer's columns), LEVEL, the three SENDS, OUTPUT.
        static var headerY: CGFloat { tracksPlate.maxY + 8 }
        static let headerHeight: CGFloat = 12
        static var rowsY: CGFloat { headerY + headerHeight + 4 }
        static var rowsBottom: CGFloat { plate.maxY - 8 }
        static var rowHeight: CGFloat { ((rowsBottom - rowsY) / CGFloat(Sequencer.rowCount)).rounded(.down) }
        static let left: CGFloat = Sequencer.left
        /// M at the sequencer's column, S further right than there (a
        /// wider gap for fingers); the knobs stay on the sequencer's grid.
        static let muteX: CGFloat = Sequencer.muteX
        static let toggleGap: CGFloat = 12
        static let soloX: CGFloat = muteX + Sequencer.toggleWidth + toggleGap
        /// The knob columns' centres: LEVEL, then FX A, B, C.
        static let knobColumnX: CGFloat = Sequencer.gridX + 28
        static let knobColumnStride: CGFloat = 58
        static func knobColumnCentre(_ column: Int) -> CGFloat { knobColumnX + CGFloat(column) * knobColumnStride }
        static let outputWidth: CGFloat = 64
        static var outputX: CGFloat { knobColumnCentre(3) + 34 }
        static var rowsRight: CGFloat { outputX + outputWidth + 8 }
        static func row(ofPad pad: Int) -> Int { Sequencer.rowCount - 1 - pad }
        /// A whole pad row: the selection / wash / hit band.
        static func cell(_ pad: Int) -> OxoRect {
            OxoRect(left, rowsY + CGFloat(row(ofPad: pad)) * rowHeight, rowsRight - left, rowHeight)
        }
        static var rowsArea: OxoRect { OxoRect(left, rowsY, rowsRight - left, rowHeight * CGFloat(Sequencer.rowCount)) }
        /// The pad whose row holds a canvas point, if any.
        static func pad(at point: CGPoint) -> Int? {
            (0..<DrumsStore.padsPerEngine).first { cell($0).cgRect.contains(point) }
        }
        // Inside a row (canvas rects).
        static func name(_ pad: Int) -> OxoRect { let c = cell(pad); return OxoRect(c.x, c.y, Sequencer.nameWidth, c.h) }
        static func activity(_ pad: Int) -> OxoRect {
            let c = cell(pad)
            return OxoRect(c.x + 6, c.maxY - 4, Pads.activityWidth, 2)
        }
        static func mute(_ pad: Int) -> OxoRect { let c = cell(pad); return OxoRect(muteX, c.y + 4, Sequencer.toggleWidth, c.h - 8) }
        static func solo(_ pad: Int) -> OxoRect { let c = cell(pad); return OxoRect(soloX, c.y + 4, Sequencer.toggleWidth, c.h - 8) }
        /// The M / S touch targets: the whole row height, half the gap
        /// between them, 4 more outside.
        static func muteHit(_ pad: Int) -> OxoRect { let c = cell(pad); return OxoRect(muteX - 4, c.y, Sequencer.toggleWidth + 4 + toggleGap / 2, c.h) }
        static func soloHit(_ pad: Int) -> OxoRect { let c = cell(pad); return OxoRect(soloX - toggleGap / 2, c.y, Sequencer.toggleWidth + toggleGap / 2 + 4, c.h) }
        /// The M / S columns' drag surfaces: every row's hit rect stacked.
        static var muteColumn: OxoRect { let h = muteHit(0); return OxoRect(h.x, rowsY, h.w, rowHeight * CGFloat(Sequencer.rowCount)) }
        static var soloColumn: OxoRect { let h = soloHit(0); return OxoRect(h.x, rowsY, h.w, rowHeight * CGFloat(Sequencer.rowCount)) }
        /// The very dim rule between two groups of 4 pads (`index` 1..3),
        /// from past the activity lines to the rows' right edge.
        static let groupSize = 4
        static var groupLineCount: Int { Sequencer.rowCount / groupSize - 1 }
        static var groupLineX: CGFloat { left + 6 + Pads.activityWidth + 18 }
        static func groupLine(_ index: Int) -> OxoRect {
            OxoRect(groupLineX, rowsY + CGFloat(index * groupSize) * rowHeight - 0.5, rowsRight - groupLineX, 1)
        }
        /// Knob column `column` (0 LEVEL, 1..3 FX A..C) of a row.
        static func knob(_ pad: Int, column: Int) -> OxoRect {
            let c = cell(pad)
            return OxoRect(knobColumnCentre(column) - 20, c.y, 40, c.h)
        }
        static func output(_ pad: Int) -> OxoRect {
            let c = cell(pad)
            return OxoRect(outputX, c.y + (c.h - 13) / 2, outputWidth, 13)
        }
        static func header(column: Int) -> OxoRect { OxoRect(knobColumnCentre(column) - 25, headerY, 50, headerHeight) }
        static var outputHeader: OxoRect { OxoRect(outputX, headerY, outputWidth, headerHeight) }
        /// TRIGGER SAMPLE over the pad names (the pads bar's chip, same state).
        static var triggerChip: OxoRect {
            OxoRect(left + 4, headerY + (headerHeight - Pads.barHeight) / 2, Pads.triggerChipWidth, Pads.barHeight)
        }
        /// The rule between the rows and the FX.
        static var divider: OxoRect { OxoRect(rowsRight + 12, headerY, 1, rowsBottom - headerY) }
        /// The rows' click / rectangle surface (under their controls).
        static var selectionSurface: OxoRect { OxoRect(plate.x, headerY, divider.x - plate.x, rowsBottom - headerY) }

        /// The SEND EFFECTS: three stacked sections right of the rows.
        static var fxArea: OxoRect {
            let x = divider.maxX + 16
            return OxoRect(x, headerY, Sequencer.right - 4 - x, rowsBottom - headerY)
        }
        static let fxGap: CGFloat = 10
        static func fxSection(_ fx: Int) -> OxoRect {
            let height = ((fxArea.h - fxGap * 2) / 3).rounded(.down)
            return OxoRect(fxArea.x, fxArea.y + CGFloat(fx) * (height + fxGap), fxArea.w, height)
        }
        static let fxTitleHeight: CGFloat = 18
        static func fxTitle(_ fx: Int) -> OxoRect { let s = fxSection(fx); return OxoRect(s.x, s.y, s.w, fxTitleHeight) }
        /// The section's big knobs (the sampler's knob cell), left to right.
        static let fxKnobStride: CGFloat = 60
        static func fxKnob(_ fx: Int, _ index: Int) -> OxoRect {
            let s = fxSection(fx)
            let cell = OxoL.Controls.knobCellSize
            let top = s.y + fxTitleHeight + (s.h - fxTitleHeight - cell.height) / 2 + 8
            return OxoRect(s.x + 14 + CGFloat(index) * fxKnobStride, top, cell.width, cell.height)
        }
        /// A switch chip over knob `index` (the sampler's chip row: CHORUS over SPREAD).
        static func fxChip(_ fx: Int, over index: Int) -> OxoRect {
            let knob = fxKnob(fx, index)
            return OxoRect(knob.x + (knob.w - 49) / 2, knob.y - 20, 49, 14)
        }
        /// A track EQ button's size (`trackEq`) over knob `index`, centred on
        /// the chip row (FX B's FEEDBACK EQ).
        static func fxEqButton(_ fx: Int, over index: Int) -> OxoRect {
            let chip = fxChip(fx, over: index)
            let w = Engines.levelWidth, h = outputChipHeight
            return OxoRect(chip.x + (chip.w - w) / 2, chip.y + (chip.h - h) / 2, w, h)
        }
        /// The two CROSS SENDS (into the other FX), stacked at the right edge:
        /// label over a `fxCrossKnobSize` knob, `fxCrossPair` apart.
        static let fxCrossKnobSize: CGFloat = 20
        static let fxCrossPair: CGFloat = 50
        static func fxCross(_ fx: Int, slot: Int) -> OxoRect {
            let s = fxSection(fx)
            let body = s.h - fxTitleHeight
            let used = fxCrossPair + 14 + fxCrossKnobSize
            let top = s.y + fxTitleHeight + (body - used) / 2
            return OxoRect(s.maxX - 44, top + CGFloat(slot) * fxCrossPair, 40, 14 + fxCrossKnobSize)
        }
        /// The phaser's STAGES menu (a 3 x 2 grid of 1..6) in knob slot
        /// `index`: under the knob label, where the dial would be.
        static let fxStagesWidth: CGFloat = 48
        static func fxStages(_ fx: Int, _ index: Int) -> OxoRect {
            let knob = fxKnob(fx, index)
            return OxoRect(knob.x + (knob.w - fxStagesWidth) / 2, knob.y + 18, fxStagesWidth, 28.8)
        }
        static func fxStagesCell(_ fx: Int, _ index: Int, stage: Int) -> OxoRect {
            let grid = fxStages(fx, index)
            let gap: CGFloat = 2
            let w = (grid.w - gap * 2) / 3, h = (grid.h - gap) / 2
            let column = (stage - 1) % 3, row = (stage - 1) / 3
            return OxoRect(grid.x + CGFloat(column) * (w + gap), grid.y + CGFloat(row) * (h + gap), w, h)
        }
    }

    // MARK: Browser (FOLDERS column beside the FILES column, the LOAD dialog shrunk)

    enum Browser {
#if os(iOS)
        /// iPAD: under the "< HIDE BROWSER" header (`hideHeader`); the
        /// zone's height follows the window (`DrumsPadL.browserDesignHeight`).
        static var plateY: CGFloat { DrumsL.browser.y + DrumsPadL.browserHeaderHeight }
        static var plate: OxoRect {
            OxoRect(DrumsL.browser.x + 10, plateY, DrumsL.browser.w - 20, DrumsL.browser.maxY - 10 - plateY)
        }
        static var hideHeader: OxoRect { OxoRect(plate.x, DrumsL.browser.y, plate.w, DrumsPadL.browserHeaderHeight) }
        static let rowHeight: CGFloat = DrumsPadL.browserRowHeight
#else
        /// Top = the scene chips' top minus 2 (the bottom stays put).
        static let plateY: CGFloat = DrumsL.Scenes.chipY - 2
        static let plate = OxoRect(DrumsL.browser.x + 10, plateY, DrumsL.browser.w - 20, DrumsL.browser.maxY - 10 - plateY)
        static let rowHeight: CGFloat = 20
#endif
#if os(iOS)
        /// iPAD: taller, so the finger-sized search field sits inside it.
        static let headerHeight: CGFloat = 32
#else
        static let headerHeight: CGFloat = 24
#endif
        /// The footers' chips (ADD, AUTOLOAD, PREVIEW) and the search field
        /// grow by this (iPad: finger-sized).
#if os(iOS)
        static let chipScale: CGFloat = 1.6
#else
        static let chipScale: CGFloat = 1
#endif
        static let sideMargin: CGFloat = 6
        static let columnGap: CGFloat = 6
        static let foldersWidth: CGFloat = 112
        static var foldersColumn: OxoRect { OxoRect(plate.x, plate.y, foldersWidth, plate.h) }
        static var filesColumn: OxoRect {
            OxoRect(foldersColumn.maxX + columnGap, plate.y, plate.maxX - foldersColumn.maxX - columnGap, plate.h)
        }
        /// Bottom bars (same chrome as the title bars) carry the buttons:
        /// FOLDERS: ADD; FILES: AUTOLOAD, preview level, PREVIEW.
        static let footerHeight: CGFloat = 20 * chipScale
        static var foldersHeader: OxoRect { OxoRect(foldersColumn.x, plate.y, foldersColumn.w, headerHeight) }
        static var foldersFooter: OxoRect { OxoRect(foldersColumn.x, plate.maxY - footerHeight, foldersColumn.w, footerHeight) }
        static var folders: OxoRect { OxoRect(foldersColumn.x, foldersHeader.maxY, foldersColumn.w, foldersFooter.y - foldersHeader.maxY) }
        static var filesHeader: OxoRect { OxoRect(filesColumn.x, plate.y, filesColumn.w, headerHeight) }
        /// The FILES header: refresh (in the rows' icon column), FILES (on
        /// the rows' names), folder name, then the search field (a pill,
        /// vertically centred) close to the column's right edge:
        /// `searchFieldInset` from it.
        static let searchFieldWidth: CGFloat = 69 * (chipScale + 1) / 2
        static let searchFieldHeight: CGFloat = 18 * (chipScale + 1) / 2
        static let searchFontSize: CGFloat = 11 * (chipScale + 1) / 2
        static let searchFieldInset: CGFloat = 4
        static let searchFieldRadius: CGFloat = searchFieldHeight / 2
        static var searchField: OxoRect {
            OxoRect(filesHeader.maxX - searchFieldInset - searchFieldWidth,
                    filesHeader.y + (headerHeight - searchFieldHeight) / 2, searchFieldWidth, searchFieldHeight)
        }
        /// The rows' icon column (the refresh button sits in it).
        static let iconColumnWidth: CGFloat = 16
        static var filesFooter: OxoRect { OxoRect(filesColumn.x, plate.maxY - footerHeight, filesColumn.w, footerHeight) }
        static var parentRow: OxoRect { OxoRect(filesColumn.x, filesHeader.maxY, filesColumn.w, rowHeight) }
        static var files: OxoRect { OxoRect(filesColumn.x, parentRow.maxY, filesColumn.w, filesFooter.y - parentRow.maxY) }
        static let factoryBannerWidth: CGFloat = 186
        static let factoryBannerHeight: CGFloat = 132
        static let factoryBannerTopMargin: CGFloat = 10
        static let factoryBannerBottomMargin: CGFloat = 10
    }

    // MARK: Sequencer (16 gate rows, one parameter lane, PATTERN + PATTERNS rows)

    enum Sequencer {
        static let plate = OxoRect(DrumsL.sequencer.x + 10, DrumsL.sequencer.y, DrumsL.sequencer.w - 10, DrumsL.sequencer.h - 10)
        static let left: CGFloat = plate.x + 6           // 352
        static let right: CGFloat = plate.maxX - 6        // 1344

        static let rulerY: CGFloat = DrumsL.sequencerY + 10     // 108
        static let rulerHeight: CGFloat = 12
        static let rowsY: CGFloat = DrumsL.sequencerY + 24      // 122
#if os(iOS)
        static let rowHeight: CGFloat = DrumsPadL.sequencerRowHeight
#else
        static let rowHeight: CGFloat = 19
#endif
        static let rowCount = 16
        static var rowsMaxY: CGFloat { rowsY + rowHeight * CGFloat(rowCount) }   // 416

#if os(iOS)
        static let nameWidth: CGFloat = 58
        static let toggleWidth: CGFloat = 14
        static let toggleGap: CGFloat = 10
#else
        static let nameWidth: CGFloat = 68
        static let toggleWidth: CGFloat = 12
        static let toggleGap: CGFloat = 4
#endif
        static let muteX: CGFloat = left + nameWidth + 4
        static let soloX: CGFloat = muteX + toggleWidth + toggleGap
        static let gridX: CGFloat = soloX + toggleWidth + 6 // 458
        static var gridWidth: CGFloat { right - gridX }
        static let columns = DrumsStore.stepsPerPage
        static var stepStride: CGFloat { gridWidth / CGFloat(columns) }
        /// Cells ARE the grid (lines between them); an active step is drawn
        /// inset inside its cell.
        static let stepGap: CGFloat = 0
        static let rowGap: CGFloat = 0
        static let stepInsetX: CGFloat = 3
        static let stepInsetY: CGFloat = 3
        static let laneInsetX: CGFloat = 3

        /// Row 0 = Pad 16 (top) ... row 15 = Pad 1.
        static func row(ofPad pad: Int) -> Int { rowCount - 1 - pad }
        static func pad(ofRow row: Int) -> Int { rowCount - 1 - row }

#if os(iOS)
        /// iPAD: row height when the parameter lane is collapsed (reclaims the
        /// lane's height + 4 pt gap so total sequencer height stays fixed).
        static let collapsedRowHeight: CGFloat = (laneY + laneHeight - rowsY) / CGFloat(rowCount)
        static func rowHeight(laneOpen: CGFloat) -> CGFloat {
            collapsedRowHeight + (rowHeight - collapsedRowHeight) * laneOpen
        }
        static func rowHeight(for drums: DrumsStore) -> CGFloat {
            rowHeight(laneOpen: drums.laneExpanded ? 1 : 0)
        }
        /// Visible slice of the parameter lane during collapse/expand (bottom
        /// anchored above the PATTERN row).
        static func laneClip(laneOpen: CGFloat) -> OxoRect {
            let h = laneHeight * laneOpen
            return OxoRect(plate.x, laneY + laneHeight - h, plate.w, h)
        }
#else
        static func rowHeight(laneOpen _: CGFloat) -> CGFloat { rowHeight }
        static func rowHeight(for _: DrumsStore) -> CGFloat { rowHeight }
#endif

        static func name(row: Int, rowHeight h: CGFloat = rowHeight) -> OxoRect {
            OxoRect(left, rowsY + CGFloat(row) * h, nameWidth, h)
        }
        static func mute(row: Int, rowHeight h: CGFloat = rowHeight) -> OxoRect {
#if os(iOS)
            let boxH = min(h - 6, 16)
            return OxoRect(muteX, rowsY + CGFloat(row) * h + (h - boxH) / 2, toggleWidth, boxH)
#else
            OxoRect(muteX, rowsY + CGFloat(row) * h + 3, toggleWidth, h - 6)
#endif
        }
        static func solo(row: Int, rowHeight h: CGFloat = rowHeight) -> OxoRect {
#if os(iOS)
            let boxH = min(h - 6, 16)
            return OxoRect(soloX, rowsY + CGFloat(row) * h + (h - boxH) / 2, toggleWidth, boxH)
#else
            OxoRect(soloX, rowsY + CGFloat(row) * h + 3, toggleWidth, h - 6)
#endif
        }
        /// The whole M / S columns: one paint gesture each (press + drag
        /// across rows).
        static func muteColumn(rowHeight h: CGFloat = rowHeight) -> OxoRect {
#if os(iOS)
            OxoRect(muteX - 4, rowsY, toggleWidth + 4 + toggleGap / 2, h * CGFloat(rowCount))
#else
            OxoRect(muteX, rowsY, toggleWidth, h * CGFloat(rowCount))
#endif
        }
        static func soloColumn(rowHeight h: CGFloat = rowHeight) -> OxoRect {
#if os(iOS)
            OxoRect(soloX - toggleGap / 2, rowsY, toggleWidth + toggleGap / 2 + 4, h * CGFloat(rowCount))
#else
            OxoRect(soloX, rowsY, toggleWidth, h * CGFloat(rowCount))
#endif
        }
        static var muteColumn: OxoRect { muteColumn() }
        static var soloColumn: OxoRect { soloColumn() }
        static func stepCell(row: Int, column: Int) -> OxoRect {
            OxoRect(gridX + CGFloat(column) * stepStride, rowsY + CGFloat(row) * rowHeight + rowGap / 2,
                    stepStride - stepGap, rowHeight - rowGap)
        }
        static func grid(rowHeight h: CGFloat = rowHeight) -> OxoRect {
            OxoRect(gridX, rowsY, gridWidth, h * CGFloat(rowCount))
        }
        static var grid: OxoRect { grid() }
        /// A whole row (name through the grid's right edge): the selected pad's wash.
        static func rowBand(row: Int, rowHeight h: CGFloat = rowHeight) -> OxoRect {
            OxoRect(left, rowsY + CGFloat(row) * h, right - left, h)
        }
        /// Every row's band: the hover tracking area.
        static var rowsBand: OxoRect { OxoRect(left, rowsY, right - left, rowHeight * CGFloat(rowCount)) }
        static func rulerLabel(column: Int) -> OxoRect {
            OxoRect(gridX + CGFloat(column) * stepStride, rulerY, stepStride - stepGap, rulerHeight)
        }
        /// The step numbers over the grid, and the ruler's zoom / pan hit
        /// area: the whole gap from the plate's top down to the rows.
        static var ruler: OxoRect { OxoRect(gridX, rulerY, gridWidth, rulerHeight) }
        static var rulerHit: OxoRect { OxoRect(gridX, DrumsL.sequencerY + 2, gridWidth, rowsY - DrumsL.sequencerY - 2) }
        /// The dim magnifying glass at the ruler's right end (fixed, over the labels).
        static var rulerGlass: OxoRect { OxoRect(gridX + gridWidth - 8, rulerY, 10, rulerHeight) }
        /// The probability BAR COUNTER, over the pad names (click = /4 <-> /8).
        static var barCounter: OxoRect { OxoRect(left, rulerY - 2, nameWidth, rulerHeight + 4) }

        // Parameter lane of the selected pad
#if os(iOS)
        /// iPAD: the plug-in's offsets, from the taller rows.
        static let laneY: CGFloat = rowsY + rowHeight * CGFloat(rowCount) + 4
        static let laneHeight: CGFloat = DrumsPadL.sequencerLaneHeight
#else
        static let laneY: CGFloat = DrumsL.sequencerY + 332     // 430
        static let laneHeight: CGFloat = 70
#endif
        static let laneKindField = OxoRect(left, laneY, 100, 22)
        /// "Smooth" label + mini knob under the lane dropdown (smoothable lanes).
        static let laneSmoothLabel = OxoRect(left, laneY + 30, 60, 22)
        static let laneSmoothKnob = OxoRect(left + 64, laneY + 26, 30, 30)
        /// POSITION's "Spread on >" (same place; POSITION has no SMOOTH): its
        /// bar-count dropdown opens on its right.
        static let laneSliceSpread = OxoRect(left, laneY + 30, 64, 22)
        static var laneArea: OxoRect { OxoRect(gridX, laneY, gridWidth, laneHeight) }
        static func laneCell(column: Int) -> OxoRect {
            OxoRect(gridX + CGFloat(column) * stepStride, laneY, stepStride - stepGap, laneHeight)
        }

        // PATTERN row (the shown pattern's settings + tools). Buttons of both
        // rows start at the grid's left edge (`gridX`); the left group sits on
        // the PATTERNS row's unit (one pattern chip, `toolUnits`).
#if os(iOS)
        static let toolsY: CGFloat = laneY + laneHeight + 6
#else
        static let toolsY: CGFloat = DrumsL.sequencerY + 408    // 506
#endif
        static let rowChipHeight: CGFloat = 20
#if os(iOS)
        /// iPAD: parameter-lane collapse / expand toggle right of "PATTERN".
        static let laneToggle = OxoRect(gridX - 6 - 34, toolsY, 34, rowChipHeight)
        static let toolsLabel = OxoRect(left, toolsY, laneToggle.x - left - 4, rowChipHeight)
#else
        /// Both labels span the whole label column (up to the grid).
        static let toolsLabel = OxoRect(left, toolsY, gridX - left - 6, rowChipHeight)
#endif
        /// `count` pattern-chip units from unit `first` (the gaps between included).
        static func toolUnits(_ first: Int, _ count: Int) -> OxoRect {
            OxoRect(gridX + CGFloat(first) * patternStride, toolsY,
                    CGFloat(count) * patternStride - (patternStride - patternChipWidth), rowChipHeight)
        }
        static let resolution = toolUnits(0, 2)
        static let direction = toolUnits(2, 2)
        static let lastAll = toolUnits(5, 2)
        static let lastPad = toolUnits(7, 2)
        static let lastLane = toolUnits(9, 2)
        static let chord = toolUnits(12, 3)
        // right-aligned tools
        static let shiftRight = OxoRect(right - 40, toolsY, 40, rowChipHeight)
        static let shiftLeft = OxoRect(shiftRight.x - 46, toolsY, 40, rowChipHeight)
        static let halve = OxoRect(shiftLeft.x - 46, toolsY, 40, rowChipHeight)
        static let double = OxoRect(halve.x - 46, toolsY, 40, rowChipHeight)

        // PATTERNS row
#if os(iOS)
        static let patternsY: CGFloat = toolsY + 26
#else
        static let patternsY: CGFloat = DrumsL.sequencerY + 434 // 532
#endif
        static let patternsLabel = OxoRect(left, patternsY, gridX - left - 6, rowChipHeight)
        static let patternStride: CGFloat = 38
        static let patternChipWidth: CGFloat = 34
        static func patternButton(_ index: Int) -> OxoRect { OxoRect(gridX + CGFloat(index) * patternStride, patternsY, patternChipWidth, rowChipHeight) }
        static let length = OxoRect(gridX + 16 * patternStride + 20, patternsY, 80, rowChipHeight)   // 1086
        static let clear = OxoRect(right - 52, patternsY, 52, rowChipHeight)
        static let swap = OxoRect(clear.x - 56, patternsY, 50, rowChipHeight)
        static let copy = OxoRect(swap.x - 56, patternsY, 50, rowChipHeight)
    }

    // MARK: Scene bar (Resync, swing, 8 scenes, launch grid, Copy / Swap)

    /// Sample's scene row over the sequencer column: RESYNC + the SWING knob
    /// at the left (the pad-name column), the eight scene chips from the
    /// grid's left edge (the pattern chips' column), the scene LAUNCH GRID
    /// dropdown + Copy / Swap right-aligned. Chips = the top bar's height.
    enum Scenes {
        static let count = 8
        static let chipHeight: CGFloat = OxoL.TopBar.undo.h
        static let chipY: CGFloat = DrumsL.sceneBar.y + (DrumsL.sceneBarHeight - chipHeight) / 2
        static let resync = OxoRect(DrumsL.Sequencer.left, chipY, 58, chipHeight)
        /// Knob over its "swing" label.
        static let swing = OxoRect(resync.maxX + 10, chipY, 34, chipHeight)
        static let left: CGFloat = DrumsL.Sequencer.gridX
        static let chipWidth: CGFloat = 65
        static let stride: CGFloat = 70
        static func button(_ scene: Int) -> OxoRect { OxoRect(left + CGFloat(scene) * stride, chipY, chipWidth, chipHeight) }
        static let swap = OxoRect(DrumsL.Sequencer.right - 50, chipY, 50, chipHeight)
        static let copy = OxoRect(swap.x - 56, chipY, 50, chipHeight)
        static let launchGrid = OxoRect(copy.x - 90, chipY, 80, chipHeight)
        /// A loaded track's SWING offer (apply chip + dismiss x), in the gap
        /// between the last scene and the launch grid; only while offered.
        static let swingOfferDismissWidth: CGFloat = 16
        static let swingOffer: OxoRect = {
            let x = button(count - 1).maxX + 10
            return OxoRect(x, chipY, launchGrid.x - 10 - x - swingOfferDismissWidth - 4, chipHeight)
        }()
        static let swingOfferDismiss = OxoRect(swingOffer.maxX + 4, chipY, swingOfferDismissWidth, chipHeight)
    }

    // MARK: Pads (4 x 4, pad 1 bottom-left ... 16 top-right)

#if os(iOS)
    /// iPAD: 8 x 2 (`DrumsPadOrder`) in two 4-pad groups; the PADS BAR left
    /// of the grid (kit name over the chips), as wide as its chips, the
    /// grid on the rest of the width.
    enum Pads {
        static let margin: CGFloat = 10
        static let gap: CGFloat = 6
        static let columns = 8
        static let rows = 2
        /// Chip height (finger-sized; the mixer's TRIGGER chip too).
        static let barHeight: CGFloat = 24
        static let barGap: CGFloat = 8
        static let barInset: CGFloat = 2
        /// The 4-PAD GROUPS: the gap between columns 4 and 5 is doubled.
        static let groupGap: CGFloat = gap * 2
        /// The PADS BAR's width = its TRIGGER / CHROMATIC chips'.
        static let barWidth: CGFloat = 150
        /// The PADS BAR: the room left of the grid.
        static var bar: OxoRect {
            OxoRect(DrumsL.pads.x + margin, DrumsL.pads.y + margin, barWidth, DrumsL.pads.h - margin * 2)
        }
        /// The grid: from the bar (+ a margin) to the right margin.
        static let gridX: CGFloat = margin + barWidth + margin
        static let cellWidth: CGFloat =
            (DrumsL.canvasWidth - margin - gridX - gap * CGFloat(columns - 2) - groupGap) / CGFloat(columns)
        static func columnX(_ column: Int) -> CGFloat {
            gridX + CGFloat(column) * (cellWidth + gap) + (column >= columns / 2 ? groupGap - gap : 0)
        }
        static var cellHeight: CGFloat { (DrumsL.pads.h - margin * 2 - gap * CGFloat(rows - 1)) / CGFloat(rows) }
        static let cornerRadius: CGFloat = 3
        static let triggerChipWidth: CGFloat = 40
        static let playModeChipWidth: CGFloat = 40

        static func cell(_ pad: Int) -> OxoRect {
            let place = DrumsPadL.padOrder.place(pad)
            return OxoRect(columnX(place.column),
                           DrumsL.pads.maxY - margin - cellHeight - CGFloat(place.row) * (cellHeight + gap),
                           cellWidth, cellHeight)
        }

        static func pad(at point: CGPoint) -> Int? {
            (0..<(columns * rows)).first { cell($0).cgRect.contains(point) }
        }

        static let activityWidth: CGFloat = 16
    }
#else
    enum Pads {
        static let margin: CGFloat = 10
        static let gap: CGFloat = 5
        static let columns = 4
        static let rows = 4
        /// The PADS BAR over the grid (pad tools: TRIGGER...), the browser
        /// footer's chip height, 2pt in from the grid's left edge.
        static let barHeight: CGFloat = 14
        static let barGap: CGFloat = 8
        static let barInset: CGFloat = 2
        static let bar = OxoRect(DrumsL.pads.x + margin + barInset, DrumsL.pads.y + 6, DrumsL.pads.w - margin * 2 - barInset, barHeight)
        static let gridTop: CGFloat = bar.maxY + barGap
        static let cellWidth: CGFloat = (DrumsL.pads.w - margin * 2 - gap * CGFloat(columns - 1)) / CGFloat(columns)
        static let cellHeight: CGFloat = (DrumsL.pads.maxY - margin - gridTop - gap * CGFloat(rows - 1)) / CGFloat(rows)
        static let cornerRadius: CGFloat = 3
        static let triggerChipWidth: CGFloat = 22
        static let playModeChipWidth: CGFloat = 22

        /// Pad index 0..15 -> its cell. Row 0 (bottom) = pads 1..4.
        static func cell(_ pad: Int) -> OxoRect {
            let column = pad % columns
            let row = pad / columns
            let x = DrumsL.pads.x + margin + CGFloat(column) * (cellWidth + gap)
            let y = DrumsL.pads.maxY - margin - cellHeight - CGFloat(row) * (cellHeight + gap)
            return OxoRect(x, y, cellWidth, cellHeight)
        }

        /// The pad under a canvas point, if any.
        static func pad(at point: CGPoint) -> Int? {
            (0..<(columns * rows)).first { index in
                let rect = cell(index)
                return point.x >= rect.x && point.x < rect.maxX && point.y >= rect.y && point.y < rect.maxY
            }
        }

        /// The activity line at the cell's bottom, centred.
        static let activityWidth: CGFloat = 16
    }
#endif
}
