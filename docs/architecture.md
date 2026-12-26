# Architecture — `libflange`

`libflange` is a C17 2D/UI rendering library built on **SDL3** (Wayland/X11) and **Vulkan 1.3** (`dynamicRendering`, `synchronization2`, `shaderDemoteToHelperInvocation`), with optional on-demand dynamic modules loaded via `SDL_LoadObject`.

## Layer Layout

```text
flange/
├── include/
│   ├── flange.h            # Core opaque handles, POD structs, public C17 API
│   ├── flange_events.h     # Input/window/theme/dialog/CSD POD event types
│   ├── flange_layout.h     # Caller-arena Flexbox + scroll + hit-testing API
│   └── flange_module.h     # VTable + ABI contract for optional .so modules
├── src/
│   ├── flange_api.c        # Public API façade, ABI version, log callback
│   ├── module_loader.c     # SDL_LoadObject wrapper with abi_version check
│   ├── svg.c               # Native SVG rasterization (librsvg-2.0 + cairo, FLANGE_ENABLE_SVG)
│   ├── platform/           # SDL3 windowing, multi-window, HiDPI, IME, clipboard, redraw pacing, CSD
│   ├── text/               # Fontconfig + FreeType2 + HarfBuzz, dirty-rect, subpixel, emoji atlas
│   ├── layout/             # Zero-malloc-per-frame arena layout engine
│   └── vk/                 # Vulkan 1.3 context, swapchain, dynamic SSBOs, sync2, blur, images
├── shaders/                # GLSL 450 sources (quad, text, image, fullscreen, Dual Kawase blur)
├── modules/
│   ├── tex/                # Optional libflange_tex.so (LaTeX subset + hb-ot-math)
│   └── media/              # Optional libflange_media.so (SDL_AudioStream + FFmpeg)
└── bindings/go/            # Optional Go FFI bindings (not required for C/C++ builds)
    ├── flange.go           # Zero-copy CGO bindings (cgocheck=1 safe)
    └── purego/             # CGO-free ABI & dynamic-loading contract for purego
```

## Core Design Principles

1. **Zero-copy caller-owned arenas:** Frame submissions (`FlangeFrameDesc`) pass a flat byte buffer (`const void *data`) with byte offsets and element counts for quads, glyphs, clips, and draw commands. No internal pointers are stored in GPU structs.
2. **Dirty-driven event loop with animation pacing & multi-window:** `flange_wait_events` sleeps in `SDL_WaitEvent` when idle (0% CPU). Calling `flange_request_redraw(ctx)` switches to `SDL_WaitEventTimeout` paced to `max_fps` (default 60 Hz) until no redraw is requested. Secondary windows are managed via `FlangeWindow` (see `examples/10_multi_window.c`). Background threads wake the UI thread safely via `flange_wake`.
3. **Generational handles:** Resources exposed across FFI (`FlangeHandle`) carry `{ index, generation }` to prevent use-after-free bugs in C, Go, Rust, or Zig callers.
4. **Strict ABI discipline:** All GPU-facing POD structs are 16-byte aligned and verified with `_Static_assert` in C and `CheckABI()` in Go (both CGO and `purego`). Runtime ABI compatibility is checked via `flange_abi_version()`.
5. **On-demand optional modules:** Heavy or license-sensitive features (`libflange_tex.so`, `libflange_media.so`) live outside `libflange.so`. Each exports a single symbol (`flange_module_entry`) returning a `FlangeModuleVTable` guarded by `FLANGE_MODULE_ABI_VERSION`.

## Text & Atlas Pipeline (v2)

- **UTF-8 geometry:** HarfBuzz shaping powers `flange_text_hit_test` and `flange_text_cursor_x` respecting multi-byte UTF-8, kerning, and ligature clusters.
- **Dirty-rect partial uploads:** `flange_atlas_get_dirty_rect()` uploads only the modified sub-region of the glyph atlas via `vkCmdCopyBufferToImage` (`bufferRowLength = atlas->width`), with full upload on initial creation.
- **4-bin horizontal subpixel positioning:** Fractional `pen_x` is quantized to `{ 0.00, 0.25, 0.50, 0.75 }` using `FT_Outline_Translate` for sharper small terminal glyphs.
- **Color emoji atlas:** Optional secondary `RGBA8` atlas (`bpp = 4`, `FT_LOAD_COLOR`) with independent dirty-rect tracking alongside the lightweight `R8_UNORM` text atlas.

## Vulkan 1.3 Rendering Pipeline (v2)

- **Dynamic SSBO growth:** Quad and glyph storage buffers start small (1024 quads / 2048 glyphs) and double on demand up to `FLANGE_MAX_QUADS` / `FLANGE_MAX_GLYPHS`. Old buffers are retired safely via `vk_defer` per frame-in-flight.
- **Vector primitives in Uber-Quad:** `FLANGE_QUAD_FLAG_UNDERCURL` (sinusoidal wave underline) and `FLANGE_QUAD_FLAG_ARC` (SDF ring/arc) render inside the existing 96-byte `FlangeQuad` instanced draw call.
- **Optional Dual Kawase blur:** `shaders/blur_down.frag` and `shaders/blur_up.frag` implement lazy backdrop blur in `src/vk/vk_post.c` (allocated only when requested).

## Frame Lifecycle

```mermaid
flowchart LR
  Input["SDL3 Events (flange_wait_events / request_redraw)"] --> Layout["Arena Layout & Hit-Test"]
  Layout --> Arena["Flat Frame Arena (Quads / Glyphs / Clips)"]
  Arena --> Submit["flange_submit_frame(_ordered)"]
  Submit --> VK["Vulkan 1.3 Dynamic SSBOs + Dirty-Rect Atlas + Sync2"]
  VK --> Post["Optional Dual Kawase Blur / Post-Proc"]
  Post --> Present["vkQueuePresentKHR (swapchain image semaphores)"]
```

## Dynamic Module Loading

- Core calls `flange_module_load(path, host, &mod)` using `SDL_LoadObject`.
- Loader resolves `flange_module_entry`, verifies `abi_version == FLANGE_MODULE_ABI_VERSION` and `struct_size >= sizeof(FlangeModuleVTable)`, then calls `vtable->init(host, &state)`.
- Feature interfaces are discovered via `flange_module_query_interface(mod, FLANGE_TEX_INTERFACE_NAME)` or `FLANGE_MEDIA_INTERFACE_NAME`.
- `flange_module_unload(mod)` calls `vtable->shutdown(state)` before `SDL_UnloadObject`.
