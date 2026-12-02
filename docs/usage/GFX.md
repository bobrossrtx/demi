# GFX — Virtual Display & 2D Graphics

DemiEngine ships a virtual display device and a small 2D graphics library so
Demi and DASM programs can render GUI applications. The design splits the
work by tier, following the stdlib architecture:

| Tier | What | Where |
|------|------|-------|
| **VM syscalls** (INT 0x80, 218–221) | Window lifecycle: open, present, poll, close | `GfxDevice` (engine) + `gfx.*` intrinsics (compiler) |
| **DASM library** | Drawing into a framebuffer in VM memory: pixels, shapes, text, fonts, blit/scroll, console, images | `stdlib/src/gfx/*.asm` (core, shapes, text, blit, con, image) → `libdemi_stdlib.so` |
| **Device port** (0x10) | Byte-stream control surface for DASM `.asm` programs | `GfxDevice::write/read` |

## Quick start (Demi)

```demi
#include Gfx = <stdlib.gfx>;
#include Console = <stdlib.io>;

pub fn main() -> i32 {
    // one allocation: 80-byte state block + 320x240x4 framebuffer
    let st = sys.alloc(80 + 320 * 240 * 4);
    let fb = st + 80;
    Gfx.state_init(st, fb, 320, 240);

    if gfx.open(320, 240) == -1 {
        Console.println("no display (headless or libX11 unavailable)");
        return 1;
    }

    Gfx.clear(st);
    Gfx.set_fg(st, Gfx.color(255, 255, 255));
    Gfx.font_str(st, 8, 8, "Hello, Demi!");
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

The 80-byte **state block** (v2) carries what the 4-argument stdlib ABI
cannot:

```
[0]  u32 magic 'GSB2'
[4]  u32 fb    framebuffer address
[8]  u32 w     width
[12] u32 h     height
[16] u32 fg    foreground 0xRRGGBB (draw color)
[20] u32 bg    background 0xRRGGBB (clear color)
[24] u32 clip_x, [28] clip_y, [32] clip_w, [36] clip_h
[40] u32 font_id   0 = built-in 8x8, 1-4 = GFNT registry slots
[44] u32 mouse_x   updated by gfx.poll(state)
[48] u32 mouse_y
[52] u32 buttons   bit 0 = left, 1 = right, 2 = middle
[56] u32 last_key  keysym of the last KeyPress
[60] u32 reserved (5 x u32, must stay zero)
[64] u32 cursor col / [68] cursor row (the console, see below)
[72] u32 cell w / [76] cell h (8x8)
```

`Gfx.state_init(state, fb, w, h)` fills it (white fg, black bg, clip =
the full surface); drawing routines take the state pointer and read
their parameters from it. All per-pixel drawing is clipped to the
clip rect.

## gfx.* intrinsics (VM mode only)

| Call | Syscall | Returns |
|------|---------|---------|
| `gfx.open(w, h)` | 218 | 1 on success, -1 on failure (no display, bad size, already open) |
| `gfx.present(fb)` | 219 | 0 blitted, -1 no window / size mismatch |
| `gfx.poll()` | 220 | 0 no event, 1 quit (window closed), `(keysym << 8) \| 2` key press |
| `gfx.close()` | 221 | 0, or -1 if no window was open |

These are compiler intrinsics (like `sys.*`) — no `#include` needed. The
dispatch depends on the target:

- **VM mode**: INT 0x80 vectors 218–221, serviced by the engine's virtual
  display (the table above).
- **Native builds** (`-o`): routed to the stdlib's `gfx_win_*` X11 bindings
  (`stdlib/src/gfx/win.asm`), which `dlopen` libX11 at runtime. Requires the
  program to `#include Gfx = <stdlib.gfx>;` — without it the native runtime
  keeps the -1/quit stubs (the same "no display" signal as VM mode without
  X). `gfx.present` takes `(fb, w, h)`; the VM handler reads only `fb`, the
  native binding needs the dimensions. A native `gfx.open` returns -1 when
  libX11 or the display is unavailable, so the same fallback pattern works
  in both modes.

Drawing routines run natively in both modes; only the window plumbing
differs.

The X11 connection is lazy: opening a display happens on the first
`gfx.open`. There is no background thread; X11 events are pumped inside
`present()` and `poll()`, all on the VM thread. The window close button
(WM_DELETE_WINDOW) marks the window closed and surfaces as a quit event.

## Drawing library (`stdlib.gfx`)

`#include Gfx = <stdlib.gfx>;` (module `gfx/draw.demh`, implemented in
`stdlib/src/gfx/draw.asm`):

| Function | Notes |
|----------|-------|
| `state_init(state, fb, w, h)` | fill the 80-byte state block |
| `set_fg(state, color)` / `set_bg(state, color)` | 0xRRGGBB |
| `get_fg(state)` / `get_bg(state)` | current colors |
| `color(r, g, b)` | pack three 8-bit channels |
| `px(state, x, y, color)` | one pixel; color < 0 = state fg; clipped pixels return -1 |
| `px_get(state, x, y)` | read a pixel (-1 out of bounds) |
| `clear(state)` | fill the fb with the state bg |
| `set_clip(state, x, y, w)` + `set_clip_h(state, h)` | clip rect (4-arg ABI split); `reset_clip` = full surface; `get_clip(state, out16)` |
| `hline(state, x, y, len)` / `vline(state, x, y, len)` | clipped lines |
| `rect_fill(state, x, y, len)` | filled rows via hline |
| `circle(state, cx, cy, r)` / `circle_fill(state, cx, cy, r)` | midpoint circle, clipped |
| `invert_region(state, x, y, len)` | XOR a row span |
| `blit(state, src_fb, src_w, src_h)` | copy a source fb to (0,0), clipped |
| `scroll(state, dx, dy)` | shift the fb contents (positive = right/down) |

### Text and fonts

| Function | Notes |
|----------|-------|
| `font_char(state, x, y, ch)` | one glyph; returns the advance (8 built-in, gw for GFNT) |
| `font_str(state, x, y, s)` | NUL-terminated string; returns the x after the last glyph |
| `text_width(state, s)` | pixel width of a string |
| `font_load(state, gfnt)` | register a GFNT blob → slot 1-4 (-1 invalid, -2 full) |
| `font_select(state, slot)` | 0 = built-in, 1-4 = GFNT slot |
| `font_free(state, slot)` / `font_clear_registry(state)` | release slots |
| `font_info(state, slot, out)` | gw, gh, first, count as 4 dwords |

Two font sources: the built-in public-domain 8x8 bitmap (ASCII 32..126,
zero bits transparent) and **GFNT** blobs — a 24-byte header (magic
`GFNT`, version 1, gw/gh u16 at +8/+10, first/count u16 at +12/+14,
flags u16 at +16, data_size u32 at +20) followed by `count * gh * bpr`
row bytes, 1 bit per pixel, MSB = leftmost column. (The built-in
8x8 font is LSB-first — its public-domain data ships that way — but
the two paths are internal to `font_char`; GFNT authors use MSB.) Monochrome (flags
bit 0 = 0) fonts advance `gw` per glyph; fonts with bit 0 set carry a
`count`-byte width table at +24. Load with `font_load`, select with
`font_select`; `font_char` dispatches on `state.font_id`.

### Console

`con_init(state)` turns the state block into a character grid (cell =
8x8, cursor at `[64]`/`[68]`). `con_putc(state, ch)` renders the
character at the cursor cell through the selected font and advances
the column; newline (10) moves to the next row, column 0.
`con_cell_clear(state)` fills the cursor cell with the background.
Wrapping and scrolling compose in the Demi layer from `con_putc` +
`scroll`.

### Images (TGA)

| Function | Notes |
|----------|-------|
| `info_tga(path, out)` | w (out+0), h (out+4), bpp/8 (out+8); 0 ok, -1 file error, -2 unsupported |
| `load_tga(state, path, filebuf, out)` | decode into the fb at (0,0), cropped; filebuf holds the whole file (allocate `18 + w*h*bpp` from info_tga, 1 MiB cap) |
| `save_tga(state, path)` | write an uncompressed 24-bit top-down TGA; the fb is not modified |

Supported: uncompressed (type 2) and RLE (type 10) true-color, 24/32
bit, top-down origin, no color map, no image ID. The fb stores
`0xRRGGBB` dwords whose little-endian bytes are B, G, R — the same
order TGA wants, so load/save need no channel shuffling.

Rectangles and larger compositions build from `hline` in the Demi
layer, mirroring the stdlib philosophy: DASM ships primitives, the
header composes.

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
- Mouse: `gfx.poll(state)` fills the state's mouse fields and poll
  returns 3 (move), 4 (button down), 5 (button up); keysym presses
  return `(keysym << 8) | 2`.
- TGA RLE (type 10) images decode; writing is always uncompressed.
- The blit is a full-window `XPutImage` per present — fine for GUI-sized
  updates; a shared-memory pixmap would be the next optimization.
