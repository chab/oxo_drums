# Patches for VSTGUI's Linux X11/Cairo backend (third_party/vst3sdk is a
# read-only submodule, so we compile generated copies into the build tree and
# swap them into the `vstgui` target, matching the AUv2 patch pattern).
#
# Fixes applied:
# 1. x11platform.cpp / x11frame.cpp: Cairo XCB device lifetime on editor
#    close/reopen (`CairoGraphicsDeviceFactory::addDevice` kept a reference
#    forever across `xcb_disconnect()`, leaving a zombie `cairo_xcb_connection_t`
#    whose freed `xcb_connection_t` triggered cairo-xcb-screen asserts and
#    pthread_mutex_lock aborts on reopen/resize); reset cached cursor XIDs and
#    handles in `RunLoop::Impl::exit()`; split `kCursorSizeAll` (4-way move)
#    from `kCursorCrosshair` (marquee select).
# 2. x11frame.cpp / x11utils.cpp: clamp/round resize sizes to >= 1 and flush
#    the window surface before resizing; forward unconsumed X11 KeyPress /
#    KeyRelease events to the host parent window (keeps DAW Spacebar transport
#    working when the plugin has focus); implement `Frame::getCurrentModifiers`
#    via `xcb_query_pointer` so stationary modifier changes update cursors;
#    remove `XCB_EVENT_MASK_POINTER_MOTION_HINT` + leaked `xcb_get_motion_events`;
#    destroy child X11 window on `~ChildWindow`.

if(NOT SMTG_LINUX OR NOT TARGET vstgui)
    return()
endif()

set(OXO_VSTGUI_LINUX_DIR "${vst3sdk_SOURCE_DIR}/vstgui4/vstgui/lib/platform/linux")
set(OXO_VSTGUI_PATCH_DIR "${PROJECT_BINARY_DIR}/vstgui_patched")
file(MAKE_DIRECTORY "${OXO_VSTGUI_PATCH_DIR}")

function(oxo_patch_replace VAR_NAME ANCHOR REPLACEMENT LABEL)
    string(FIND "${${VAR_NAME}}" "${ANCHOR}" _pos)
    if(_pos EQUAL -1)
        message(FATAL_ERROR "[Oxo] Linux VSTGUI patch anchor not found (${LABEL})")
    endif()
    string(REPLACE "${ANCHOR}" "${REPLACEMENT}" _out "${${VAR_NAME}}")
    set(${VAR_NAME} "${_out}" PARENT_SCOPE)
endfunction()

function(oxo_swap_vstgui_source REL_NAME PATCHED_PATH)
    get_target_property(_sources vstgui SOURCES)
    set(_found FALSE)
    set(_new_sources "")
    foreach(_src IN LISTS _sources)
        if(_src STREQUAL "platform/linux/${REL_NAME}" OR _src STREQUAL "${OXO_VSTGUI_LINUX_DIR}/${REL_NAME}")
            list(APPEND _new_sources "${PATCHED_PATH}")
            set(_found TRUE)
        else()
            list(APPEND _new_sources "${_src}")
        endif()
    endforeach()
    if(NOT _found)
        message(FATAL_ERROR "[Oxo] platform/linux/${REL_NAME} not found in vstgui target SOURCES")
    endif()
    set_target_properties(vstgui PROPERTIES SOURCES "${_new_sources}")
endfunction()

# ---- 1. x11platform.cpp ------------------------------------------------------
file(READ "${OXO_VSTGUI_LINUX_DIR}/x11platform.cpp" _x11platform)

oxo_patch_replace(_x11platform
"	std::array<xcb_cursor_t, CCursorType::kCursorIBeam + 1> cursors {{XCB_CURSOR_NONE}};"
"	std::array<xcb_cursor_t, CCursorType::kCursorCrosshair + 1> cursors {{XCB_CURSOR_NONE}};"
    "x11platform cursors array size includes kCursorCrosshair")

oxo_patch_replace(_x11platform
"		auto screen = xcb_aux_get_screen (xcbConnection, screenNo);
		xcb_cursor_context_new (xcbConnection, screen, &cursorContext);"
"		auto screen = xcb_aux_get_screen (xcbConnection, screenNo);
		xcb_cursor_context_new (xcbConnection, screen, &cursorContext);
		gOxoCursorContext = cursorContext;
		gOxoRootWindow = screen ? screen->root : XCB_WINDOW_NONE;"
    "x11platform capture cursor context & root")

oxo_patch_replace(_x11platform
"#include <array>"
"#include <array>
#include <vector>"
    "x11platform includes")

oxo_patch_replace(_x11platform
"namespace X11 {

//------------------------------------------------------------------------
namespace {"
"namespace X11 {

static xcb_cursor_context_t* gOxoCursorContext = nullptr;
static xcb_window_t gOxoRootWindow = XCB_WINDOW_NONE;

//------------------------------------------------------------------------
namespace {"
    "x11platform custom cursor globals")

oxo_patch_replace(_x11platform
"		cairo_device_finish (device);
		cairo_device_destroy (device);
		device = nullptr;

		if (xcbConnection)
		{
			if (xkbUnprocessedState)
				xkb_state_unref (xkbUnprocessedState);
			if (xkbState)
				xkb_state_unref (xkbState);
			if (xkbKeymap)
				xkb_keymap_unref (xkbKeymap);
			if (xkbContext)
				xkb_context_unref (xkbContext);
			if (cursorContext)
			{
				for (auto c : cursors)
				{
					if (c != XCB_CURSOR_NONE)
						xcb_free_cursor (xcbConnection, c);
				}
				xcb_cursor_context_free (cursorContext);
			}

			xcb_disconnect (xcbConnection);
		}
		runLoop->unregisterEventHandler (this);
		runLoop = nullptr;"
"		if (device)
		{
			cairo_device_finish (device);
			cairo_device_destroy (device);
			device = nullptr;
		}

		if (xcbConnection)
		{
			if (xkbUnprocessedState)
			{
				xkb_state_unref (xkbUnprocessedState);
				xkbUnprocessedState = nullptr;
			}
			if (xkbState)
			{
				xkb_state_unref (xkbState);
				xkbState = nullptr;
			}
			if (xkbKeymap)
			{
				xkb_keymap_unref (xkbKeymap);
				xkbKeymap = nullptr;
			}
			if (xkbContext)
			{
				xkb_context_unref (xkbContext);
				xkbContext = nullptr;
			}
			if (cursorContext)
			{
				for (auto c : cursors)
				{
					if (c != XCB_CURSOR_NONE)
						xcb_free_cursor (xcbConnection, c);
				}
				cursors.fill (XCB_CURSOR_NONE);
				xcb_cursor_context_free (cursorContext);
				cursorContext = nullptr;
			}
			gOxoCursorContext = nullptr;
			gOxoRootWindow = XCB_WINDOW_NONE;

			xcb_disconnect (xcbConnection);
			xcbConnection = nullptr;
		}
		windowEventHandlerMap.clear ();
		runLoop->unregisterEventHandler (this);
		runLoop = nullptr;"
    "x11platform RunLoop::Impl::exit")

oxo_patch_replace(_x11platform
"constexpr auto CursorSizeAllNames = //
	CharPtrArray<4> {\"cross\", \"diamond-cross\", \"cross-reverse\", \"crosshair\"};"
"constexpr auto CursorCrosshairNames = //
	CharPtrArray<4> {\"crosshair\", \"cross\", \"tcross\", \"diamond-cross\"};
constexpr auto CursorSizeAllNames = //
	CharPtrArray<5> {\"fleur\", \"move\", \"all-scroll\", \"size_all\", \"grab\"};"
    "x11platform cursor tables")

oxo_patch_replace(_x11platform
"constexpr auto CursorHandNames = //
	CharPtrArray<4> {\"openhand\", \"hand1\", \"all_scroll\", \"all-scroll\"};"
"constexpr auto CursorHandNames = //
	CharPtrArray<4> {\"pointer\", \"hand2\", \"pointing_hand\", \"hand1\"};"
    "x11platform kCursorHand pointing finger")

oxo_patch_replace(_x11platform
"			case kCursorCrosshair:
			case kCursorSizeAll:
				cursorID = makeCursor (impl->cursorContext, CursorSizeAllNames);
				break;"
"			case kCursorCrosshair:
				cursorID = makeCursor (impl->cursorContext, CursorCrosshairNames);
				break;
			case kCursorSizeAll:
				cursorID = makeCursor (impl->cursorContext, CursorSizeAllNames);
				break;"
    "x11platform kCursorCrosshair vs kCursorSizeAll")

oxo_patch_replace(_x11platform
"void RunLoop::setDevice (cairo_device_t* device)
{
	if (impl->device != device)
	{
		cairo_device_destroy (impl->device);
		impl->device = cairo_device_reference (device);
	}
}"
"void RunLoop::setDevice (cairo_device_t* device)
{
	if (impl->device != device)
	{
		if (impl->device)
			cairo_device_destroy (impl->device);
		impl->device = device ? cairo_device_reference (device) : nullptr;
	}
}

uint32_t oxoLoadNamedCursor (const char* const* names, size_t count)
{
	if (!gOxoCursorContext || !names)
		return XCB_CURSOR_NONE;
	for (size_t i = 0; i < count; ++i)
	{
		if (names[i])
		{
			auto id = xcb_cursor_load_cursor (gOxoCursorContext, names[i]);
			if (id != XCB_CURSOR_NONE)
				return id;
		}
	}
	return XCB_CURSOR_NONE;
}

uint32_t oxoCreateShapeCursor (const uint8_t* pixels, uint16_t size, uint16_t hotX, uint16_t hotY)
{
	auto* xcb = RunLoop::instance ().getXcbConnection ();
	if (!xcb || !pixels || size == 0 || gOxoRootWindow == XCB_WINDOW_NONE)
		return XCB_CURSOR_NONE;
	const auto* setup = xcb_get_setup (xcb);
	const bool msb = setup && setup->bitmap_format_bit_order == XCB_IMAGE_ORDER_MSB_FIRST;
	const uint32_t stride = (size + 7u) / 8u;
	std::vector<uint8_t> srcBits (stride * size, 0);
	std::vector<uint8_t> maskBits (stride * size, 0);
	for (uint16_t y = 0; y < size; ++y)
	{
		for (uint16_t x = 0; x < size; ++x)
		{
			const uint8_t v = pixels[y * size + x];
			if (v == 0)
				continue;
			const uint32_t idx = y * stride + (x >> 3);
			const uint8_t bit = msb ? static_cast<uint8_t> (0x80u >> (x & 7u))
									: static_cast<uint8_t> (1u << (x & 7u));
			maskBits[idx] |= bit;
			if (v == 1)
				srcBits[idx] |= bit;
		}
	}
	xcb_pixmap_t srcPm = xcb_generate_id (xcb);
	xcb_pixmap_t maskPm = xcb_generate_id (xcb);
	xcb_gcontext_t gc = xcb_generate_id (xcb);
	xcb_create_pixmap (xcb, 1, srcPm, gOxoRootWindow, size, size);
	xcb_create_pixmap (xcb, 1, maskPm, gOxoRootWindow, size, size);
	const uint32_t gcVals[2] = {1u, 0u};
	xcb_create_gc (xcb, gc, srcPm, XCB_GC_FOREGROUND | XCB_GC_BACKGROUND, gcVals);
	xcb_put_image (xcb, XCB_IMAGE_FORMAT_XY_BITMAP, srcPm, gc, size, size, 0, 0, 0, 1,
				   static_cast<uint32_t> (srcBits.size ()), srcBits.data ());
	xcb_put_image (xcb, XCB_IMAGE_FORMAT_XY_BITMAP, maskPm, gc, size, size, 0, 0, 0, 1,
				   static_cast<uint32_t> (maskBits.size ()), maskBits.data ());
	xcb_cursor_t cid = xcb_generate_id (xcb);
	xcb_create_cursor (xcb, cid, srcPm, maskPm, 0xFFFF, 0xFFFF, 0xFFFF, 0, 0, 0, hotX, hotY);
	xcb_free_gc (xcb, gc);
	xcb_free_pixmap (xcb, srcPm);
	xcb_free_pixmap (xcb, maskPm);
	xcb_flush (xcb);
	return cid;
}

void oxoFreeCursor (uint32_t cursorId)
{
	if (cursorId == XCB_CURSOR_NONE)
		return;
	if (auto* xcb = RunLoop::instance ().getXcbConnection ())
	{
		xcb_free_cursor (xcb, cursorId);
		xcb_flush (xcb);
	}
}"
    "x11platform RunLoop::setDevice + custom cursor helpers")

set(_x11platform_out "${OXO_VSTGUI_PATCH_DIR}/x11platform.cpp")
file(WRITE "${_x11platform_out}" "${_x11platform}")
oxo_swap_vstgui_source("x11platform.cpp" "${_x11platform_out}")

# ---- 2. x11frame.cpp ---------------------------------------------------------
file(READ "${OXO_VSTGUI_LINUX_DIR}/x11frame.cpp" _x11frame)

oxo_patch_replace(_x11frame
"#include <unordered_map>"
"#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>"
    "x11frame includes")

oxo_patch_replace(_x11frame
"		device =
			getPlatformFactory ().asLinuxFactory ()->getCairoGraphicsDeviceFactory ().addDevice (
				cairo_surface_get_device (s));
		onSizeChanged (window.getSize ());
	}

	void onSizeChanged (const CPoint& size)
	{
		cairo_xcb_surface_set_size (windowSurface, size.x, size.y);
		backBuffer = Cairo::SurfaceHandle (cairo_surface_create_similar (
			windowSurface, CAIRO_CONTENT_COLOR_ALPHA, size.x, size.y));
		backBufferSize.setSize (size);
		auto cairoDevice = std::static_pointer_cast<CairoGraphicsDevice> (device);
		drawContext = std::make_shared<CairoGraphicsDeviceContext> (*cairoDevice, backBuffer);
	}

	void draw (const CInvalidRectList& dirtyRects, IPlatformFrameCallback* frame)
	{
		drawContext->beginDraw ();"
"		auto* cairoDev = cairo_surface_get_device (s);
		RunLoop::instance ().setDevice (cairoDev);
		device = std::make_shared<CairoGraphicsDevice> (cairoDev);
		onSizeChanged (window.getSize ());
	}

	void onSizeChanged (const CPoint& size)
	{
		const int w = std::max (1, static_cast<int> (std::lround (size.x)));
		const int h = std::max (1, static_cast<int> (std::lround (size.y)));
		cairo_surface_flush (windowSurface);
		cairo_xcb_surface_set_size (windowSurface, w, h);
		backBuffer = Cairo::SurfaceHandle (cairo_surface_create_similar (
			windowSurface, CAIRO_CONTENT_COLOR_ALPHA, w, h));
		backBufferSize.setSize (CPoint (w, h));
		auto cairoDevice = std::static_pointer_cast<CairoGraphicsDevice> (device);
		drawContext = std::make_shared<CairoGraphicsDeviceContext> (*cairoDevice, backBuffer);
	}

	void draw (const CInvalidRectList& dirtyRects, IPlatformFrameCallback* frame)
	{
		if (!drawContext || dirtyRects.data ().empty ())
			return;
		drawContext->beginDraw ();"
    "x11frame DrawHandler")

oxo_patch_replace(_x11frame
"	ChildWindow window;
	DrawHandler drawHandler;
	DoubleClickDetector doubleClickDetector;
	IPlatformFrameCallback* frame;
	std::unique_ptr<GenericOptionMenuTheme> genericOptionMenuTheme;
	SharedPointer<RedrawTimerHandler> redrawTimer;
	RectList dirtyRects;
	CCursorType currentCursor {kCursorDefault};
	uint32_t pointerGrabed {0};
	XdndHandler dndHandler;

	//------------------------------------------------------------------------
	Impl (::Window parent, CPoint size, IPlatformFrameCallback* frame)
	: window (parent, size), drawHandler (window), frame (frame), dndHandler (&window, frame)
	{"
"	xcb_window_t parentWindow {XCB_WINDOW_NONE};
	ChildWindow window;
	DrawHandler drawHandler;
	DoubleClickDetector doubleClickDetector;
	IPlatformFrameCallback* frame;
	std::unique_ptr<GenericOptionMenuTheme> genericOptionMenuTheme;
	SharedPointer<RedrawTimerHandler> redrawTimer;
	RectList dirtyRects;
	CCursorType currentCursor {kCursorDefault};
	xcb_cursor_t customCursor {XCB_CURSOR_NONE};
	uint32_t pointerGrabed {0};
	std::array<uint64_t, 4> consumedKeys {{0, 0, 0, 0}};
	XdndHandler dndHandler;

	//------------------------------------------------------------------------
	Impl (::Window parent, CPoint size, IPlatformFrameCallback* frame)
	: parentWindow (static_cast<xcb_window_t> (parent)), window (parent, size), drawHandler (window), frame (frame), dndHandler (&window, frame)
	{
		gOxoFrameCursorSetters[window.getID ()] = [this] (uint32_t cid) { setCustomCursor (cid); };"
    "x11frame Impl members")

oxo_patch_replace(_x11frame
"struct Frame::Impl : IFrameEventHandler"
"static std::unordered_map<uint32_t, std::function<void (uint32_t)>> gOxoFrameCursorSetters;

struct Frame::Impl : IFrameEventHandler"
    "x11frame gOxoFrameCursorSetters map")

oxo_patch_replace(_x11frame
"	~Impl () noexcept { RunLoop::instance ().unregisterWindowEventHandler (window.getID ()); }"
"	~Impl () noexcept
	{
		gOxoFrameCursorSetters.erase (window.getID ());
		RunLoop::instance ().unregisterWindowEventHandler (window.getID ());
	}"
    "x11frame Impl destructor erase gOxoFrameCursorSetters")

oxo_patch_replace(_x11frame
"	void setCursor (CCursorType cursor)
	{
		if (currentCursor == cursor)
			return;
		currentCursor = cursor;
		setCursorInternal (cursor);
	}

	//------------------------------------------------------------------------
	void setCursorInternal (CCursorType cursor)
	{
		auto xcb = RunLoop::instance ().getXcbConnection ();
		xcb_params_cw_t params;
		params.cursor = RunLoop::instance ().getCursorID (cursor);
		xcb_aux_change_window_attributes (xcb, window.getID (), XCB_CW_CURSOR, &params);
		xcb_aux_sync (xcb);
		xcb_flush (xcb);
	}"
"	void setCursor (CCursorType cursor)
	{
		if (customCursor == XCB_CURSOR_NONE && currentCursor == cursor)
			return;
		customCursor = XCB_CURSOR_NONE;
		currentCursor = cursor;
		setCursorInternal (cursor);
	}

	//------------------------------------------------------------------------
	void setCustomCursor (xcb_cursor_t cursorId)
	{
		if (cursorId == XCB_CURSOR_NONE)
		{
			setCursor (kCursorDefault);
			return;
		}
		if (customCursor == cursorId)
			return;
		customCursor = cursorId;
		setCursorIdInternal (cursorId);
	}

	//------------------------------------------------------------------------
	void setCursorIdInternal (xcb_cursor_t cursorId)
	{
		auto xcb = RunLoop::instance ().getXcbConnection ();
		if (!xcb)
			return;
		xcb_params_cw_t params;
		params.cursor = cursorId;
		xcb_aux_change_window_attributes (xcb, window.getID (), XCB_CW_CURSOR, &params);
		xcb_aux_sync (xcb);
		xcb_flush (xcb);
	}

	//------------------------------------------------------------------------
	void setCursorInternal (CCursorType cursor)
	{
		setCursorIdInternal (RunLoop::instance ().getCursorID (cursor));
	}"
    "x11frame custom cursor support")

oxo_patch_replace(_x11frame
"		else
		{
			setCursorInternal (currentCursor);
		}"
"		else if (customCursor != XCB_CURSOR_NONE)
		{
			setCursorIdInternal (customCursor);
		}
		else
		{
			setCursorInternal (currentCursor);
		}"
    "x11frame restore custom cursor on enter")

oxo_patch_replace(_x11frame
"bool Frame::setMouseCursor (CCursorType type)
{
	impl->setCursor (type);
	return true;
}"
"bool Frame::setMouseCursor (CCursorType type)
{
	impl->setCursor (type);
	return true;
}

void oxoSetCustomFrameCursor (IPlatformFrame* platformFrame, uint32_t cursorId)
{
	if (!platformFrame)
		return;
	const uint32_t wid =
		static_cast<uint32_t> (reinterpret_cast<std::uintptr_t> (platformFrame->getPlatformRepresentation ()));
	auto it = gOxoFrameCursorSetters.find (wid);
	if (it != gOxoFrameCursorSetters.end ())
		it->second (cursorId);
}"
    "x11frame oxoSetCustomFrameCursor")

oxo_patch_replace(_x11frame
"	void onEvent (xcb_key_press_event_t& event) override
	{
		auto type = (event.response_type & ~0x80);
		auto keyEvent = RunLoop::instance ().getCurrentKeyEvent ();
		frame->platformOnEvent (keyEvent);
	}"
"	void onEvent (xcb_key_press_event_t& event) override
	{
		auto type = (event.response_type & ~0x80);
		auto keyEvent = RunLoop::instance ().getCurrentKeyEvent ();
		frame->platformOnEvent (keyEvent);
		const uint8_t code = event.detail;
		auto& word = consumedKeys[code >> 6];
		const uint64_t bit = uint64_t (1) << (code & 63);
		if (type == XCB_KEY_PRESS)
		{
			if (keyEvent.consumed)
			{
				word |= bit;
				return;
			}
			word &= ~bit;
		}
		else if (type == XCB_KEY_RELEASE)
		{
			if ((word & bit) != 0)
			{
				word &= ~bit;
				return;
			}
		}
		if (parentWindow != XCB_WINDOW_NONE)
		{
			auto xcb = RunLoop::instance ().getXcbConnection ();
			if (xcb)
			{
				xcb_key_press_event_t fwd = event;
				fwd.response_type = type;
				fwd.event = parentWindow;
				fwd.child = XCB_WINDOW_NONE;
				const uint32_t mask = (type == XCB_KEY_PRESS) ? XCB_EVENT_MASK_KEY_PRESS
															  : XCB_EVENT_MASK_KEY_RELEASE;
				xcb_send_event (xcb, 1, parentWindow, mask, reinterpret_cast<const char*> (&fwd));
				xcb_flush (xcb);
			}
		}
	}"
    "x11frame key forwarding")

oxo_patch_replace(_x11frame
"		frame->platformOnEvent (moveEvent);
		// make sure we get more motion events
		auto xcb = RunLoop::instance ().getXcbConnection ();
		xcb_get_motion_events (xcb, window.getID (), event.time, event.time + 10000000);"
"		frame->platformOnEvent (moveEvent);"
    "x11frame remove leaked xcb_get_motion_events")

oxo_patch_replace(_x11frame
"bool Frame::getCurrentModifiers (Modifiers& modifiers) const
{
	return false;
}"
"bool Frame::getCurrentModifiers (Modifiers& modifiers) const
{
	auto xcb = RunLoop::instance ().getXcbConnection ();
	if (!xcb)
		return false;
	auto cookie = xcb_query_pointer (xcb, getX11WindowID ());
	auto* reply = xcb_query_pointer_reply (xcb, cookie, nullptr);
	if (!reply)
		return false;
	modifiers.clear ();
	if (reply->mask & XCB_MOD_MASK_SHIFT)
		modifiers.add (ModifierKey::Shift);
	if (reply->mask & XCB_MOD_MASK_CONTROL)
		modifiers.add (ModifierKey::Control);
	if (reply->mask & (XCB_MOD_MASK_1 | XCB_MOD_MASK_5))
		modifiers.add (ModifierKey::Alt);
	if (reply->mask & XCB_MOD_MASK_4)
		modifiers.add (ModifierKey::Super);
	free (reply);
	return true;
}"
    "x11frame Frame::getCurrentModifiers")

set(_x11frame_out "${OXO_VSTGUI_PATCH_DIR}/x11frame.cpp")
file(WRITE "${_x11frame_out}" "${_x11frame}")
oxo_swap_vstgui_source("x11frame.cpp" "${_x11frame_out}")

# ---- 3. x11utils.cpp ---------------------------------------------------------
file(READ "${OXO_VSTGUI_LINUX_DIR}/x11utils.cpp" _x11utils)

oxo_patch_replace(_x11utils
"#include \"x11utils.h\""
"#include \"x11utils.h\"
#include <algorithm>
#include <cmath>"
    "x11utils includes")

oxo_patch_replace(_x11utils
"		XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_POINTER_MOTION_HINT |"
"		XCB_EVENT_MASK_POINTER_MOTION |"
    "x11utils remove POINTER_MOTION_HINT")

oxo_patch_replace(_x11utils
"ChildWindow::~ChildWindow () noexcept {}"
"ChildWindow::~ChildWindow () noexcept
{
	if (auto connection = RunLoop::instance ().getXcbConnection ())
	{
		xcb_destroy_window (connection, id);
		xcb_flush (connection);
	}
}"
    "x11utils ChildWindow destructor")

oxo_patch_replace(_x11utils
"	uint32_t values[] = {static_cast<uint32_t> (rect.left), static_cast<uint32_t> (rect.top),
						 static_cast<uint32_t> (rect.getWidth ()),
						 static_cast<uint32_t> (rect.getHeight ())};"
"	const uint32_t w = static_cast<uint32_t> (std::max (1l, std::lround (rect.getWidth ())));
	const uint32_t h = static_cast<uint32_t> (std::max (1l, std::lround (rect.getHeight ())));
	uint32_t values[] = {static_cast<uint32_t> (std::lround (rect.left)),
						 static_cast<uint32_t> (std::lround (rect.top)), w, h};"
    "x11utils ChildWindow::setSize clamp")

set(_x11utils_out "${OXO_VSTGUI_PATCH_DIR}/x11utils.cpp")
file(WRITE "${_x11utils_out}" "${_x11utils}")
oxo_swap_vstgui_source("x11utils.cpp" "${_x11utils_out}")

# ---- 4. cairographicscontext.cpp ---------------------------------------------
file(READ "${OXO_VSTGUI_LINUX_DIR}/cairographicscontext.cpp" _cairoctx)

oxo_patch_replace(_cairoctx
"bool CairoGraphicsDeviceContext::drawArc (CRect rect, double startAngle1, double endAngle2,
										  PlatformGraphicsDrawStyle drawStyle) const
{
	impl->doInContext ([&] () {
		CPoint center = rect.getCenter ();
		cairo_translate (impl->context, center.x, center.y);
		cairo_scale (impl->context, 2.0 / rect.getWidth (), 2.0 / rect.getHeight ());
		cairo_arc (impl->context, 0, 0, 1, startAngle1, endAngle2);
		impl->draw (drawStyle);
	});
	return true;
}

//------------------------------------------------------------------------
bool CairoGraphicsDeviceContext::drawEllipse (CRect rect, PlatformGraphicsDrawStyle drawStyle) const
{
	impl->doInContext ([&] () {
		CPoint center = rect.getCenter ();
		cairo_translate (impl->context, center.x, center.y);
		cairo_scale (impl->context, 2.0 / rect.getWidth (), 2.0 / rect.getHeight ());
		cairo_arc (impl->context, 0, 0, 1, 0, 2 * M_PI);
		impl->draw (drawStyle);
	});
	return true;
}"
"bool CairoGraphicsDeviceContext::drawArc (CRect rect, double startAngle1, double endAngle2,
										  PlatformGraphicsDrawStyle drawStyle) const
{
	impl->doInContext ([&] () {
		const double rx = rect.getWidth () * 0.5;
		const double ry = rect.getHeight () * 0.5;
		if (rx <= 0. || ry <= 0.)
			return;
		CPoint center = rect.getCenter ();
		cairo_matrix_t matrix;
		cairo_get_matrix (impl->context, &matrix);
		cairo_translate (impl->context, center.x, center.y);
		cairo_scale (impl->context, rx, ry);
		cairo_arc (impl->context, 0, 0, 1, startAngle1 * (M_PI / 180.), endAngle2 * (M_PI / 180.));
		cairo_set_matrix (impl->context, &matrix);
		impl->draw (drawStyle);
	});
	return true;
}

//------------------------------------------------------------------------
bool CairoGraphicsDeviceContext::drawEllipse (CRect rect, PlatformGraphicsDrawStyle drawStyle) const
{
	impl->doInContext ([&] () {
		const double rx = rect.getWidth () * 0.5;
		const double ry = rect.getHeight () * 0.5;
		if (rx <= 0. || ry <= 0.)
			return;
		CPoint center = rect.getCenter ();
		cairo_matrix_t matrix;
		cairo_get_matrix (impl->context, &matrix);
		cairo_translate (impl->context, center.x, center.y);
		cairo_scale (impl->context, rx, ry);
		cairo_arc (impl->context, 0, 0, 1, 0, 2 * M_PI);
		cairo_set_matrix (impl->context, &matrix);
		impl->draw (drawStyle);
	});
	return true;
}"
    "cairographicscontext drawArc/drawEllipse scale & CTM restore")

set(_cairoctx_out "${OXO_VSTGUI_PATCH_DIR}/cairographicscontext.cpp")
file(WRITE "${_cairoctx_out}" "${_cairoctx}")
oxo_swap_vstgui_source("cairographicscontext.cpp" "${_cairoctx_out}")

target_include_directories(vstgui PRIVATE "${OXO_VSTGUI_LINUX_DIR}")
message(STATUS "[Oxo] patched Linux VSTGUI X11/Cairo backend (Cairo/XCB lifetime, drawEllipse/drawArc, resize, cursors, host key forwarding)")
