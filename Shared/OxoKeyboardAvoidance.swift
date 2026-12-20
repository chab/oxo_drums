import SwiftUI
import Combine
#if canImport(UIKit)
import UIKit
#endif

@MainActor
final class OxoKeyboardObserver: NSObject, ObservableObject {
    @Published private(set) var height: CGFloat = 0

    override init() {
        super.init()
#if canImport(UIKit)
        let center = NotificationCenter.default
        center.addObserver(
            self,
            selector: #selector(handleKeyboardWillShow(_:)),
            name: UIResponder.keyboardWillShowNotification,
            object: nil)
        center.addObserver(
            self,
            selector: #selector(handleKeyboardWillChangeFrame(_:)),
            name: UIResponder.keyboardWillChangeFrameNotification,
            object: nil)
        center.addObserver(
            self,
            selector: #selector(handleKeyboardWillHide(_:)),
            name: UIResponder.keyboardWillHideNotification,
            object: nil)
#endif
    }

    deinit {
#if canImport(UIKit)
        NotificationCenter.default.removeObserver(self)
#endif
    }

#if canImport(UIKit)
    @objc private func handleKeyboardWillShow(_ notification: Notification) {
        applyKeyboard(notification: notification)
    }

    @objc private func handleKeyboardWillChangeFrame(_ notification: Notification) {
        applyKeyboard(notification: notification)
    }

    @objc private func handleKeyboardWillHide(_ notification: Notification) {
        _ = notification
        height = 0
    }

    private func applyKeyboard(notification: Notification) {
        guard let frame = notification.userInfo?[UIResponder.keyboardFrameEndUserInfoKey] as? CGRect else {
            return
        }
        height = max(0, frame.height)
    }
#endif
}

enum OxoDialogVerticalPlacement {
    static func centerOffset(
        availableHeight: CGFloat,
        dialogHeight: CGFloat,
        keyboardHeight: CGFloat,
        preferredTopRatio: CGFloat = 0.1,
        minimumTop: CGFloat = 12,
        keyboardGap: CGFloat = 12
    ) -> CGFloat {
        guard availableHeight > 0, dialogHeight > 0 else { return 0 }

        let naturalTop = (availableHeight - dialogHeight) * 0.5
        guard keyboardHeight > 0 else { return 0 }

        let maxTop = availableHeight - keyboardHeight - keyboardGap - dialogHeight
        guard naturalTop > maxTop else { return 0 }

        let preferredTop = max(minimumTop, availableHeight * preferredTopRatio)
        let targetTop = max(minimumTop, min(preferredTop, maxTop))
        return targetTop - naturalTop
    }
}
