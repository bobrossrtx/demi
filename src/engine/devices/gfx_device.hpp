#pragma once

#include "../device.hpp"

#include <cstdint>
#include <string>
#include <vector>

// X11 is the only backend; builds without it degrade to a headless stub so
// the engine still links and gfx calls fail gracefully with -1.
#if defined(__linux__) && !defined(DEMI_NO_X11)
#define DEMI_HAVE_X11 1
#include <X11/Xlib.h>
#include <X11/Xutil.h>
// Xlib.h defines __has_feature(x) 0 and macros like Bool/Status/None that
// poison every later include in the TU (it silently flips the threaded-code
// dispatcher off, among others). Pop them on scope exit; this header must be
// included LAST or after anything that pins those macros itself.
#pragma push_macro("__has_feature")
#pragma GCC diagnostic ignored "-Wbuiltin-macro-redefined"
#undef __has_feature
#endif

namespace vhw {

/**
 * Virtual framebuffer display device.
 *
 * The device owns one 32-bit framebuffer of w*h pixels plus an X11 window
 * that mirrors it on present(). Pixels are 0xRRGGBB; in memory each pixel
 * is a little-endian u32, so the byte layout is B,G,R,X — exactly what
 * XPutImage with ZPixmap/LSBFirst expects on x86, making present() a
 * single memcpy into the XImage buffer.
 *
 * Port protocol (DEFAULT_PORT 0x10, byte at a time):
 *   0x10 write control byte:
 *     0x01 = open window  — next 4 writes: w, then 4 writes: h
 *     0x02 = present      — copy VM fb into the X11 window
 *     0x03 = poll event   — read() returns event byte (0 = none)
 *     0x04 = close window
 *     0x05 = set fg color — next 4 writes: R, G, B, unused
 *     0x06 = set bg color — next 4 writes: R, G, B, unused
 *     0x07 = clear fb to bg color
 *     0x08 = put pixel    — next 4 writes: x_lo, x_hi, y_lo, y_hi
 *   0x10 read: device status
 *     0x00 idle / ok, 0x01 window open, 0x02 event pending
 *
 * No background thread: X11 events are pumped inside present() and poll(),
 * so everything runs on the VM thread. A DestroyNotify (window close
 * button) marks the window closed and surfaces as a poll() quit event.
 */
class GfxDevice : public VirtualDevice {
public:
    static constexpr uint8_t DEFAULT_PORT = 0x10;

    /// Event byte returned by poll (port protocol read and gfx.poll).
    enum Event : uint8_t {
        EVENT_NONE  = 0,
        EVENT_QUIT  = 1,
        EVENT_KEY   = 2,
        EVENT_MMOVE = 3,
        EVENT_MDOWN = 4,
        EVENT_MUP   = 5,
    };

    GfxDevice() = default;
    ~GfxDevice() override;

    // --- Device interface ---------------------------------------------------

    /// Status byte: 0x01 when a window is open, else 0x00.
    uint8_t read() override;
    /// One step of the byte-stream port protocol above.
    void write(uint8_t value) override;
    std::string getName() const override { return "Gfx Display"; }
    void reset() override;

    // --- Direct API (used by the gfx.* syscalls) ----------------------------

    /**
     * Allocate and open a w*h framebuffer window.
     * @param width Window width in pixels (1..4096)
     * @param height Window height in pixels (1..4096)
     * @return Framebuffer byte address for direct VM-memory writes, or 0 on
     *         failure (bad size, X11 unavailable, window already open)
     */
    uint64_t open(uint32_t width, uint32_t height);

    /**
     * Blit the caller's framebuffer into the window and flush.
     * @param fb_data w*h little-endian u32 0xRRGGBB pixels
     * @return 0 on success, -1 when no window is open or the size mismatches
     */
    int present(const std::vector<uint8_t>& fb_data);

    /// Pin the window at its current size (lock = true) or allow resizing
    /// (lock = false), via XSizeHints min/max. Returns 0, or -1 when no
    /// window is open.
    int set_resizable(bool lock);

    /**
     * Pump the X11 event queue and return one event.
     * @return EVENT_NONE, EVENT_QUIT (window close), or EVENT_KEY | (keysym << 8)
     */
    uint32_t poll_event();

    /// Close the window and free the framebuffer. Returns 0, or -1 if closed.
    int close();

    bool is_open() const { return window_open_; }
    uint32_t width() const { return width_; }
    uint32_t height() const { return height_; }

    /// The live WM window size (tracks ConfigureNotify; equals the fb size
    /// until the WM resizes the window).
    uint32_t window_width() const { return win_w_; }
    uint32_t window_height() const { return win_h_; }

    /// Polls pending events and updates the mouse state fields.
    /// Returns the event type (Event enum). mouse_x/y/buttons reflect the
    /// latest position/buttons after any motion/button events are drained;
    /// last_key holds the keysym of the most recent KeyPress.
    uint32_t poll_mouse(int32_t& mouse_x, int32_t& mouse_y,
                        uint32_t& buttons, uint32_t& last_key);

    /// Latest mouse position/buttons (readable without an event).
    int32_t mouse_x() const { return mouse_x_; }
    int32_t mouse_y() const { return mouse_y_; }
    uint32_t buttons() const { return buttons_; }
    uint32_t last_key() const { return last_key_; }

private:
    int32_t mouse_x_ = 0;
    int32_t mouse_y_ = 0;
    uint32_t buttons_ = 0;
    uint32_t last_key_ = 0;
    /**
     * Lazily connect to the X11 display. Safe to call repeatedly.
     * @return true when a display connection is available
     */
    bool ensure_display();
    void teardown_window();

    uint32_t width_ = 0;
    uint32_t height_ = 0;
    uint32_t win_w_ = 0;   // the live WM window size (tracks ConfigureNotify)
    uint32_t win_h_ = 0;
    bool window_open_ = false;

    // Byte-stream port protocol state (write side)
    enum class Proto : uint8_t {
        IDLE, OPEN_W, OPEN_H, FG, BG, PX_XLO, PX_XHI, PX_YLO, PX_YHI
    };
    Proto proto_ = Proto::IDLE;
    uint32_t proto_w_ = 0, proto_h_ = 0;
    uint32_t fg_ = 0xFFFFFF, bg_ = 0x000000;
    uint8_t proto_acc_[4] = {0, 0, 0, 0};
    uint32_t proto_px_x_ = 0, proto_px_y_ = 0;

    std::vector<uint8_t> local_fb_;  // device-side copy for the port protocol

#ifdef DEMI_HAVE_X11
    Display* display_ = nullptr;
    Window window_ = 0;
    XImage* image_ = nullptr;
    GC gc_ = nullptr;
    Atom wm_delete_ = 0;
    bool owns_display_ = false;
#endif

// Restore macros clobbered by Xlib.h (see the include note above).
#ifdef DEMI_HAVE_X11
#pragma pop_macro("__has_feature")
#pragma GCC diagnostic pop
#endif
};

} // namespace vhw
