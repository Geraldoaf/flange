# API Contract — `libflange`

The public API is pure C17 (`-std=c17 -Wall -Wextra -Wpedantic`) with `extern "C"` guards on all headers in `include/`, designed for direct consumption from C and C++ as well as Go (optional CGO or `purego` bindings), Rust (`bindgen`), and Zig.

## Versioning, ABI & Logging

- Core version macros: `FLANGE_VERSION_MAJOR`, `FLANGE_VERSION_MINOR` in [`include/flange.h`](../include/flange.h).
- Core ABI version: `FLANGE_ABI_VERSION` queried at runtime via `uint32_t flange_abi_version(void);`.
- Module ABI version: `FLANGE_MODULE_ABI_VERSION` (currently `1`) in [`include/flange_module.h`](../include/flange_module.h).
- Log callback: `flange_set_log_callback(FlangeLogFn fn, void *userdata)` replaces default `stderr` output with structured `FlangeLogLevel` messages.
- Go bindings enforce struct sizes at package `init()` via `flange.CheckABI()` (both `bindings/go` and `bindings/go/purego`).

## Error Codes (`FlangeResult`)

| Value | Meaning |
| :--- | :--- |
| `FLANGE_OK` (0) | Success |
| `FLANGE_ERR_INVALID_ARG` (-1) | Null pointer, bad size/offset, ABI mismatch, or missing entry symbol |
| `FLANGE_ERR_OUT_OF_MEMORY` (-2) | Allocation failure |
| `FLANGE_ERR_PLATFORM_INIT` (-3) | SDL3 window, audio, loader, or optional backend initialization failure |
| `FLANGE_ERR_VULKAN_INIT` (-4) | Vulkan device, swapchain, pipeline, or shader failure |

## Core POD Structs (16-Byte Aligned)

| Struct | Size | Layout Summary |
| :--- | ---: | :--- |
| `FlangeRect` | 16 B | `float x, y, w, h` |
| `FlangeColor` | 16 B | `float r, g, b, a` (sRGB `[0..1]`, straight alpha on input) |
| `FlangeGlyph` | 48 B | `FlangeRect bounds`, `FlangeRect uv`, `FlangeColor color` |
| `FlangeQuad` | 96 B | `bounds`, `corner_radii[4]`, `border_widths[4]`, `bg_color`, `border_color`, `clip_id`, `flags`, `_pad[2]` |
| `FlangeHandle` | 8 B | `uint32_t index`, `uint32_t generation` |

### `FlangeQuad` Flags (`flags` bitmask)

| Flag | Bit | Description |
| :--- | :--- | :--- |
| `FLANGE_QUAD_FLAG_SHADOW` | `1u << 0` | Analytical `erf` box-shadow |
| `FLANGE_QUAD_FLAG_GRADIENT` | `1u << 1` | Linear gradient between `bg_color` and `border_color` |
| `FLANGE_QUAD_FLAG_UNDERCURL` | `1u << 2` | Sinusoidal wave underline (editor/terminal diagnostics) |
| `FLANGE_QUAD_FLAG_ARC` | `1u << 3` | SDF ring/arc (spinners and progress indicators) |

## Text Geometry (v2)

```c
uint32_t flange_text_hit_test(FlangeContext *ctx, FlangeHandle font,
                              const char *utf8, float target_x);

float flange_text_cursor_x(FlangeContext *ctx, FlangeHandle font,
                           const char *utf8, uint32_t byte_offset);
```

- Uses HarfBuzz shaping and `infos[i].cluster` to respect multi-byte UTF-8, kerning, and ligatures.
- Clamps `target_x <= 0` to `0` and `target_x >= total_w` to `strlen(utf8)`.
- Text atlas uses **4-bin horizontal subpixel positioning** (`0.00`, `0.25`, `0.50`, `0.75`) for non-color glyphs, **dirty-rect partial GPU uploads**, and an optional secondary **`RGBA8` atlas** for color emojis (`FT_LOAD_COLOR`).

## Desktop Loop & Windowing (v2)

```c
void flange_request_redraw(FlangeContext *ctx);
bool flange_set_window_hit_test(FlangeContext *ctx,
                                FlangeHitTestFn fn,
                                void *userdata);
```

- `flange_request_redraw(ctx)` wakes the event loop and paces `flange_wait_events` via `SDL_WaitEventTimeout` according to `max_fps` (default 60 Hz). Once no redraw is requested, it returns to 0% CPU blocking `SDL_WaitEvent`.
- `flange_set_window_hit_test` wraps `SDL_SetWindowHitTest` for Client-Side Decorations (`FLANGE_HIT_NORMAL`, `FLANGE_HIT_DRAGGABLE`, `FLANGE_HIT_RESIZE_*`). Passing `NULL` disables it.
- **Multi-window (`FlangeWindow`):** Secondary windows share the Vulkan context and are demonstrated in `examples/10_multi_window.c`.
- **Native SVG (`FLANGE_ENABLE_SVG`):** When enabled (default `ON`) with `librsvg-2.0` and `cairo` available, `src/svg.c` provides SVG rasterization into RGBA buffers for image textures.

## Frame Submission (`FlangeFrameDesc`)

```c
typedef struct {
    const void *data;        /* caller-owned contiguous arena */
    uint32_t    size;        /* total bytes used this frame */
    uint32_t    quad_offset;
    uint32_t    quad_count;
    uint32_t    glyph_offset;
    uint32_t    glyph_count;
    uint32_t    clip_offset;
    uint32_t    clip_count;
} FlangeFrameDesc;
```

All offset/count checks are validated against `size` before GPU upload. `clip_id == 0` disables clipping for a primitive.

GPU quad/glyph SSBOs grow dynamically by doubling on demand (retired safely through `vk_defer`). Optional **Dual Kawase backdrop blur** is exposed through `vk_post.c` and allocated lazily only when requested.

## Threading Rules

- Window creation, `flange_wait_events`, and `flange_destroy` must run on the main/OS thread (required by SDL3/Wayland; in Go call `runtime.LockOSThread()`).
- `flange_wake(ctx)` is thread-safe and pushes a custom SDL user event to unblock `flange_wait_events`.

## Dynamic Module Contract (`include/flange_module.h`)

Every optional module `.so` exports exactly one symbol:

```c
const FlangeModuleVTable *flange_module_entry(void);
```

Standard interface names:
- `"flange.tex.v1"` → `FlangeTexInterface` (`layout_math`, `get_math_constant`)
- `"flange.media.v1"` → `FlangeMediaInterface` (`audio_open`, `audio_push_pcm`, `audio_clear`, `audio_close`, `media_probe`)

## Optional Go Bindings

Go bindings are optional and not required for C/C++ builds or runtime use.

- **CGO (`bindings/go/flange.go`):** zero-copy frame submission (`cgocheck=1` safe), `ColorFromHex` / `ColorFromRGBHex`, `CheckABI()`.
- **PureGo (`bindings/go/purego/flange_purego.go`):** CGO-free ABI definitions, struct size checks, and dynamic-loading contract for `github.com/ebitengine/purego`.

## pkg-config Integration

After installing `libflange`, consumers can query flags with:

```sh
pkg-config --cflags --libs flange
```

Template: [`flange.pc.in`](../flange.pc.in).
