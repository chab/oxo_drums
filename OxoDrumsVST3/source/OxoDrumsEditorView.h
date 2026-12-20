#pragma once

#include "public.sdk/source/common/pluginview.h"

namespace oxo {

namespace vst3 {
class OxoDrumsVst3Engine;
}

// IPlugView that hosts the SwiftUI editor (NSHostingView created through the
// Swift bridge) inside the host-provided NSView. Freely resizable above a
// floor (min 640x320 — the drums root view is responsive and scales the
// fixed design space itself). Default = 1100 wide x the sampler-only content
// fit; the first sequencer OFF->ON flip grows the height once (auto-fit,
// one-shot per instance).
class OxoDrumsEditorView : public Steinberg::CPluginView {
public:
    explicit OxoDrumsEditorView(vst3::OxoDrumsVst3Engine* engine);
    ~OxoDrumsEditorView() SMTG_OVERRIDE;

    Steinberg::tresult PLUGIN_API isPlatformTypeSupported(Steinberg::FIDString type) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API canResize() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API checkSizeConstraint(Steinberg::ViewRect* rect) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API onSize(Steinberg::ViewRect* newSize) SMTG_OVERRIDE;
    void attachedToParent() SMTG_OVERRIDE;
    void removedFromParent() SMTG_OVERRIDE;

    /// Ask the HOST to resize the editor window (plugFrame->resizeView),
    /// clamped through checkSizeConstraint. Main thread; no-op unframed.
    void requestHostResize(double width, double height);

private:
    void rememberSize();

    vst3::OxoDrumsVst3Engine* engine_ = nullptr;
    int requestedWidth_ = -1; // our zoom menu's resize, remembered when the host applies it
    double settledAt_ = 0.0;  // host resizes before it are the host's own (opening)
    void* nsView_ = nullptr; // retained NSView* from the Swift bridge
};

} // namespace oxo
