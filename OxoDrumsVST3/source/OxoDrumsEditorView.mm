#include "OxoDrumsEditorView.h"

#include "OxoDrumsVst3Engine.h"
#include "editor/OxoVst3Bridge.h"
#include "pluginterfaces/gui/iplugview.h"

#import <AppKit/AppKit.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>

using namespace Steinberg;

namespace oxo {

namespace {
// OXO DRUMS: the root is the 1360 x 853 Drums canvas (DrumsL), width-driven
// with the height following (DrumsRootView.contentHeight); the default opens
// at 100 % (the Simple panel inside is at its real size). Floor 680 = 50 %.
// The fallback only covers a failed Swift call.
constexpr int kDefaultEditorWidth = 1360;
constexpr int kFallbackEditorHeight = 853;
constexpr int kMinEditorWidth = 680;
// Height floor for the fallback only: the live constraint is aspect-locked
// (height = the content fit at the width), so no separate height floor —
// Sample's 320 held the window tall once the fit dropped below it and left a
// black band under the shrinking panel.
constexpr int kMinEditorHeight = 1;

// USER PREFERENCE: the user's last editor width, in the mac defaults suite
// shared with the Swift side (OxoStorage.sharedDefaults). A NEW instance
// opens at this width instead of kDefaultEditorWidth and pins it into its
// session (chunk size tail); an instance with a size of its own keeps it.
// Width only: the height is always the content fit at the width.
NSString* const kDefaultsSuiteName = @"com.oxo.music.oxodrums";
NSString* const kEditorWidthDefaultsKey = @"oxo.editorWidth";

NSUserDefaults* SharedDefaults() {
    static NSUserDefaults* defaults = [[NSUserDefaults alloc] initWithSuiteName:kDefaultsSuiteName];
    return defaults ?: [NSUserDefaults standardUserDefaults];
}

int PreferredEditorWidth() {
    const NSInteger saved = [SharedDefaults() integerForKey:kEditorWidthDefaultsKey];
    return saved >= kMinEditorWidth ? (int)saved : kDefaultEditorWidth;
}

void RememberEditorWidth(int width) {
    if (width < kMinEditorWidth) {
        return;
    }
    NSUserDefaults* defaults = SharedDefaults();
    if ([defaults integerForKey:kEditorWidthDefaultsKey] != width) {
        [defaults setInteger:width forKey:kEditorWidthDefaultsKey];
    }
}

// Host resizes right after opening are the host's own, not the user's.
constexpr double kSettleSeconds = 1.0;

double Now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
}

OxoDrumsEditorView::OxoDrumsEditorView(vst3::OxoDrumsVst3Engine* engine)
    : CPluginView(nullptr), engine_(engine) {
    // Reopen where the user left it: the engine remembers the last applied
    // size (onSize) across editor close/reopen within the instance.
    double lastWidth = 0.0;
    double lastHeight = 0.0;
    if (engine != nullptr && engine->GetLastEditorSize(lastWidth, lastHeight)) {
        rect = ViewRect(0, 0,
                        std::max((int32)std::lround(lastWidth), (int32)kMinEditorWidth),
                        std::max((int32)std::lround(lastHeight), (int32)kMinEditorHeight));
        return;
    }
    // Fresh instance: the width the user last resized to (preference), else
    // the default. Swift owns the layout math (contentHeight), so the rect
    // cannot drift from what the root view actually draws.
    const int width = PreferredEditorWidth();
    const double fitHeight = OxoVst3EditorFitContentHeight((double)width, 0);
    const int height = fitHeight > 0
        ? std::max((int)std::lround(fitHeight), kMinEditorHeight)
        : kFallbackEditorHeight;
    rect = ViewRect(0, 0, width, height);
    if (engine != nullptr) {
        engine->SetLastEditorSize((double)width, (double)height);
    }
}

// A user resize: this instance's size (session) + the user's last one
// (where a new instance starts).
void OxoDrumsEditorView::rememberSize() {
    if (engine_ != nullptr) {
        engine_->SetLastEditorSize((double)rect.getWidth(), (double)rect.getHeight());
    }
    RememberEditorWidth(rect.getWidth());
}

// Last-chance cleanup if the host drops the view without calling removed():
// the release path invalidates the Swift holder so no late main-queue
// callback can reach the (soon dead) engine pointer.
OxoDrumsEditorView::~OxoDrumsEditorView() {
    removedFromParent();
}

tresult PLUGIN_API OxoDrumsEditorView::isPlatformTypeSupported(FIDString type) {
    if (type != nullptr && strcmp(type, kPlatformTypeNSView) == 0) {
        return kResultTrue;
    }
    return kResultFalse;
}

tresult PLUGIN_API OxoDrumsEditorView::canResize() {
    return kResultTrue;
}

tresult PLUGIN_API OxoDrumsEditorView::checkSizeConstraint(ViewRect* newRect) {
    if (newRect == nullptr) {
        return kInvalidArgument;
    }

    // Aspect-locked: the root is WIDTH-driven (1360x853, height follows),
    // so the window height is always the content fit at the requested width.
    // Any other height leaves a black band (too tall) or clips the knobs
    // (too short). Width floor only.
    const int clampedWidth = std::max(newRect->getWidth(), kMinEditorWidth);
    const double fitHeight = OxoVst3EditorFitContentHeight((double)clampedWidth, 0);
    const int clampedHeight = fitHeight > 0
        ? std::max((int)std::lround(fitHeight), kMinEditorHeight)
        : std::max(newRect->getHeight(), kMinEditorHeight);
    newRect->right = newRect->left + clampedWidth;
    newRect->bottom = newRect->top + clampedHeight;
    return kResultTrue;
}

tresult PLUGIN_API OxoDrumsEditorView::onSize(ViewRect* newSize) {
    if (newSize == nullptr) {
        return kInvalidArgument;
    }

    const bool changed = newSize->getWidth() != rect.getWidth();
    rect = *newSize;
    // Our zoom menu's resize, or the host's frame dragged once the editor
    // has settled and when the width changes (opening sizes are the host's
    // own; hosts may round ours by a pixel). Other sizes the host imposes
    // change neither the session nor the preference.
    if (requestedWidth_ >= 0 && std::abs(requestedWidth_ - rect.getWidth()) <= 1) {
        requestedWidth_ = -1;
        rememberSize();
    } else if (changed && nsView_ != nullptr && Now() >= settledAt_) {
        rememberSize();
    }

    if (nsView_ != nullptr) {
        NSView* view = (__bridge NSView*)nsView_;
        NSRect frame = NSMakeRect(0,
                                  0,
                                  static_cast<CGFloat>(rect.getWidth()),
                                  static_cast<CGFloat>(rect.getHeight()));
        if (!NSEqualRects(view.frame, frame)) {
            [view setFrame:frame];
        }
        [view setNeedsLayout:YES];
    }

    return kResultTrue;
}

void OxoDrumsEditorView::attachedToParent() {
    NSView* parent = (__bridge NSView*)systemWindow;
    if (parent == nil || engine_ == nullptr || nsView_ != nullptr) {
        return;
    }
    OxoVst3EngineHooks hooks = vst3::MakeEngineHooks(engine_);
    void* created = OxoVst3EditorViewCreate(&hooks,
                                            (double)rect.getWidth(),
                                            (double)rect.getHeight());
    if (created == nullptr) {
        return;
    }
    NSView* view = (__bridge NSView*)created;
    view.frame = parent.bounds;
    view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    [parent addSubview:view];
    nsView_ = created;
    settledAt_ = Now() + kSettleSeconds;
    // The Swift editor's auto-fit request rides the engine (it never holds
    // the view); registered after the view exists, cleared before it dies.
    engine_->SetEditorResizeHandler([this](double width, double height) {
        requestHostResize(width, height);
    });
}

void OxoDrumsEditorView::removedFromParent() {
    if (engine_ != nullptr) {
        engine_->SetEditorResizeHandler(nullptr);
    }
    if (nsView_ != nullptr) {
        OxoVst3EditorViewRelease(nsView_);
        nsView_ = nullptr;
    }
}

// Main thread (the Swift sink fires there). The host owns the actual resize:
// it calls back into onSize, which lays the NSView out as usual.
void OxoDrumsEditorView::requestHostResize(double width, double height) {
    if (plugFrame == nullptr) {
        return;
    }
    ViewRect newRect(0, 0,
                     (int32)std::lround(width),
                     (int32)std::lround(height));
    checkSizeConstraint(&newRect);
    requestedWidth_ = newRect.getWidth();
    if (plugFrame->resizeView(this, &newRect) != kResultOk) {
        requestedWidth_ = -1;
    }
}

} // namespace oxo
