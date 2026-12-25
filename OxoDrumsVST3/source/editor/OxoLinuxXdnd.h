#pragma once

#if defined(__linux__)

#include <memory>
#include <string>
#include <vector>

namespace oxo::lx {

// Minimal non-blocking XDnD v5 source on its own X11 connection (isolated from
// VSTGUI's private XCB connection so third_party/vst3sdk stays untouched).
// Offers `text/uri-list` for file paths dragged outside the plugin frame.
class XdndSource {
public:
    XdndSource();
    ~XdndSource();
    XdndSource(const XdndSource &) = delete;
    XdndSource &operator=(const XdndSource &) = delete;

    // Prepares URI payload and claims XdndSelection lazily when leaving frame.
    void Start(const std::vector<std::string> &filePaths);
    // Called on pointer motion while outside the plugin frame. Returns whether
    // the external window under the pointer accepted the drag.
    bool UpdateExternal();
    // Called when the pointer re-enters our plugin frame before release.
    void LeaveExternal();
    // Called on mouse release while outside our frame: sends XdndDrop and keeps
    // answering SelectionRequest asynchronously via Poll() for up to 3 seconds.
    void DropExternal();
    // Aborts any active or finishing external drag cleanly.
    void Cancel();
    // Non-blocking pump from onIdle(): answers SelectionRequest and finishes.
    void Poll();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace oxo::lx

#endif
