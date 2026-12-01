# GFX — Virtual Display & 2D Graphics

DemiEngine ships a virtual display device and a small 2D graphics library so
Demi and DASM programs can render GUI applications. The design splits the
work by tier, following the stdlib architecture:

| Tier | What | Where |
|------|------|-------|
| **VM syscalls** (INT 0x80, 218–221) | Window lifecycle: open, present, poll, close | `GfxDevice` (engine) + `gfx.*` intrinsics (compiler) |
| **DASM library** | Drawing into a framebuffer in VM memory: pixels, lines, clear, 8x8 font | `stdlib/src/gfx/draw.asm` → `libdemi_stdlib.so` |
| **Device port** (0x10) | Byte-stream control surface for DASM `.asm` programs | `GfxDevice::write/read` |

## Quick start (Demi)

```demi
#include Gfx = <stdlib.gfx>;
#include Console = <stdlib.io>;

pub fn main() -> i32 {
    // one allocation: 20-byte state block + 320x240x4 framebuffer
    let fb = sys.alloc(20 + 320 * 240 * 4);
    Gfx.state_init(fb, fb + 20, 320, 240);

    if gfx.open(320, 240) == -1 {
        Console.println("no display (headless or native build)");
        return 1;
    }

    Gfx.clear(fb);
    Gfx.set_fg(fb, Gfx.color(255, 255, 255));
    Gfx.font_str(fb, 8, 8, "Hello, Demi!");
    gfx.present(fb);

    while gfx.poll() == 0 {
    }                      // block until the window is closed
    gfx.close();
    return 0;
}
```

Run it:

```bash
./bin/demi-engine-debug -A examples/demi/gfx_demo.dem          # needs X11
xvfb-run -a ./bin/demi-engine-debug -A examples/demi/gfx_demo.dem   # headless
```

## The framebuffer model

A framebuffer is a plain byte range in VM memory: `w * h` little-endian u32
pixels, `0xRRGGBB` (byte order in memory: B, G, R, X — the X11 ZPixmap
LSBFirst layout on x86, so `present()` is one `memcpy`). Programs allocate it
with `sys.alloc(w * h * 4)`; the engine never touches it except to blit.

The optional 20-byte **state block** carries what the 4-argument stdlib ABI
cannot:

```
[0]  u32 fb    framebuffer address
[4]  u32 w     width
[8]  u32 h     height
[12] u32 fg    foreground 0xRRGGBB (draw color)
[16] u32 bg    background 0xRRGGBB (clear color)
```

`Gfx.state_init(state, fb, w, h)` fills it (white fg, black bg); drawing
routines take the state pointer and read their parameters from it.

## gfx.* intrinsics (VM mode only)

| Call | Syscall | Returns |
|------|---------|---------|
| `gfx.open(w, h)` | 218 | 1 on success, -1 on failure (no display, bad size, already open) |
| `gfx.present(fb)` | 219 | 0 blitted, -1 no window / size mismatch |
| `gfx.poll()` | 220 | 0 no event, 1 quit (window closed), `(keysym << 8) \| 2` key press |
| `gfx.close()` | 221 | 0, or -1 if no window was open |

These are compiler intrinsics (like `sys.*`) — no `#include` needed. They are
**VM-mode only**: native builds (`-o`) emit a stub that returns -1/quit, so
`gfx.open` failing is the documented signal to fall back (the demo does
exactly that). Drawing routines still run natively — only the window is
engine-side.

The X11 connection is lazy: opening a display happens on the first
`gfx.open`. There is no background thread; X11 events are pumped inside
`present()` and `poll()`, all on the VM thread. The window close button
(WM_DELETE_WINDOW) marks the window closed and surfaces as a quit event.

## Drawing library (`stdlib.gfx`)

`#include Gfx = <stdlib.gfx>;` (module `gfx/draw.demh`, implemented in
`stdlib/src/gfx/draw.asm`):

| Function | Notes |
|----------|-------|
| `state_init(state, fb, w, h)` | fill the 20-byte state block |
| `set_fg(state, color)` / `set_bg(state, color)` | 0xRRGGBB |
| `get_fg(state)` | current foreground |
| `color(r, g, b)` | pack three 8-bit channels |
| `px(state, x, y, color)` | one pixel; color < 0 = state fg; clipped pixels return -1 |
| `clear(state)` | fill the fb with the state bg |
| `hline(state, x, y, len)` | clipped to the row; -1 when nothing visible |
| `vline(state, x, y, len)` | clipped to the column |
| `font_char(state, x, y, ch)` | one 8x8 glyph, zero bits transparent, ASCII 32..126 |
| `font_str(state, x, y, s)` | NUL-terminated string at 8px advance; returns the x after the last glyph |

The font is the public-domain 8x8 bitmap font (Marcel Sondaar / IBM VGA
derivation via dhepper/font8x8), embedded in the library.

Rectangles compose from `hline` in the Demi layer (`while y < h { hline(...) }`),
mirroring the stdlib philosophy: DASM ships primitives, the header composes.

## DASM assembly access

Assembly programs use the same pieces at a lower level:

- **Syscalls**: `RAX = 218..221`, args in `RBX` (arg1), `RCX` (arg2), `RDX`
  (arg3), then `INT 0x80` — see `tests/gfx.test.asm`.
- **Port 0x10 byte protocol**: write control bytes 0x01 open (then 4 bytes w,
  4 bytes h), 0x02 present, 0x03 poll, 0x04 close, 0x05/0x06 set fg/bg (then
  R, G, B, X bytes), 0x07 clear, 0x08 put pixel (then x_lo, x_hi, y_lo,
  y_hi). Read returns the device status byte.
- **Drawing**: `CALL gfx_hline` etc. directly in a `.asm` program linked
  against the stdlib blob, or through the `#include` path from Demi.

## Limitations

- One window per engine instance (open twice → -1).
- Native builds cannot open windows (the device lives in the engine).
- No pointer/mouse events yet; keyboard events surface as raw keysyms.
- The blit is a full-window `XPutImage` per present — fine for GUI-sized
  updates; a shared-memory pixmap would be the next optimization.
