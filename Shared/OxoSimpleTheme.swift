//
//  OxoSimpleTheme.swift
//  Shared between the standalone app and the AU extension.
//
//  Design tokens lifted from the HTML prototype's style.css (:root vars and
//  component rules). 1 CSS px = 1 pt; the whole UI lives in a fixed
//  1024x335 design space that OxoSimpleRootView scales to fit the host.
//

import CoreText
import SwiftUI

#if canImport(UIKit)
import UIKit
#endif

enum OxoTheme {
    // MARK: - Canvas
    static let appSize = CGSize(width: 1024, height: 335)

    /// OXO DRUMS: the Simple panel is the bottom-right of the plugin, so a
    /// modal backdrop must cover the WHOLE Drums canvas (`DrumsL.canvas`),
    /// not the 1024x335 panel.
    static var canvasSize: CGSize { DrumsL.canvas.size }

    // MARK: - Palette (style.css :root)
    static let bg = Color(hex: 0x101113)
    static let panel = Color(hex: 0x141518)
    static let border = Color(red: 138 / 255, green: 143 / 255, blue: 152 / 255).opacity(0.10)
    static let panelBorder = Color(red: 138 / 255, green: 143 / 255, blue: 152 / 255).opacity(0.12)
    static let panelGroup = Color(red: 138 / 255, green: 143 / 255, blue: 152 / 255).opacity(0.50)
    static let step = Color(hex: 0x16181C)
    static let text = Color(hex: 0xD7D9DD)
    static let textLight = Color(hex: 0x9A9EA5)
    // Contrast pass (user reports): was 0x3C4350 (~1.6:1 on panel), now ~3.9:1
    // (WCAG 3:1 "UI component" bar; 4.5:1 body text would need ~0x787E8A).
    static let muted = Color(hex: 0x6E7480)
    /// Secondary text that has to be READ, not just glanced at (paragraphs in
    /// the tips panel): `muted` is tuned for labels next to a lit control and
    /// is too dim for body copy.
    static let mutedBright = Color(hex: 0xA0A5AE)
    static let beige = Color(hex: 0xBCB6A3)
    static let purple = Color(hex: 0x887A96)

    /// Global accent: the LOAD-dialog selection colour, reused for every
    /// "active" control (dialog confirm buttons, preset SAVE, Create, ...).
    static let accent = beige

    static let knobOrange = Color(hex: 0xE0A15E)
    /// Sequencer control-lane modulation indicator (knob ring arc / slider
    /// line). Deliberately a colour no control body uses, so "the sequencer is
    /// moving this" reads instantly without the control itself moving.
    static let modulation = Color(hex: 0xE0A15E)
    static let knobWhite = Color(hex: 0xBCB6A3)
    static let knobBlue = Color(hex: 0x64A5B6)
    static let knobGreen = Color(hex: 0x429984)
    static let knobGray = Color(hex: 0x6E7179)
    static let knobPurple = Color(hex: 0x8C79A7)

    static let recButton = Color(hex: 0x632926)
    static let recButtonBorder = Color(hex: 0x331410)

    static let sliderLabel = Color(red: 95 / 255, green: 182 / 255, blue: 199 / 255).opacity(0.6)
    static let sliderHandle = Color(hex: 0x8DCFD8)
    static let sliderRuler = Color(red: 139 / 255, green: 207 / 255, blue: 215 / 255)

    static let segRed = Color(hex: 0xFF4A43)
    static let muteActive = Color(hex: 0xCB585B)
    static let soloActive = Color(hex: 0xE0D152)

    /// MIDI-learn overlay accent (the `learn_color`).
    static let midiLearn = Color(hex: 0x59A7E8)

    static let loadBtnGray = Color(hex: 0x9EA5A8)
    static let loadBtnGrayBorder = Color(hex: 0x697074)
    static let loadBtnRed = Color(hex: 0xB57071)
    static let loadBtnRedBorder = Color(hex: 0x8E3F40)
    static let loadBtnBlue = Color(hex: 0x64A5B6)
    static let loadBtnBlueBorder = Color(hex: 0x486C88)

    static let modelLabelStroke = Color(red: 207 / 255, green: 193 / 255, blue: 158 / 255)

    // MARK: - Top bar (oxo_steps Theme tokens, copied 1:1)
    static let topBarStep = Color(hex: 0x1C1C20)
    static let topBarBorder = Color(hex: 0x232323)
    static let topBarMuted = Color(hex: 0x6B6B70)
    static let topBarText = Color(hex: 0xD0D0D3)
    /// The OXO wordmark (OxoLogoMark), khaki from the logo artwork, sat
    /// back into the top bar a little (opacity, not a darker hex, so it
    /// still reads as the same ink over the bar).
    static let logo = Color(hex: 0x8B8468).opacity(0.6)
    static let topBarAccent = Color(hex: 0x607594)
    static let topBarKnobTrack = Color(hex: 0x20242D)
    static let topBarButtonHeight: CGFloat = 40
    static let topBarCornerRadius: CGFloat = 2

    // MARK: - UIKit appearance

    /// Process-wide, applied once from the root view.
    ///
    /// `delaysContentTouches` (UIScrollView default: true) holds a touch for
    /// ~150 ms before handing it to the control under the finger, deciding
    /// whether the gesture is a scroll. That swallowed the press highlight on
    /// scrolled rows — a normal-speed tap on a hamburger menu item was over
    /// before the button ever saw `isPressed`. Scrolling is unaffected: the
    /// scroll view still takes the gesture over as soon as the finger moves
    /// and the control cancels itself.
    @discardableResult
    static func applyUIKitAppearance() -> Bool { uiKitAppearanceApplied }

    private static let uiKitAppearanceApplied: Bool = {
        #if canImport(UIKit)
        UIScrollView.appearance().delaysContentTouches = false
        #endif
        return true
    }()

    // MARK: - Fonts
    // Michroma ("model" text) + DSEG7 Classic (segment displays), both OFL,
    // bundled in Shared/Resources. Registered at runtime so both the app and
    // the extension get them without UIAppFonts plist entries. The seg
    // displays use the BOLD cut: Regular's segments are ~0.7 px at the small
    // display's 9 pt, so a bar straddling a pixel row rendered half-bright.
    @discardableResult
    static func registerFonts() -> Bool { fontsRegistered }

    private static let fontsRegistered: Bool = {
        let bundle = Bundle(for: SampleStore.self)
        var allRegistered = true
        for resource in ["Michroma-Regular", "DSEG7Classic-Regular", "DSEG7Classic-Bold"] {
            guard let url = bundle.url(forResource: resource, withExtension: "ttf") else {
                allRegistered = false
                continue
            }
            allRegistered = CTFontManagerRegisterFontsForURL(url as CFURL, .process, nil) && allRegistered
        }
        return allRegistered
    }()

    static func modelFont(size: CGFloat) -> Font {
        registerFonts()
        return Font.custom("Michroma", size: size)
    }

    static func segFont(size: CGFloat) -> Font {
        registerFonts()
        return Font.custom("DSEG7Classic-Bold", size: size)
    }
}

extension Color {
    init(hex: UInt32) {
        self.init(
            red: Double((hex >> 16) & 0xFF) / 255.0,
            green: Double((hex >> 8) & 0xFF) / 255.0,
            blue: Double(hex & 0xFF) / 255.0)
    }
}
