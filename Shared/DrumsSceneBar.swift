//
//  DrumsSceneBar.swift
//  Oxo Drums — the SCENE BAR (DrumsL.Scenes), Sample's scene row between the
//  top bar and the Sequencer: RESYNC, the SWING knob, eight SCENE chips, the
//  scene LAUNCH GRID dropdown and Copy / Swap. While a loaded track's swing
//  is OFFERED (`DrumsStore.swingOffer`): "Swing n%" / "Swing OFF" (click =
//  apply) + x.
//
//  A scene = the pattern every engine plays. Click = select the scene: every
//  engine whose pattern differs is armed on the scene launch grid (the chip
//  fills with the launch progress until the last engine has switched); a
//  pattern picked by hand on the PATTERNS row is stored into the selected
//  scene at once. Double-click = the rename & init dialog
//  (`DrumsSceneEditorDialog`: name + "every engine on pattern p"). Copy /
//  Swap arm a tool whose target is the next scene chip (the others blink),
//  then the target is selected. Model = `DrumsStore.scenes` from the
//  engine's summary; every edit is a pattern command (`DrumsPatternCommand
//  .selectScene`...) or the `hostedRenameScene` seam.
//

import SwiftUI
#if os(macOS)
import AppKit
#endif

struct DrumsSceneBar: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme
    @State private var lastTap: (scene: Int, time: Date)?
#if os(macOS)
    @State private var flagMonitor: Any?
#endif

    private typealias L = DrumsL.Scenes
    private static let doubleClickSeconds = 0.35

    var body: some View {
        TimelineView(.periodic(from: .now, by: 0.5)) { timeline in
            let armed = drums.sceneTool != .none
            let dimmed = armed && Int((timeline.date.timeIntervalSinceReferenceDate * 2).rounded(.down)).isMultiple(of: 2)
            ZStack(alignment: .topLeading) {
                DrumsResyncButton(drums: drums)
                    .oxoTooltip(OxoHelpTip.resync, optional: true)
                    .oxoPlace(L.resync)
                DrumsSwingKnob(store: store, drums: drums).oxoPlace(L.swing)
                ForEach(0..<DrumsStore.sceneCount, id: \.self) { scene in
                    let selected = drums.selectedScene == scene
                    let pending = drums.pendingSceneIndex == scene
                    DrumsSceneChip(label: drums.sceneLabel(scene), lit: selected, presence: drums.sceneHasEvents(scene),
                                   progress: pending ? max(drums.sceneLaunchProgress, 0) : nil) {
                        tapScene(scene)
                    }
                    .highPriorityGesture(sceneDrag(scene))
                    .overlay {
                        if drums.dropTargetScene == scene {
                            RoundedRectangle(cornerRadius: theme.seqButtonRadius)
                                .strokeBorder(theme.color(.accent), lineWidth: 2)
                                .allowsHitTesting(false)
                        }
                    }
                    .opacity(drums.sceneDragSource == scene ? 0.6 : 1)
                    .opacity(dimmed && !selected ? 0.45 : 1)
                    .oxoPlace(L.button(scene))
                }
                DrumsSceneChip(label: DrumsStore.launchGridLabel(drums.sceneLaunchGridSixteenths), trailing: "chevron.down") {
                    openLaunchGridDropdown()
                }
                .oxoTooltip(OxoHelpTip.sceneLaunchGrid, optional: true)
                .oxoPlace(L.launchGrid)
                DrumsSceneChip(label: "Copy", lit: drums.sceneTool == .copy) { drums.armSceneTool(.copy) }
                    .opacity(dimmed && drums.sceneTool == .copy ? 0.45 : 1)
                    .oxoPlace(L.copy)
                DrumsSceneChip(label: "Swap", lit: drums.sceneTool == .swap) { drums.armSceneTool(.swap) }
                    .opacity(dimmed && drums.sceneTool == .swap ? 0.45 : 1)
                    .oxoPlace(L.swap)
                if drums.swingOffer >= 50 {
                    let offer = DrumsStore.swingLabel(drums.swingOffer)
                    DrumsSceneChip(label: "Swing \(offer)", lit: true) { drums.applySwingOffer() }
                        .oxoHoverReadout { store.showLastChangedControl(name: "TRACK SWING", value: "\(offer): click to apply") }
                        .oxoPlace(L.swingOffer)
                    DrumsSwingOfferDismiss { drums.dismissSwingOffer() }
                        .oxoHoverReadout { store.showLastChangedControl(name: "TRACK SWING", value: "keep \(DrumsStore.swingLabel(drums.swing))") }
                        .oxoPlace(L.swingOfferDismiss)
                }
                if store.isMIDILearnActive {
                    ForEach(0..<DrumsStore.sceneCount, id: \.self) { scene in
                        if let element = MIDILearnElement.scene(scene) {
                            MidiLearnHotspot(store: store, element: element)
                                .oxoPlace(L.button(scene))
                        }
                    }
                }
            }
        }
#if os(macOS)
        .onDisappear { endSceneDragCursor() }
#endif
    }

    /// SCENE CHIP DRAG, inside the view (no file): click = the chip's tap on
    /// release; press + move 3 pt = drag, the chip under the pointer ringed;
    /// the release there SWAPS the two scenes, Option held (mac) = COPY
    /// (`DrumsStore.dropScene`), elsewhere nothing.
    private func sceneDrag(_ scene: Int) -> some Gesture {
        DragGesture(minimumDistance: 0)
            .onChanged { value in
                if drums.sceneDragSource != scene {
                    guard hypot(value.translation.width, value.translation.height) >= Self.sceneDragThreshold else { return }
                    drums.sceneDragSource = scene
#if os(macOS)
                    beginSceneDragCursor()
#endif
                }
                let rect = L.button(scene)
                let point = CGPoint(x: rect.x + value.location.x, y: rect.y + value.location.y)
                let target = (0..<DrumsStore.sceneCount).first { L.button($0).cgRect.contains(point) }
                let next = target == scene ? nil : target
                if drums.dropTargetScene != next { drums.dropTargetScene = next }
#if os(macOS)
                Self.applySceneDragCursor()
#endif
            }
            .onEnded { _ in
                guard drums.sceneDragSource == scene else {
                    tapScene(scene)
                    return
                }
                let target = drums.dropTargetScene
                drums.sceneDragSource = nil
                drums.dropTargetScene = nil
#if os(macOS)
                endSceneDragCursor()
#endif
                if let target { drums.dropScene(scene, onto: target, copy: Self.optionHeld) }
            }
    }

    private static let sceneDragThreshold: CGFloat = 3
#if os(macOS)
    private static var optionHeld: Bool { NSEvent.modifierFlags.contains(.option) }

    private static func applySceneDragCursor() {
        (optionHeld ? NSCursor.dragCopy : NSCursor.closedHand).set()
    }

    private func beginSceneDragCursor() {
        Self.applySceneDragCursor()
        guard flagMonitor == nil else { return }
        flagMonitor = NSEvent.addLocalMonitorForEvents(matching: .flagsChanged) { event in
            Self.applySceneDragCursor()
            return event
        }
    }

    private func endSceneDragCursor() {
        if let monitor = flagMonitor {
            NSEvent.removeMonitor(monitor)
            flagMonitor = nil
        }
        NSCursor.arrow.set()
    }
#else
    private static var optionHeld: Bool { false }
#endif

    /// A second click on the same chip within `doubleClickSeconds` opens the
    /// dialog (the first one selected the scene, like Sample).
    private func tapScene(_ scene: Int) {
        let now = Date()
        if drums.sceneTool == .none, let last = lastTap, last.scene == scene,
           now.timeIntervalSince(last.time) < Self.doubleClickSeconds {
            lastTap = nil
            drums.openSceneEditor(scene)
            return
        }
        lastTap = (scene, now)
        drums.tapScene(scene)
    }

    /// The SCENE launch quantization (its own, apart from the patterns').
    private func openLaunchGridDropdown() {
        let items = DrumsStore.launchGrids.map { grid in
            DropdownItem(label: DrumsStore.launchGridLabel(grid), active: grid == drums.sceneLaunchGridSixteenths) {
                drums.setSceneLaunchGrid(grid)
            }
        }
        store.dropdownSubmenu = nil
        store.dropdown = DropdownRequest(items: items, width: 100, anchor: .frame(L.launchGrid.cgRect))
    }
}

// MARK: - Chip

/// The sequencer chips' look (the PATTERNS row's): lit in the accent pair when
/// selected; a pending scene shows the launch fill growing from the left;
/// `presence` = the PATTERNS row's line at the bottom (a scene referencing
/// at least one present pattern). `leading` / `trailing` = an SF Symbol
/// before / after the label (the mixer's Close, the grid's chevron).
struct DrumsSceneChip: View {
    let label: String
    var lit = false
    var presence = false
    var leading: String? = nil
    var trailing: String? = nil
    var progress: Double? = nil
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    init(label: String, lit: Bool = false, presence: Bool = false, leading: String? = nil, trailing: String? = nil,
         progress: Double? = nil, action: @escaping () -> Void) {
        self.label = label
        self.lit = lit
        self.presence = presence
        self.leading = leading
        self.trailing = trailing
        self.progress = progress
        self.action = action
    }

    var body: some View {
        Button(action: action) {
            HStack(spacing: 5) {
                if let leading {
                    Image(systemName: leading).font(.system(size: 8, weight: .bold))
                }
                Text(label)
                    .font(.system(size: 10, weight: .semibold))
                    .lineLimit(1)
                if let trailing {
                    Image(systemName: trailing).font(.system(size: 8, weight: .bold))
                }
            }
            .padding(.horizontal, 6)
            .foregroundStyle(theme.color(lit ? .accentText : .seqButtonText))
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background {
                if let progress {
                    ZStack(alignment: .leading) {
                        theme.color(.seqButtonBg)
                        GeometryReader { proxy in
                            theme.color(.accent).frame(width: proxy.size.width * min(max(progress, 0), 1))
                        }
                    }
                } else {
                    theme.color(lit ? .accent : .seqButtonBg)
                }
            }
            .overlay(alignment: .bottom) {
                if presence {
                    Rectangle()
                        .fill(theme.color(.accent))
                        .frame(height: 1)
                        .padding(.horizontal, 3)
                }
            }
            .clipShape(RoundedRectangle(cornerRadius: theme.seqButtonRadius))
            .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}

/// The track swing offer's dismiss: an x in the chip look, no padding (the
/// chip is narrower than a label's).
private struct DrumsSwingOfferDismiss: View {
    let action: () -> Void
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        Button(action: action) {
            Image(systemName: "xmark")
                .font(.system(size: 8, weight: .bold))
                .foregroundStyle(theme.color(.seqButtonText))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(theme.color(.seqButtonBg))
                .clipShape(RoundedRectangle(cornerRadius: theme.seqButtonRadius))
                .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}

// MARK: - Swing knob + RESYNC (preset-wide)

/// oxo_steps' `TopBarSwingKnob`: 50 = OFF (empty arc, blank label), 51..75
/// on a 100-step arc, vertical drag; the knob over its "swing" label in the
/// scene bar's chip height. Themed: arc = accent, ring = knob ring.
private struct DrumsSwingKnob: View {
    @Bindable var store: SampleStore
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme
    @State private var dragStartStep: Double?
    @State private var dragDisplayStep: Double?
    @State private var wheelRemainder: Double = 0

    private let size: CGFloat = 15
    private let lineWidth: CGFloat = 1.6
    private let dragSensitivity: CGFloat = 0.45
    private let knobStepCount: Double = 100

    private var mappedValue: Double {
        let clamped = min(max(drums.swing, 50), 75)
        return clamped == 50 ? 0 : 1 + (Double(clamped - 51) / 24.0) * (knobStepCount - 1)
    }

    private var normalized: CGFloat {
        CGFloat(min(max(dragDisplayStep ?? mappedValue, 0), knobStepCount) / knobStepCount)
    }

    /// The last-changed readout: every change, the current value on a press
    /// and after a pointer dwell (the sampler knobs' rule).
    private func showReadout(_ swing: Int) {
        store.showLastChangedControl(name: "SWING", value: DrumsStore.swingLabel(swing))
    }

    private func swingValue(forStep step: Double) -> Int {
        let clamped = min(max(step, 0), knobStepCount)
        return clamped <= 0 ? 50 : 51 + Int(((clamped - 1) / (knobStepCount - 1) * 24.0).rounded())
    }

    var body: some View {
        VStack(spacing: 1) {
            ZStack {
                Circle()
                    .trim(from: 0.125, to: 0.875)
                    .stroke(theme.color(.knobOuterRing), style: StrokeStyle(lineWidth: lineWidth, lineCap: .round))
                    .rotationEffect(.degrees(90))
                Circle()
                    .trim(from: 0.125, to: 0.125 + 0.75 * normalized)
                    .stroke(theme.color(.accent), style: StrokeStyle(lineWidth: lineWidth, lineCap: .round))
                    .rotationEffect(.degrees(90))
                Rectangle()
                    .fill(theme.color(.topbarText))
                    .frame(width: 1.5, height: 4)
                    .offset(y: -(size * 0.22))
                    .rotationEffect(.degrees(-135 + Double(normalized) * 270))
            }
            .frame(width: size, height: size)
            Text("swing")
                .font(.system(size: 7, weight: .semibold))
                .foregroundStyle(theme.color(.seqLabels).opacity(drums.swing == 50 ? 0.18 : 0.55))
                .lineLimit(1)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .contentShape(Rectangle())
        .oxoHoverReadout { showReadout(drums.swing) }
        .gesture(
            DragGesture(minimumDistance: 0)
                .onChanged { drag in
                    if dragStartStep == nil {
                        dragStartStep = mappedValue
                        showReadout(drums.swing)
                    }
                    let next = min(max((dragStartStep ?? mappedValue) - Double(drag.translation.height * dragSensitivity), 0),
                                   knobStepCount)
                    dragDisplayStep = next
                    let swing = swingValue(forStep: next)
                    if swing != drums.swing {
                        drums.setSwing(swing)
                        showReadout(swing)
                    }
                }
                .onEnded { _ in
                    dragStartStep = nil
                    dragDisplayStep = nil
                }
        )
#if !canImport(UIKit)
        .onMacMouseWheel { event in
            let steps = oxoWheelSteps(deltaY: event.oxoDeviceDeltaY, stepCount: 25, remainder: &wheelRemainder)
            let next = min(max(drums.swing + steps, 50), 75)
            if next != drums.swing {
                drums.setSwing(next)
                showReadout(next)
            }
            return true
        }
#endif
    }
}

/// oxo_steps' Resync pill: press = every engine re-anchors step 1 on the
/// next downbeat; while armed the chip fills with the bar's progress.
private struct DrumsResyncButton: View {
    @Bindable var drums: DrumsStore
    @Environment(\.oxoTheme) private var theme

    var body: some View {
        let armed = drums.resyncArmed
        Button(action: { drums.resync() }) {
            Text("Resync")
                .font(.system(size: 11, weight: .semibold))
                .foregroundStyle(theme.color(armed ? .accentText : .seqButtonText))
                .allowsHitTesting(false)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .background(
                    ZStack(alignment: .leading) {
                        theme.color(.seqButtonBg)
                        if armed {
                            GeometryReader { proxy in
                                theme.color(.accent)
                                    .frame(width: proxy.size.width * CGFloat(min(max(drums.measureProgress, 0), 1)))
                            }
                        }
                    }
                )
                .clipShape(RoundedRectangle(cornerRadius: theme.seqButtonRadius))
                .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
    }
}

// MARK: - Scene rename & init dialog

/// Sample's scene dialog (double-click a scene chip): one OK renames the
/// scene AND, when a pattern is picked, points every engine of that scene at
/// it (the selected scene re-arms). No pattern picked = a pure rename.
/// Simple's modal chrome (`ModalPanel` / `ModalHeader` /
/// `ModalActionButtonLabeled`), the name field focused on open.
struct DrumsSceneEditorDialog: View {
    @Environment(\.oxoTheme) private var theme
    @Bindable var drums: DrumsStore
    /// The request as a value (its id keys the view); edits go to the store.
    let request: DrumsSceneEditorRequest
    @FocusState private var fieldFocused: Bool

    private var name: Binding<String> {
        Binding(get: { drums.sceneEditor?.name ?? request.name },
                set: { drums.sceneEditor?.name = $0 })
    }

    private var canConfirm: Bool {
        !(drums.sceneEditor?.name ?? "").trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    var body: some View {
        ZStack {
            Color.black.opacity(0.55)
                .onTapGesture { drums.sceneEditor = nil }
            ModalPanel(width: 460) {
                ModalHeader(title: DrumsStore.defaultSceneName(request.scene), onClose: { drums.sceneEditor = nil })

                nameField

                VStack(alignment: .leading, spacing: 8) {
                    Text("Set this scene's patterns to:")
                        .font(.system(size: 13))
                        .foregroundStyle(theme.dialogMutedText)
                    HStack(spacing: 6) {
                        ForEach(0..<DrumsStore.patternsPerEngine, id: \.self) { pattern in
                            patternButton(pattern)
                        }
                    }
                    Text("Unselected = no change")
                        .font(.system(size: 12))
                        .foregroundStyle(theme.dialogMutedText.opacity(0.78))
                }

                HStack(spacing: 16) {
                    Spacer()
                    ModalActionButtonLabeled(title: "Cancel", pressHighlight: true) { drums.sceneEditor = nil }
                    ModalActionButtonLabeled(title: "OK", accentFill: true, enabled: canConfirm) { drums.confirmSceneEditor() }
                }
                .padding(.top, 4)
            }
        }
        .onAppear { DispatchQueue.main.async { fieldFocused = true } }
    }

    private var nameField: some View {
        ZStack(alignment: .trailing) {
            TextField("Scene name", text: name)
                .textFieldStyle(.plain)
                .focused($fieldFocused)
                .submitLabel(.done)
                .onSubmit { if canConfirm { drums.confirmSceneEditor() } }
                .font(.system(size: 14))
                .foregroundStyle(theme.dialogText)
                .padding(.leading, 10)
                .padding(.trailing, 30)
                .frame(height: 32)
                .background(theme.dialogFieldBg)
                .overlay(RoundedRectangle(cornerRadius: 4).stroke(theme.dialogBorder, lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 4))
            if !name.wrappedValue.isEmpty {
                Button {
                    name.wrappedValue = ""
                    fieldFocused = true
                } label: {
                    Image(systemName: "xmark.circle.fill")
                        .font(.system(size: 12, weight: .semibold))
                        .foregroundStyle(theme.dialogMutedText)
                        .frame(width: 18, height: 18)
                }
                .buttonStyle(.plain)
                .padding(.trailing, 7)
            }
        }
    }

    /// The PATTERNS-row cell, exclusive: tapping the picked one unpicks it.
    private func patternButton(_ pattern: Int) -> some View {
        let active = drums.sceneEditor?.pattern == pattern
        return Button {
            drums.sceneEditor?.pattern = active ? nil : pattern
        } label: {
            Text("\(pattern + 1)")
                .font(.system(size: 12, weight: .semibold))
                .foregroundStyle(active ? theme.dialogAccentText : theme.dialogButtonText)
                .frame(maxWidth: .infinity)
                .frame(height: 30)
                .background(active ? theme.dialogAccent : theme.dialogButtonBg)
                .overlay(RoundedRectangle(cornerRadius: 4).stroke(theme.dialogBorder, lineWidth: 1))
                .clipShape(RoundedRectangle(cornerRadius: 4))
                .contentShape(Rectangle())
        }
        .buttonStyle(OxoInstantButtonStyle())
    }
}
