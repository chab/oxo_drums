//
//  ContentView.swift
//  OxoDrums
//

import Combine
import StoreKit
import SwiftUI

/// The standalone app is the Buy / Restore screen (+ DEBUG Force Free / Pro).
/// A DEBUG run launched with `OXO_DEBUG_CANVAS=1` or `OXO_DEBUG_LANDSCAPE`
/// (simulator screenshots, AGENTS "Checking it") shows the Drums canvas
/// instead, with no engine behind it. Release: always the unlock screen.
private let SHOW_STANDALONE_APP: Bool = {
#if DEBUG
    let environment = ProcessInfo.processInfo.environment
    return environment["OXO_DEBUG_CANVAS"] != nil || environment["OXO_DEBUG_LANDSCAPE"] != nil
#else
    return false
#endif
}()

/// Buy/Restore flow for the Full-version IAP (copied from oxo_steps). The
/// entitlement tier is persisted in the app group; every plugin instance
/// re-reads it when its view (re)appears.
@MainActor
final class OxoStoreKitManager: ObservableObject {
    private enum StoreVerificationError: Error {
        case failedVerification
    }

    enum PurchaseStatus: Equatable {
        case idle
        case loading
        case purchasing
        case restoring
        case purchased
        case restored
        case failed(String)
    }

    @Published private(set) var product: Product?
    @Published private(set) var isProUnlocked: Bool = false
    @Published private(set) var purchaseStatus: PurchaseStatus = .idle

    private var updatesTask: Task<Void, Never>?

    init() {
        updatesTask = Task { [weak self] in
            await self?.listenForTransactionUpdates()
        }
    }

    deinit {
        updatesTask?.cancel()
    }

    func configure() async {
        await loadProductIfNeeded()
        await refreshEntitlementState()
    }

    func purchaseProUnlock() async {
        await loadProductIfNeeded()
        guard let product else {
            purchaseStatus = .failed("Product unavailable. Please try again.")
            return
        }

        purchaseStatus = .purchasing
        do {
            let result = try await product.purchase()
            switch result {
            case .success(let verification):
                let transaction = try verifiedTransaction(from: verification)
                await transaction.finish()
                await refreshEntitlementState()
                purchaseStatus = .purchased
            case .userCancelled:
                purchaseStatus = .idle
            case .pending:
                purchaseStatus = .failed("Purchase is pending approval.")
            @unknown default:
                purchaseStatus = .failed("Unknown purchase result.")
            }
        } catch {
            purchaseStatus = .failed(error.localizedDescription)
        }
    }

    func restorePurchases() async {
        purchaseStatus = .restoring
        do {
            try await AppStore.sync()
            await refreshEntitlementState()
            purchaseStatus = .restored
        } catch {
            purchaseStatus = .failed(error.localizedDescription)
        }
    }

    private func loadProductIfNeeded() async {
        if product != nil {
            return
        }

        purchaseStatus = .loading
        do {
            let products = try await Product.products(for: [kProUnlockProductID])
            product = products.first
            if product == nil {
                purchaseStatus = Self.masksStoreKitErrors
                    ? .idle
                    : .failed("Product unavailable. Check App Store Connect setup.")
            } else {
                purchaseStatus = .idle
            }
        } catch {
            purchaseStatus = Self.masksStoreKitErrors ? .idle : .failed(error.localizedDescription)
        }
    }

    /// A plain debug run has no App Store Connect behind it, so a red error
    /// line hides the tier status and reads as "app is Free" — swallow it.
    /// A live sandbox test needs the real message: that IS what App Review
    /// would be looking at.
    private static var masksStoreKitErrors: Bool {
#if DEBUG
        !oxoIAPLiveTestEnabled
#else
        false
#endif
    }

    private func refreshEntitlementState() async {
        var unlocked = false
        for await entitlement in StoreKit.Transaction.currentEntitlements {
            guard case .verified(let transaction) = entitlement else {
                continue
            }
            guard transaction.productID == kProUnlockProductID else {
                continue
            }
            if transaction.revocationDate == nil {
                unlocked = true
                break
            }
        }

#if DEBUG
        // A debug run has no real purchase, so a StoreKit refresh must not
        // reset the tier on every launch: keep what is persisted (Pro by
        // default, .free once "Force Free" wrote it). A live sandbox test
        // skips this: StoreKit is the only source of truth there.
        if !oxoIAPLiveTestEnabled {
            if unlocked {
                isProUnlocked = true
                SampleStore.persistEntitlementTier(.pro)
            } else {
                isProUnlocked = SampleStore.persistedEntitlementTier().isProUnlocked
            }
            return
        }
#endif
        isProUnlocked = unlocked
        SampleStore.persistEntitlementTier(unlocked ? .pro : .free)
    }

    private func listenForTransactionUpdates() async {
        for await update in StoreKit.Transaction.updates {
            guard case .verified(let transaction) = update else {
                continue
            }
            await transaction.finish()
            await refreshEntitlementState()
        }
    }

    private func verifiedTransaction(from result: VerificationResult<StoreKit.Transaction>) throws -> StoreKit.Transaction {
        switch result {
        case .unverified:
            throw StoreVerificationError.failedVerification
        case .verified(let transaction):
            return transaction
        }
    }

#if DEBUG
    func debugForceEntitlementTier(_ tier: EntitlementTier) {
        SampleStore.persistEntitlementTier(tier)
        isProUnlocked = tier.isProUnlocked
        purchaseStatus = .idle
    }
#endif
}

struct ContentView: View {
    @State private var store = SampleStore()
    @State private var drums = DrumsStore()
    @StateObject private var storeKit = OxoStoreKitManager()

    var body: some View {
        Group {
            if SHOW_STANDALONE_APP {
                // The whole Drums canvas with no engine behind it: pads select,
                // menus open, nothing sounds (a UI vehicle, see the flag).
                DrumsRootView(store: store, drums: drums)
#if DEBUG
                    .modifier(DebugLandscapeFrame())
#endif
                    .onAppear {
                        seedDebugPreset(skipSlotSeed: false)
                    }
                    .statusBarHidden()
            } else {
                StandaloneUnlockView(storeKit: storeKit)
            }
        }
        .task {
            await storeKit.configure()
        }
    }

    /// Fake slot content so the UI shows realistic names/values without an
    /// engine behind it. The LOAD dialog hooks are faked too (Factory list
    /// only, "loading" embeds a synthesized tone). When a "Default" preset
    /// was loaded at startup the slot seeding is skipped (its content wins).
    private func seedDebugPreset(skipSlotSeed: Bool = false) {
        let names = [
            "01 Saw Pluck.wav", "02 Square Blip.wav", "03 Sine Sub.wav",
            "04 Noise Hit.wav", "05 FM Bell.wav", "06 Chord Stab.wav",
        ]
        let debugTone = Self.makeDebugToneData()
        if !skipSlotSeed {
            for name in names.prefix(SamplePreset.slotCount) {
                store.preset.slot.sampleData = debugTone
                store.preset.slot.sampleID = UUID().uuidString
                store.preset.slot.sourceFolderID = SampleStore.factoryFolderID
                store.preset.slot.sourceFileName = name
                store.preset.slot.displayFileName = SampleStore.normalizedDisplayFileName(name)
                store.preset.slot.sampleLengthSmpl = 32000
                store.preset.slot.sampleEndSmpl = 32000
            }
        }
        let factoryEntries = names.map { fileName in
            LoadDialogFileEntry(
                relativePath: fileName,
                name: fileName,
                isDirectory: false,
                sizeBytes: 64 * 1024)
        }
        store.hostedListFolderFiles = { folderID, _ in
            if folderID == SampleStore.defaultBrowserFolderID { return factoryEntries }
            return []
        }
        store.hostedDeleteLoadDialogFile = { _, _ in
            false
        }
        store.hostedImportSample = { _, _ in
            (debugTone, 32000, false)
        }
    }

    /// One second of decaying 220 Hz saw at 32 kHz, so the waveform dialog
    /// has something real to show in the debug app.
    private static func makeDebugToneData() -> Data {
        let rate = 32000
        let samples = (0..<rate).map { i -> Float in
            let phase = Float(i) * 220.0 / Float(rate)
            let saw = 2.0 * phase.truncatingRemainder(dividingBy: 1.0) - 1.0
            let envelope = exp(-3.0 * Float(i) / Float(rate))
            return saw * envelope * 0.5
        }
        return SampleWaveCodec.wavData(samples: samples, sampleRate: rate)
    }
}

private struct StandaloneUnlockView: View {
    @ObservedObject var storeKit: OxoStoreKitManager

    /// App Review 2.1(b) 2026-08-27: the purchase worked, but the only visible
    /// change was one dim status line, which reads as "the app did nothing".
    /// A confirmation alert + the unlocked panel below make the result
    /// unmistakable.
    private struct Confirmation {
        let title: String
        let message: String
    }

    @State private var confirmation: Confirmation?

    private var transientStatusText: String? {
        switch storeKit.purchaseStatus {
        case .idle, .purchased:
            return nil
        case .loading:
            return "Loading product…"
        case .purchasing:
            return "Purchasing…"
        case .restoring:
            return "Restoring…"
        case .restored:
            return storeKit.isProUnlocked ? nil : "No previous unlock was found to restore."
        case .failed(let message):
            return "Error: \(message)"
        }
    }

    private var buyButtonLabel: String {
        if let product = storeKit.product {
            return "Unlock Full version — \(product.displayPrice)"
        }
        return "Unlock Full version"
    }

    private var buyDisabled: Bool {
        storeKit.isProUnlocked || storeKit.purchaseStatus == .loading || storeKit.purchaseStatus == .purchasing || storeKit.purchaseStatus == .restoring
    }

    private var restoreDisabled: Bool {
        storeKit.purchaseStatus == .loading || storeKit.purchaseStatus == .purchasing || storeKit.purchaseStatus == .restoring
    }

    private var statusColor: Color {
        if case .failed = storeKit.purchaseStatus { return .red }
        return OxoTheme.textLight
    }

    private var versionBuildLabel: String {
        "version \(OxoAppVersion.label)"
    }

    private static let unlockedNextStep =
        "Every pad's sound panel is now available. Reload Oxo Drums in your host app (AUM, Cubasis, Logic…) to use it."

    private static let freeSummary =
        "Only pad 1 of track 1 can be edited."

    private func tierPanel(icon: String, accent: Color, title: String, subtitle: String) -> some View {
        HStack(alignment: .top, spacing: 10) {
            Image(systemName: icon)
                .font(.system(size: 24))
                .foregroundColor(accent)

            VStack(alignment: .leading, spacing: 3) {
                Text(title)
                    .font(.system(size: 19, weight: .bold))
                    .foregroundColor(accent)
                Text(subtitle)
                    .font(.system(size: 13))
                    .foregroundColor(OxoTheme.text)
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
        .padding(12)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(
            RoundedRectangle(cornerRadius: 8)
                .fill(accent.opacity(0.14))
                .overlay(RoundedRectangle(cornerRadius: 8).stroke(accent.opacity(0.5), lineWidth: 1)))
    }

    /// The unmissable "it worked" state: replaces the status line for good
    /// once the entitlement is live, so a returning user sees it too.
    private var unlockedPanel: some View {
        tierPanel(icon: "checkmark.seal.fill",
                  accent: .green,
                  title: "Full version unlocked",
                  subtitle: Self.unlockedNextStep)
    }

    private var freePanel: some View {
        tierPanel(icon: "seal",
                  accent: .gray,
                  title: "Free version",
                  subtitle: Self.freeSummary)
    }

    var body: some View {
        ZStack {
            OxoTheme.panel.ignoresSafeArea()

            VStack(alignment: .leading, spacing: 16) {
                HStack(alignment: .lastTextBaseline, spacing: 8) {
                    Text("Oxo Drums")
                        .font(.system(size: 34, weight: .bold))
                        .foregroundColor(OxoTheme.text)
                    Text(versionBuildLabel)
                        .font(.system(size: 11, weight: .medium))
                        .foregroundColor(OxoTheme.textLight)
                        .opacity(0.8)
                }

                VStack(alignment: .leading, spacing: 8) {
                    Text("Use Oxo Drums inside hosts like AUM. This app handles Buy/Restore only.")
                        .font(.system(size: 14))
                        .foregroundColor(OxoTheme.text)

                    Text("In the free version every pad plays, but only pad 1 of track 1 has its sound panel unlocked. Unlock the Full version to edit every pad.")
                        .font(.system(size: 13))
                        .foregroundColor(OxoTheme.textLight)
                }

                if storeKit.isProUnlocked {
                    unlockedPanel
                } else {
                    freePanel
                    if let status = transientStatusText {
                        Text(status)
                            .font(.system(size: 13, weight: .semibold))
                            .foregroundColor(statusColor)
                    }
                }

                HStack(spacing: 10) {
                    // Hidden once unlocked: a greyed-out Buy button next to a
                    // success line still looks like a stuck purchase.
                    if !storeKit.isProUnlocked {
                        Button(buyButtonLabel) {
                            Task {
                                await storeKit.purchaseProUnlock()
                            }
                        }
                        .buttonStyle(.borderedProminent)
                        .disabled(buyDisabled)
                    }

                    Button("Restore Purchases") {
                        Task {
                            await storeKit.restorePurchases()
                        }
                    }
                    .buttonStyle(.bordered)
                    .disabled(restoreDisabled)
                }

#if DEBUG
                if oxoIAPLiveTestEnabled {
                    // -OxoIAPLiveTest: the shortcuts below are what we are
                    // testing, so they stay out of the way.
                    Text("LIVE IAP TEST (sandbox) — debug tier hooks disabled")
                        .font(.system(size: 11, weight: .semibold))
                        .foregroundColor(.orange)
                } else {
                    VStack(alignment: .leading, spacing: 6) {
                        Text("Debug test hooks")
                            .font(.system(size: 11, weight: .semibold))
                            .foregroundColor(OxoTheme.textLight)

                        HStack(spacing: 8) {
                            Button("Force Free") {
                                storeKit.debugForceEntitlementTier(.free)
                            }
                            .buttonStyle(.bordered)

                            Button("Force Pro") {
                                storeKit.debugForceEntitlementTier(.pro)
                            }
                            .buttonStyle(.bordered)
                        }
                    }
                }
#endif

                if !storeKit.isProUnlocked {
                    // Redundant next to the unlocked panel, which says it louder.
                    Text("After unlock/restore, re-open Oxo Drums in your host if needed.")
                        .font(.system(size: 12))
                        .foregroundColor(OxoTheme.textLight)
                }
            }
            .padding(22)
            .frame(maxWidth: 560, alignment: .leading)
        }
        .onChange(of: storeKit.purchaseStatus) { _, status in
            switch status {
            case .purchased:
                confirmation = Confirmation(title: "Full version unlocked",
                                            message: Self.unlockedNextStep)
            case .restored where storeKit.isProUnlocked:
                confirmation = Confirmation(title: "Purchase restored",
                                            message: Self.unlockedNextStep)
            case .restored:
                confirmation = Confirmation(title: "Nothing to restore",
                                            message: "No previous purchase was found on this Apple Account.")
            default:
                break
            }
        }
        .alert(confirmation?.title ?? "",
               isPresented: Binding(get: { confirmation != nil },
                                    set: { if !$0 { confirmation = nil } })) {
            Button("OK", role: .cancel) { confirmation = nil }
        } message: {
            Text(confirmation?.message ?? "")
        }
    }
}

#Preview {
    ContentView()
}

#if DEBUG
/// UI check without a Simulator window (iPadOS refuses a programmatic
/// rotation): `OXO_DEBUG_LANDSCAPE=1180x820` (simulator launch env,
/// `SIMCTL_CHILD_` prefix) lays the UI out at that LANDSCAPE size, turned
/// 90 degrees to fit the portrait screen — rotate the screenshot back
/// (`sips -r 270`). Touches land rotated: screenshots only.
private struct DebugLandscapeFrame: ViewModifier {
    private static let size: CGSize? = {
        guard let value = ProcessInfo.processInfo.environment["OXO_DEBUG_LANDSCAPE"] else { return nil }
        let parts = value.split(separator: "x").compactMap { Double($0) }
        return parts.count == 2 ? CGSize(width: parts[0], height: parts[1]) : nil
    }()

    func body(content: Content) -> some View {
        if let size = Self.size {
            content
                .frame(width: size.width, height: size.height)
                .rotationEffect(.degrees(90))
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .ignoresSafeArea()
        } else {
            content
        }
    }
}
#endif
