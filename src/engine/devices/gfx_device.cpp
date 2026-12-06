#include "gfx_device.hpp"
#include "../../debug/debug_handler.hpp"

// Lenient X error handler: protocol errors (BadMatch/BadDrawable races with
// the WM resizing the window mid-blit) must not exit the process via Xlib's
// default handler. The error flag (g_x11_error) already reports failures to
// the caller.
static int gfx_lenient_xerror_handler(Display*, XErrorEvent*) {
    return 0;
}

#include <cstring>

namespace vhw {

using Logging::DebugCategory;
using Logging::DebugHandler;
using Logging::DebugLevel;

#ifdef DEMI_HAVE_X11

GfxDevice::~GfxDevice() {
    teardown_window();
    if (display_ != nullptr) {
        XCloseDisplay(display_);
        display_ = nullptr;
    }
}

static int g_x11_error = 0;
static int x11_error_handler(Display*, XErrorEvent*) {
    g_x11_error = 1;
    return 0;
}

bool GfxDevice::ensure_display() {
    if (display_ != nullptr) return true;
    display_ = XOpenDisplay(nullptr);
    if (display_ == nullptr) {
        DebugHandler::instance().report(DebugCategory::IO_DEVICE,
            "GfxDevice: XOpenDisplay failed — no display available", DebugLevel::IMPORTANT);
        return false;
    }
    owns_display_ = true;
    XSetErrorHandler(x11_error_handler);
    return true;
}

void GfxDevice::teardown_window() {
    if (display_ == nullptr) return;
    if (image_ != nullptr) {
        XDestroyImage(image_);
        image_ = nullptr;
    }
    if (gc_ != nullptr) {
        XFreeGC(display_, gc_);
        gc_ = nullptr;
    }
    if (window_ != 0) {
        XDestroyWindow(display_, window_);
        window_ = 0;
    }
    XFlush(display_);
}

uint64_t GfxDevice::open(uint32_t width, uint32_t height) {
    if (window_open_) {
        DebugHandler::instance().report(DebugCategory::IO_DEVICE,
            "GfxDevice::open: window already open", DebugLevel::IMPORTANT);
        return 0;
    }
    if (width == 0 || height == 0 || width > 4096 || height > 4096) {
        DebugHandler::instance().report(DebugCategory::IO_DEVICE, fmt::format(
            "GfxDevice::open: rejected size {}x{}", width, height), DebugLevel::IMPORTANT);
        return 0;
    }
    if (!ensure_display()) return 0;

    const int screen = DefaultScreen(display_);
    // Background = BlackPixel: a fresh window matches the demo's cleared
    // framebuffer (bg black). WhitePixel made an unpainted window glare
    // white whenever the first present landed before the window was mapped.
    window_ = XCreateSimpleWindow(display_, RootWindow(display_, screen),
        0, 0, width, height, 1,
        BlackPixel(display_, screen), BlackPixel(display_, screen));
    if (window_ == 0) return 0;

    // Backing store for ZPixmap blits; one memcpy away from the VM fb.
    const size_t fb_bytes = static_cast<size_t>(width) * height * 4;
    auto* data = new uint8_t[fb_bytes];
    std::memset(data, 0, fb_bytes);
    image_ = XCreateImage(display_, DefaultVisual(display_, screen),
        DefaultDepth(display_, screen), ZPixmap, 0,
        reinterpret_cast<char*>(data), width, height, 32, 0);
    if (image_ == nullptr) {
        delete[] data;
        teardown_window();
        return 0;
    }

    gc_ = XCreateGC(display_, window_, 0, nullptr);
    // Lenient error handler: protocol errors (BadMatch/BadDrawable races
    // with the WM resizing the window mid-blit) must not exit the process
    // via Xlib's default handler. Failures surface through g_x11_error.
    XSetErrorHandler(gfx_lenient_xerror_handler);
    wm_delete_ = XInternAtom(display_, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(display_, window_, &wm_delete_, 1);

    XSelectInput(display_, window_, ExposureMask | StructureNotifyMask |
        KeyPressMask | KeyReleaseMask | ButtonPressMask |
        ButtonReleaseMask | PointerMotionMask);
    XStoreName(display_, window_, "Demi");
    XMapWindow(display_, window_);
    XFlush(display_);

    width_ = width;
    height_ = height;
    win_w_ = width;
    win_h_ = height;
    window_open_ = true;
    local_fb_.assign(fb_bytes, 0);

    DebugHandler::instance().report(DebugCategory::IO_DEVICE, fmt::format(
        "GfxDevice: opened {}x{} window", width, height), DebugLevel::INFO);
    return 1;
}

int GfxDevice::set_resizable(bool lock) {
    if (!window_open_) return -1;
    XSizeHints hints;
    std::memset(&hints, 0, sizeof(hints));
    if (lock) {
        hints.flags = PMinSize | PMaxSize;
        hints.min_width = width_;
        hints.min_height = height_;
        hints.max_width = width_;
        hints.max_height = height_;
    }
    // flags = 0 (unlock) → no size constraints
    XSetWMNormalHints(display_, window_, &hints);
    XFlush(display_);
    return 0;
}

int GfxDevice::present(const std::vector<uint8_t>& fb_data) {
    if (!window_open_ || image_ == nullptr) return -1;
    const size_t fb_bytes = static_cast<size_t>(width_) * height_ * 4;
    if (fb_data.size() != fb_bytes) {
        DebugHandler::instance().report(DebugCategory::IO_DEVICE, fmt::format(
            "GfxDevice::present: fb size {} != expected {}", fb_data.size(), fb_bytes),
            DebugLevel::IMPORTANT);
        return -1;
    }

    std::memcpy(image_->data, fb_data.data(), fb_bytes);
    // Pump expose/close events so the window stays alive; on expose the
    // server gets the full blit again. Shm pixmaps would be faster — a
    // later optimization; XPutImage of a few MB is fine for a VM.
    XEvent ev;
    while (XPending(display_) > 0) {
        XNextEvent(display_, &ev);
        if (ev.type == ClientMessage) {
        }
        if (ev.type == ClientMessage &&
            static_cast<Atom>(ev.xclient.data.l[0]) == wm_delete_) {
            teardown_window();            window_open_ = false;
            return -1;
        }
        if (ev.type == ConfigureNotify && window_open_) {
            // the WM resized the window: track the live size (the fb stays
            // at its own size; the present letterboxes at the top-left)
            win_w_ = static_cast<uint32_t>(ev.xconfigure.width);
            win_h_ = static_cast<uint32_t>(ev.xconfigure.height);
        }
        if (ev.type == Expose && window_open_) {
            XPutImage(display_, window_, gc_, image_, 0, 0, 0, 0,
                static_cast<int>(width_), static_cast<int>(height_));
        }
    }
    g_x11_error = 0;
    if (win_w_ != width_ || win_h_ != height_) {
        // the WM resized the window: the fb blits at the top-left and the
        // exposed area is cleared (deterministic black, no stale garbage)
        XClearWindow(display_, window_);
    }
    XPutImage(display_, window_, gc_, image_, 0, 0, 0, 0,
        static_cast<int>(width_), static_cast<int>(height_));
    XSync(display_, False);
    if (g_x11_error != 0) {
        DebugHandler::instance().report(DebugCategory::IO_DEVICE,
            "GfxDevice: XPutImage failed (X error)", DebugLevel::IMPORTANT);
        return -1;
    }
    return 0;
}

uint32_t GfxDevice::poll_mouse(int32_t& mouse_x, int32_t& mouse_y,
                               uint32_t& buttons, uint32_t& last_key) {
    uint32_t event = EVENT_NONE;
    XEvent ev;
    while (XPending(display_) > 0) {
        XNextEvent(display_, &ev);
        switch (ev.type) {
        case ClientMessage:
            if (static_cast<Atom>(ev.xclient.data.l[0]) == wm_delete_) {
                teardown_window();
                window_open_ = false;
                event = EVENT_QUIT;
            }
            break;
        case DestroyNotify:
            teardown_window();
            window_open_ = false;
            event = EVENT_QUIT;
            break;
        case KeyPress: {
            char keys[8] = {0};
            KeySym sym = 0;
            XLookupString(&ev.xkey, keys, sizeof(keys), &sym, nullptr);
            last_key_ = static_cast<uint32_t>(sym);
            event = EVENT_KEY;
            break;
        }
        case KeyRelease:
            event = EVENT_NONE;
            break;
        case ButtonPress:
            if (ev.xbutton.button <= 3) {
                buttons_ |= 1u << (ev.xbutton.button - 1);
            }
            mouse_x_ = ev.xbutton.x;
            mouse_y_ = ev.xbutton.y;
            event = EVENT_MDOWN;
            break;
        case ButtonRelease:
            if (ev.xbutton.button <= 3) {
                buttons_ &= ~(1u << (ev.xbutton.button - 1));
            }
            mouse_x_ = ev.xbutton.x;
            mouse_y_ = ev.xbutton.y;
            event = EVENT_MUP;
            break;
        case MotionNotify:
            mouse_x_ = ev.xmotion.x;
            mouse_y_ = ev.xmotion.y;
            if (event != EVENT_MDOWN && event != EVENT_MUP) {
                event = EVENT_MMOVE;
            }
            break;
        case ConfigureNotify:
            if (window_open_) {
                win_w_ = static_cast<uint32_t>(ev.xconfigure.width);
                win_h_ = static_cast<uint32_t>(ev.xconfigure.height);
            }
            break;
        case Expose:
            if (window_open_ && image_ != nullptr) {
                XPutImage(display_, window_, gc_, image_, 0, 0, 0, 0,
                    static_cast<int>(width_), static_cast<int>(height_));
                XFlush(display_);
            }
            break;
        default:
            break;
        }
        if (event == EVENT_QUIT) break;
    }
    mouse_x = mouse_x_;
    mouse_y = mouse_y_;
    buttons = buttons_;
    last_key = last_key_;
    return event;
}

uint32_t GfxDevice::poll_event() {
    if (!window_open_ || display_ == nullptr) return EVENT_QUIT;
    XEvent ev;
    while (XPending(display_) > 0) {
        XNextEvent(display_, &ev);
        switch (ev.type) {
        case ClientMessage:
            if (static_cast<Atom>(ev.xclient.data.l[0]) == wm_delete_) {
                teardown_window();
                window_open_ = false;
                return EVENT_QUIT;
            }
            break;
        case DestroyNotify:
            teardown_window();
            window_open_ = false;
            return EVENT_QUIT;
        case KeyPress: {
            char keys[8] = {0};
            KeySym sym = 0;
            // LookupString resolves one keysym per event — the VM event
            // byte only needs the low byte, so this is sufficient.
            XLookupString(&ev.xkey, keys, sizeof(keys), &sym, nullptr);
            return EVENT_KEY | (static_cast<uint32_t>(sym & 0xFF) << 8);
        }
        case ConfigureNotify:
            if (window_open_) {
                win_w_ = static_cast<uint32_t>(ev.xconfigure.width);
                win_h_ = static_cast<uint32_t>(ev.xconfigure.height);
            }
            break;
        default:
            if (ev.type == Expose && window_open_ && image_ != nullptr) {
                // The window was (re)exposed — blit the last frame again.
                // Without this, a present() that ran before XMapWindow
                // completed is lost and the window stays its white
                // background forever (the demo presents only once).
                XPutImage(display_, window_, gc_, image_, 0, 0, 0, 0,
                    static_cast<int>(width_), static_cast<int>(height_));
                XFlush(display_);
            }
            break;
        }
    }
    return EVENT_NONE;
}

int GfxDevice::close() {
    if (!window_open_) return -1;
    teardown_window();
    window_open_ = false;
    width_ = 0;
    height_ = 0;
    local_fb_.clear();
    return 0;
}

uint8_t GfxDevice::read() {
    if (!window_open_) return 0x00;
    return poll_event() != EVENT_NONE ? 0x02 : 0x01;
}

void GfxDevice::reset() {
    teardown_window();
    window_open_ = false;
    width_ = 0;
    height_ = 0;
    proto_ = Proto::IDLE;
    fg_ = 0xFFFFFF;
    bg_ = 0x000000;
    local_fb_.clear();
}

void GfxDevice::write(uint8_t value) {
    switch (proto_) {
    case Proto::IDLE:
        switch (value) {
        case 0x01: proto_ = Proto::OPEN_W; break;
        case 0x02:
            if (window_open_) present(local_fb_);
            break;
        case 0x03: poll_event(); break;
        case 0x04: close(); break;
        case 0x05: proto_ = Proto::FG; break;
        case 0x06: proto_ = Proto::BG; break;
        case 0x07:
            if (window_open_) {
                const uint8_t b = static_cast<uint8_t>(bg_ & 0xFF);
                const uint8_t g = static_cast<uint8_t>((bg_ >> 8) & 0xFF);
                const uint8_t r = static_cast<uint8_t>((bg_ >> 16) & 0xFF);
                const uint8_t x = static_cast<uint8_t>((bg_ >> 24) & 0xFF);
                std::vector<uint8_t> px{b, g, r, x};
                const size_t n = local_fb_.size();
                for (size_t i = 0; i < n; i += 4) {
                    std::memcpy(&local_fb_[i], px.data(), 4);
                }
            }
            break;
        case 0x08: proto_ = Proto::PX_XLO; break;
        default: break;
        }
        break;
    case Proto::OPEN_W:
        proto_acc_[proto_w_++ & 3] = value;
        if ((proto_w_ & 3) == 0) {
            std::memcpy(&proto_h_, proto_acc_, 4);
            proto_ = Proto::OPEN_H;
        }
        break;
    case Proto::OPEN_H:
        proto_acc_[proto_w_++ & 3] = value;
        if ((proto_w_ & 3) == 0) {
            uint32_t h = 0;
            std::memcpy(&h, proto_acc_, 4);
            const uint32_t w = proto_h_;
            proto_w_ = 0;
            open(w, h);
            proto_ = Proto::IDLE;
        }
        break;
    case Proto::FG:
    case Proto::BG: {
        const bool is_fg = proto_ == Proto::FG;
        proto_acc_[proto_w_++ & 3] = value;
        if ((proto_w_ & 3) == 0) {
            uint32_t rgb = 0;
            std::memcpy(&rgb, proto_acc_, 4);
            if (is_fg) fg_ = rgb; else bg_ = rgb;
            proto_w_ = 0;
            proto_ = Proto::IDLE;
        }
        break;
    }
    case Proto::PX_XLO: proto_px_x_ = value; proto_ = Proto::PX_XHI; break;
    case Proto::PX_XHI: proto_px_x_ |= static_cast<uint32_t>(value) << 8; proto_ = Proto::PX_YLO; break;
    case Proto::PX_YLO: proto_px_y_ = value; proto_ = Proto::PX_YHI; break;
    case Proto::PX_YHI:
        proto_px_y_ |= static_cast<uint32_t>(value) << 8;
        if (window_open_ && proto_px_x_ < width_ && proto_px_y_ < height_) {
            const size_t off = (static_cast<size_t>(proto_px_y_) * width_ + proto_px_x_) * 4;
            const uint8_t px[4] = {
                static_cast<uint8_t>(fg_ & 0xFF),
                static_cast<uint8_t>((fg_ >> 8) & 0xFF),
                static_cast<uint8_t>((fg_ >> 16) & 0xFF),
                static_cast<uint8_t>((fg_ >> 24) & 0xFF)};
            if (off + 4 <= local_fb_.size()) std::memcpy(&local_fb_[off], px, 4);
        }
        proto_ = Proto::IDLE;
        break;
    }
}

#else  // !DEMI_HAVE_X11 — headless stub, everything fails with -1/0

GfxDevice::~GfxDevice() = default;

static int g_x11_error = 0;
static int x11_error_handler(Display*, XErrorEvent*) {
    g_x11_error = 1;
    return 0;
}

bool GfxDevice::ensure_display() { return false; }
void GfxDevice::teardown_window() {}

uint64_t GfxDevice::open(uint32_t width, uint32_t height) {
    (void)width; (void)height;
    DebugHandler::instance().report(DebugCategory::IO_DEVICE,
        "GfxDevice: built without X11 (DEMI_NO_X11) — gfx unavailable", DebugLevel::IMPORTANT);
    return 0;
}

int GfxDevice::present(const std::vector<uint8_t>& fb_data) {
    (void)fb_data;
    return -1;
}


uint32_t GfxDevice::poll_mouse(int32_t& mouse_x, int32_t& mouse_y,
                               uint32_t& buttons, uint32_t& last_key) {
    uint32_t event = EVENT_NONE;
    XEvent ev;
    while (XPending(display_) > 0) {
        XNextEvent(display_, &ev);
        switch (ev.type) {
        case ClientMessage:
            if (static_cast<Atom>(ev.xclient.data.l[0]) == wm_delete_) {
                teardown_window();
                window_open_ = false;
                event = EVENT_QUIT;
            }
            break;
        case DestroyNotify:
            teardown_window();
            window_open_ = false;
            event = EVENT_QUIT;
            break;
        case KeyPress: {
            char keys[8] = {0};
            KeySym sym = 0;
            XLookupString(&ev.xkey, keys, sizeof(keys), &sym, nullptr);
            last_key_ = static_cast<uint32_t>(sym);
            event = EVENT_KEY;
            break;
        }
        case KeyRelease:
            event = EVENT_NONE;  // key release: state only
            break;
        case ButtonPress:
            if (ev.xbutton.button <= 3) {
                buttons_ |= 1u << (ev.xbutton.button - 1);
            }
            mouse_x_ = ev.xbutton.x;
            mouse_y_ = ev.xbutton.y;
            event = EVENT_MDOWN;
            break;
        case ButtonRelease:
            if (ev.xbutton.button <= 3) {
                buttons_ &= ~(1u << (ev.xbutton.button - 1));
            }
            mouse_x_ = ev.xbutton.x;
            mouse_y_ = ev.xbutton.y;
            event = EVENT_MUP;
            break;
        case MotionNotify:
            mouse_x_ = ev.xmotion.x;
            mouse_y_ = ev.xmotion.y;
            if (event != EVENT_MDOWN && event != EVENT_MUP) {
                event = EVENT_MMOVE;
            }
            break;
        case ConfigureNotify:
            if (window_open_) {
                win_w_ = static_cast<uint32_t>(ev.xconfigure.width);
                win_h_ = static_cast<uint32_t>(ev.xconfigure.height);
            }
            break;
        case Expose:
            if (window_open_ && image_ != nullptr) {
                XPutImage(display_, window_, gc_, image_, 0, 0, 0, 0,
                    static_cast<int>(width_), static_cast<int>(height_));
                XFlush(display_);
            }
            break;
        default:
            break;
        }
        if (event == EVENT_QUIT) break;
    }
    mouse_x = mouse_x_;
    mouse_y = mouse_y_;
    buttons = buttons_;
    last_key = last_key_;
    return event;
}


uint32_t GfxDevice::poll_event() { return EVENT_QUIT; }

int GfxDevice::close() { return -1; }

uint8_t GfxDevice::read() { return 0x00; }

void GfxDevice::reset() {
    fg_ = 0xFFFFFF;
    bg_ = 0x000000;
}

void GfxDevice::write(uint8_t value) { (void)value; }

#endif

} // namespace vhw
