#if defined(__linux__)

#include "OxoLinuxXdnd.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <chrono>
#include <cstdio>
#include <cstring>

namespace oxo::lx {

namespace {

std::string PercentEncodePath(const std::string &path) {
    std::string out = "file://";
    for (unsigned char c : path) {
        const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                          c == '/' || c == '-' || c == '_' || c == '.' || c == '~';
        if (safe) {
            out.push_back((char)c);
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", (unsigned)c);
            out += hex;
        }
    }
    return out;
}

std::string BuildUriList(const std::vector<std::string> &paths) {
    std::string list;
    for (const std::string &p : paths) {
        if (p.empty()) continue;
        list += PercentEncodePath(p);
        list += "\r\n";
    }
    return list;
}

} // namespace

struct XdndSource::Impl {
    Display *dpy = nullptr;
    Window owner = 0;
    Atom xdndSelection = 0;
    Atom xdndAware = 0;
    Atom xdndEnter = 0;
    Atom xdndPosition = 0;
    Atom xdndStatus = 0;
    Atom xdndLeave = 0;
    Atom xdndDrop = 0;
    Atom xdndFinished = 0;
    Atom xdndActionCopy = 0;
    Atom targetsAtom = 0;
    Atom uriListAtom = 0;
    Atom plainTextAtom = 0;

    std::string uriList;
    Window target = 0;
    int targetVersion = 5;
    bool targetAccepted = false;
    bool owning = false;
    bool finishing = false;
    std::chrono::steady_clock::time_point finishDeadline{};

    bool EnsureDisplay() {
        if (dpy != nullptr) return true;
        dpy = XOpenDisplay(nullptr);
        if (dpy == nullptr) return false;
        Window root = DefaultRootWindow(dpy);
        owner = XCreateSimpleWindow(dpy, root, -10, -10, 1, 1, 0, 0, 0);
        if (owner == 0) {
            XCloseDisplay(dpy);
            dpy = nullptr;
            return false;
        }
        xdndSelection = XInternAtom(dpy, "XdndSelection", False);
        xdndAware = XInternAtom(dpy, "XdndAware", False);
        xdndEnter = XInternAtom(dpy, "XdndEnter", False);
        xdndPosition = XInternAtom(dpy, "XdndPosition", False);
        xdndStatus = XInternAtom(dpy, "XdndStatus", False);
        xdndLeave = XInternAtom(dpy, "XdndLeave", False);
        xdndDrop = XInternAtom(dpy, "XdndDrop", False);
        xdndFinished = XInternAtom(dpy, "XdndFinished", False);
        xdndActionCopy = XInternAtom(dpy, "XdndActionCopy", False);
        targetsAtom = XInternAtom(dpy, "TARGETS", False);
        uriListAtom = XInternAtom(dpy, "text/uri-list", False);
        plainTextAtom = XInternAtom(dpy, "text/plain", False);
        return true;
    }

    ~Impl() {
        if (dpy != nullptr) {
            if (owner != 0) XDestroyWindow(dpy, owner);
            XCloseDisplay(dpy);
            dpy = nullptr;
            owner = 0;
        }
    }

    int GetXdndVersion(Window w) const {
        if (dpy == nullptr || w == 0 || w == owner) return 0;
        Atom actualType = 0;
        int actualFormat = 0;
        unsigned long nitems = 0, bytesAfter = 0;
        unsigned char *data = nullptr;
        if (XGetWindowProperty(dpy, w, xdndAware, 0, 1, False, AnyPropertyType,
                               &actualType, &actualFormat, &nitems, &bytesAfter, &data) != Success ||
            data == nullptr) {
            return 0;
        }
        int version = 0;
        if (actualFormat == 32 && nitems >= 1) {
            version = (int)(*reinterpret_cast<unsigned long *>(data));
        }
        XFree(data);
        return version;
    }

    // Walks top-down from root to find the deepest window containing (rx, ry)
    // that declares XdndAware (handles WM frames / reparented apps).
    Window FindXdndTarget(int rx, int ry, int &outVersion) const {
        outVersion = 0;
        if (dpy == nullptr) return 0;
        Window cur = DefaultRootWindow(dpy);
        Window found = 0;
        int foundVer = 0;
        int cx = rx, cy = ry;
        for (int depth = 0; depth < 32; ++depth) {
            if (const int v = GetXdndVersion(cur); v >= 3) {
                found = cur;
                foundVer = v > 5 ? 5 : v;
            }
            Window child = 0;
            int nx = 0, ny = 0;
            if (!XTranslateCoordinates(dpy, cur, cur, cx, cy, &nx, &ny, &child) || child == 0) break;
            if (!XTranslateCoordinates(dpy, cur, child, cx, cy, &nx, &ny, &cur)) break;
            cur = child;
            cx = nx;
            cy = ny;
        }
        outVersion = foundVer;
        return found;
    }

    void SendClientMessage(Window to, Atom type, long d0, long d1, long d2, long d3, long d4) const {
        if (dpy == nullptr || to == 0) return;
        XEvent ev{};
        ev.xclient.type = ClientMessage;
        ev.xclient.window = to;
        ev.xclient.message_type = type;
        ev.xclient.format = 32;
        ev.xclient.data.l[0] = d0;
        ev.xclient.data.l[1] = d1;
        ev.xclient.data.l[2] = d2;
        ev.xclient.data.l[3] = d3;
        ev.xclient.data.l[4] = d4;
        XSendEvent(dpy, to, False, NoEventMask, &ev);
        XFlush(dpy);
    }

    void SendLeave() {
        if (target != 0) {
            SendClientMessage(target, xdndLeave, (long)owner, 0, 0, 0, 0);
            target = 0;
            targetAccepted = false;
        }
    }

    void PumpEvents() {
        if (dpy == nullptr) return;
        while (XPending(dpy) > 0) {
            XEvent ev{};
            XNextEvent(dpy, &ev);
            if (ev.type == ClientMessage) {
                if (ev.xclient.message_type == xdndStatus) {
                    if ((Window)ev.xclient.data.l[0] == target) {
                        targetAccepted = (ev.xclient.data.l[1] & 1L) != 0;
                    }
                } else if (ev.xclient.message_type == xdndFinished) {
                    finishing = false;
                    target = 0;
                    targetAccepted = false;
                    owning = false;
                }
            } else if (ev.type == SelectionRequest) {
                const XSelectionRequestEvent &req = ev.xselectionrequest;
                XEvent resp{};
                resp.xselection.type = SelectionNotify;
                resp.xselection.requestor = req.requestor;
                resp.xselection.selection = req.selection;
                resp.xselection.target = req.target;
                resp.xselection.time = req.time;
                resp.xselection.property = None;
                const Atom prop = req.property != None ? req.property : req.target;
                if (req.selection == xdndSelection) {
                    if (req.target == targetsAtom) {
                        Atom supported[2] = {uriListAtom, plainTextAtom};
                        XChangeProperty(dpy, req.requestor, prop, XA_ATOM, 32, PropModeReplace,
                                        reinterpret_cast<const unsigned char *>(supported), 2);
                        resp.xselection.property = prop;
                    } else if (req.target == uriListAtom || req.target == plainTextAtom) {
                        XChangeProperty(dpy, req.requestor, prop, req.target, 8, PropModeReplace,
                                        reinterpret_cast<const unsigned char *>(uriList.data()),
                                        (int)uriList.size());
                        resp.xselection.property = prop;
                    }
                }
                XSendEvent(dpy, req.requestor, False, 0, &resp);
                XFlush(dpy);
            } else if (ev.type == SelectionClear) {
                owning = false;
            }
        }
    }
};

XdndSource::XdndSource() : impl_(std::make_unique<Impl>()) {}
XdndSource::~XdndSource() = default;

void XdndSource::Start(const std::vector<std::string> &filePaths) {
    impl_->finishing = false;
    impl_->SendLeave();
    impl_->uriList = BuildUriList(filePaths);
    impl_->owning = false;
}

bool XdndSource::UpdateExternal() {
    if (impl_->uriList.empty()) return false;
    if (!impl_->EnsureDisplay()) return false;
    if (!impl_->owning) {
        XSetSelectionOwner(impl_->dpy, impl_->xdndSelection, impl_->owner, CurrentTime);
        XFlush(impl_->dpy);
        impl_->owning = (XGetSelectionOwner(impl_->dpy, impl_->xdndSelection) == impl_->owner);
        if (!impl_->owning) return false;
    }
    Window rootRet = 0, childRet = 0;
    int rx = 0, ry = 0, wx = 0, wy = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(impl_->dpy, DefaultRootWindow(impl_->dpy), &rootRet, &childRet, &rx, &ry, &wx, &wy, &mask)) {
        return false;
    }
    int version = 0;
    const Window nextTarget = impl_->FindXdndTarget(rx, ry, version);
    if (nextTarget != impl_->target) {
        impl_->SendLeave();
        impl_->target = nextTarget;
        impl_->targetVersion = version;
        impl_->targetAccepted = false;
        if (impl_->target != 0) {
            impl_->SendClientMessage(impl_->target, impl_->xdndEnter, (long)impl_->owner,
                                     ((long)impl_->targetVersion << 24), (long)impl_->uriListAtom,
                                     (long)impl_->plainTextAtom, 0);
        }
    }
    if (impl_->target != 0) {
        impl_->SendClientMessage(impl_->target, impl_->xdndPosition, (long)impl_->owner, 0,
                                 (((long)rx & 0xFFFFL) << 16) | ((long)ry & 0xFFFFL),
                                 (long)CurrentTime, (long)impl_->xdndActionCopy);
    }
    impl_->PumpEvents();
    return impl_->target != 0 && impl_->targetAccepted;
}

void XdndSource::LeaveExternal() {
    impl_->SendLeave();
}

void XdndSource::DropExternal() {
    if (impl_->target != 0 && impl_->targetAccepted) {
        impl_->SendClientMessage(impl_->target, impl_->xdndDrop, (long)impl_->owner, 0, (long)CurrentTime, 0, 0);
        impl_->finishing = true;
        impl_->finishDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        impl_->PumpEvents();
    } else {
        Cancel();
    }
}

void XdndSource::Cancel() {
    impl_->finishing = false;
    impl_->SendLeave();
    impl_->owning = false;
}

void XdndSource::Poll() {
    if (impl_->dpy == nullptr) return;
    if (impl_->owning || impl_->finishing) impl_->PumpEvents();
    if (impl_->finishing && std::chrono::steady_clock::now() >= impl_->finishDeadline) {
        impl_->finishing = false;
        impl_->target = 0;
        impl_->targetAccepted = false;
        impl_->owning = false;
    }
}

} // namespace oxo::lx

#endif
