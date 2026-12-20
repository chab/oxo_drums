//
//  DrumsPadLayout.swift
//  Oxo Drums — iPAD ONLY: the tuning block of the iPad layout
//  (`DrumsPadRootView`). The mac / Windows plug-in never compiles it.
//
//  The iPad shows the same panels as the plug-in canvas (`DrumsL`), each in
//  its own ZONE with its own scale: the top bar (full width, fixed), the
//  Browser (left, fixed, collapses into a bar), the PADS (bottom, fixed, 8 x
//  2) and the SEQUENCER + SAMPLER column (the width left, scrolled by the
//  strip on the right). `DrumsL` keeps the geometry, with iPad values where
//  `#if os(iOS)` says so — all of them derived from the constants below.
//
//  Sizes: "design" = `DrumsL` canvas points, "screen" = iPad points.
//

#if os(iOS)
import SwiftUI

enum DrumsPadL {
    // MARK: Sequencer (design points; the column is scaled to its width)

    /// One pad's GATE row (plug-in: 19). Sized so the whole sequencer (down
    /// to the PATTERNS row) fits an iPad Air 11" maximized in AUM with the
    /// Browser closed, and the sampler's top stays out of view under it.
    static let sequencerRowHeight: CGFloat = 19
    /// The selected pad's parameter lane (plug-in: 70).
    static let sequencerLaneHeight: CGFloat = 81

    // MARK: Browser

    /// Screen width of the open Browser: its zone is the plug-in's 336-point
    /// column scaled to this (rows, fonts and chips grow with it).
    static let browserWidth: CGFloat = 380
    /// The TOOLBAR (the closed Browser): a tool button's size, the room on
    /// each side of it, and the gap between buttons (screen points).
    static let toolbarButtonWidth: CGFloat = 64
    static let toolbarButtonHeight: CGFloat = 48
    static let toolbarPadding: CGFloat = 10
    static let toolbarSpacing: CGFloat = 10
    static let toolbarGroupSpacing: CGFloat = 32
    static var toolbarWidth: CGFloat { toolbarButtonWidth + 2 * toolbarPadding }
    /// The "< HIDE BROWSER" header over the FOLDERS / FILES columns (design).
    static let browserHeaderHeight: CGFloat = 30
    /// One FOLDERS / FILES row (design; plug-in: 20).
    static let browserRowHeight: CGFloat = 26
    /// Open / close animation (the Browser folds into its bar while the
    /// column grows into the room).
    static let browserAnimationSeconds: Double = 0.3
    static var browserScale: CGFloat { browserWidth / DrumsL.padsColumnWidth }

    // MARK: Pads (design points at the top bar's scale = full width)

    /// The pads zone's height when the column needs all the room above it;
    /// a window taller than the column grows it (`DrumsPadGeometry`).
    static let padsMinHeight: CGFloat = 172
    /// The tallest a pad cell gets (height / width) when the pads zone
    /// grows into a tall window.
    static let padsMaxCellAspect: CGFloat = 1

    // MARK: Scroll strip

    /// The one-finger scroll zone right of the column (screen points; Oxo
    /// Sample's `DrumsScrollBar`): invisible, the background shows.
    static let scrollStripWidth: CGFloat = 36

    // MARK: Dialogs

    /// Scale of the dialog layer (menus, dialogs; plug-in: the canvas'),
    /// lowered on a window narrower than `dialogMinWidth` screen points
    /// (the widest dialog, Settings, is 730 design points).
    static let dialogScale: CGFloat = 1.1
    static let dialogMinWidth: CGFloat = 780

    // MARK: Live values (set by DrumsPadRootView, read by DrumsL)

    /// The Browser zone's height in design points (the room between the top
    /// bar and the pads, at `browserScale`).
    static var browserDesignHeight: CGFloat = 600
    /// The pads zone's height (design points, >= `padsMinHeight`).
    static var padsHeight: CGFloat = padsMinHeight
    /// The PADS ORDER (Settings, `SampleStore.padLayoutOrder`).
    static var padOrder: DrumsPadOrder = .halves
}

/// One window's live values (`DrumsPadGeometry`), in the environment as
/// `drumsPadZoneValues`. The AUv3's instances share ONE process, so the
/// statics above hold the last window laid out: a panel re-rendered on its
/// own (the pads' 30 Hz activity, a Browser change) re-publishes ITS
/// window's values first, or it would draw with another window's layout.
struct DrumsPadZoneValues: Equatable {
    var browserDesignHeight: CGFloat
    var padsHeight: CGFloat

    func publish() {
        DrumsPadL.browserDesignHeight = browserDesignHeight
        DrumsPadL.padsHeight = padsHeight
    }
}

private struct DrumsPadZoneValuesKey: EnvironmentKey {
    static let defaultValue: DrumsPadZoneValues? = nil
}

extension EnvironmentValues {
    /// iPAD: this window's `DrumsPadZoneValues` (nil outside the iPad root).
    var drumsPadZoneValues: DrumsPadZoneValues? {
        get { self[DrumsPadZoneValuesKey.self] }
        set { self[DrumsPadZoneValuesKey.self] = newValue }
    }
}

/// How the 16 pads sit in the iPad's 8 x 2 grid.
enum DrumsPadOrder: String, CaseIterable {
    /// The 4 x 4 split in two halves side by side: 5-8 | 13-16 over 1-4 | 9-12.
    case halves
    /// Straight rows: 9-16 over 1-8.
    case rows

    var label: String {
        switch self {
        case .halves: return "Halves"
        case .rows: return "Rows"
        }
    }

    /// Column (0..7) and row from the BOTTOM (0..1) of a pad (0..15).
    func place(_ pad: Int) -> (column: Int, row: Int) {
        switch self {
        case .halves: return (pad % 4 + (pad >= 8 ? 4 : 0), (pad / 4) % 2)
        case .rows: return (pad % 8, pad / 8)
        }
    }
}
#endif

#if os(iOS)
/// iPAD: the gate grid's TOOLS (the toolbar, Browser closed). The mac's
/// mouse buttons and modifiers (DrumsGateGestures.swift header) become
/// modes; CLONE is an action (`DrumsStore.cloneGateSelection`).
enum DrumsGateTool: CaseIterable {
    /// The VST's pencil: tap = add / remove a note, drag from an empty
    /// cell = paint along the row, from a note's edge = resize, from its
    /// middle = move; HOLD on an empty cell then move = one long note.
    case draw
    /// Drag = rectangle (toggles), tap = toggle the note / clear off a
    /// note, double-tap = the row's notes, drag a selected note = move.
    case select
    /// Tap = delete the note (a selected one = the selection), drag =
    /// erase on any row.
    case delete

    var systemImage: String {
        switch self {
        case .draw: return "pencil"
        case .select: return "square.dashed"
        case .delete: return "eraser"
        }
    }
}
#endif
