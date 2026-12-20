//
//  OxoDrumsApp.swift
//  OxoDrums
//

import SwiftUI

@main
struct OxoDrumsApp: App {
    init() {
#if DEBUG
        // Mirror the -OxoIAPLiveTest launch argument for the AU extension.
        oxoPersistIAPLiveTestFlag(oxoIAPLiveTestLaunchArgument)
        // Debug sessions always start Pro ("Force Free" lasts one session) —
        // unless a live sandbox IAP test wants StoreKit to be the only source.
        if !oxoIAPLiveTestEnabled {
            SampleStore.debugClearPersistedEntitlementTier()
        }
#endif
    }

    var body: some Scene {
        WindowGroup {
            ContentView()
        }
    }
}
