//
//  AudioUnitViewController.swift
//  OxoDrumsAudioUnit
//
//  The appex's principal class: creates the AU and hosts the Drums canvas
//  (DrumsRootView) over the shared DrumsEngineBridge, which wires the two
//  stores to the AU (a DrumsEngineInterface) and polls it at 30 Hz — the
//  same Swift the mac VST3 editor runs.
//

import Combine
import CoreAudioKit
import os
import SwiftUI

private let log = Logger(subsystem: "com.oxo.music.oxodrums.OxoDrumsAudioUnit", category: "AudioUnitViewController")

@MainActor
public class AudioUnitViewController: AUViewController, AUAudioUnitFactory {
    var audioUnit: AUAudioUnit?

    /// Per-instance bridge (stores + wiring): multiple plugin instances hosted
    /// in the same extension process keep independent documents.
    private var bridge: DrumsEngineBridge?

    var hostingController: HostingController<DrumsRootView>?

    private var observation: NSKeyValueObservation?

    // The standalone app may have bought/restored the Full version while
    // this plugin instance was alive: re-read the persisted tier whenever
    // the editor (re)opens.
    public override func viewWillAppear(_ animated: Bool) {
        super.viewWillAppear(animated)
        bridge?.store.refreshEntitlementTierFromPersistence()
        // Here and NOT in createAudioUnit: that one runs when the host
        // INSTANTIATES the AU (e.g. while loading a session, editors all
        // closed), and it would burn the once-per-process flag on an instance
        // whose editor might never be opened.
        bridge?.store.presentTipsIfNeeded()
    }

    // MIDI-learn mode never survives the editor: the host can keep the AU
    // (and its mapped-CC handling) alive with the UI closed, but the learn
    // overlay/selection state must not linger for the next open.
    public override func viewWillDisappear(_ animated: Bool) {
        super.viewWillDisappear(animated)
        bridge?.store.exitMIDILearn()
    }

    public override func viewDidLoad() {
        super.viewDidLoad()
        configureSwiftUIView()
    }

    nonisolated public func createAudioUnit(with componentDescription: AudioComponentDescription) throws -> AUAudioUnit {
        return try DispatchQueue.main.sync {
            audioUnit = try OxoDrumsAudioUnitAudioUnit(componentDescription: componentDescription, options: [])

            guard let audioUnit = self.audioUnit as? OxoDrumsAudioUnitAudioUnit else {
                log.error("Unable to create OxoDrumsAudioUnitAudioUnit")
                return audioUnit!
            }

            // The shared bridge over this AU instance. The engine ALWAYS holds
            // a document (the default one at least, or the host's restored
            // session), so the panel always has a selected pad to show.
            let bridge = DrumsEngineBridge(engine: audioUnit, isInstrument: audioUnit.isInstrument)
            self.bridge = bridge
            bridge.store.refreshEntitlementTierFromPersistence()
            bridge.start()
            configureSwiftUIView()

            audioUnit.setupParameterTree(OxoDrumsAudioUnitParameterSpecs.createAUParameterTree())

            self.observation = audioUnit.observe(\.allParameterValues, options: [.new]) { object, change in
                guard let tree = audioUnit.parameterTree else { return }
                // This insures the Audio Unit gets initial values from the host.
                for param in tree.allParameters { param.value = param.value }
            }

            guard audioUnit.parameterTree != nil else {
                log.error("Unable to access AU ParameterTree")
                return audioUnit
            }

            return audioUnit
        }
    }

    private func configureSwiftUIView() {
        guard let bridge else { return }
        if let host = hostingController {
            host.removeFromParent()
            host.view.removeFromSuperview()
        }

        let content = DrumsRootView(store: bridge.store, drums: bridge.drums)
        let host = HostingController(rootView: content)
        self.addChild(host)
        host.view.frame = self.view.bounds
        self.view.addSubview(host.view)
        hostingController = host

        // Make sure the SwiftUI view fills the full area provided by the view controller
        host.view.translatesAutoresizingMaskIntoConstraints = false
        host.view.topAnchor.constraint(equalTo: self.view.topAnchor).isActive = true
        host.view.leadingAnchor.constraint(equalTo: self.view.leadingAnchor).isActive = true
        host.view.trailingAnchor.constraint(equalTo: self.view.trailingAnchor).isActive = true
        host.view.bottomAnchor.constraint(equalTo: self.view.bottomAnchor).isActive = true
        self.view.bringSubviewToFront(host.view)
    }
}
