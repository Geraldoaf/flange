# flange

`libflange` is an independent 2D/UI rendering library written in **C17**, built on **SDL3** (Wayland/X11) and **Vulkan 1.3** (`dynamicRendering`, `synchronization2`).

## Features

- **Zero-copy frame arena:** Caller-owned flat byte buffer (`FlangeFrameDesc`) for quads, glyphs, clips, and draw commands — no internal pointers in GPU structs.
- **SDF Uber-Quad pipeline:** Rounded rectangles, per-side borders, analytical `erf` box-shadows, linear gradients, sinusoidal undercurls (`FLANGE_QUAD_FLAG_UNDERCURL`), and ring/arc primitives (`FLANGE_QUAD_FLAG_ARC`).
- **Text rendering:** Fontconfig + FreeType2 + HarfBuzz shaping, UTF-8 hit-testing/cursor geometry, 4-bin horizontal subpixel positioning, dirty-rect partial atlas uploads, and optional color emoji `RGBA8` atlas.
- **Native SVG rasterization:** Optional SVG loading via `librsvg-2.0` + `cairo` (`FLANGE_ENABLE_SVG=ON` by default).
- **Desktop windowing:** Multi-window support (`FlangeWindow`), HiDPI, IME, clipboard, dirty-driven event loop with animation pacing (`flange_request_redraw`), and borderless client-side decorations (CSD) via hit-testing.
- **Post-processing:** Lazy Dual Kawase backdrop blur (`blur_down.frag` / `blur_up.frag`).
- **Optional dynamic modules:** Load heavy or license-sensitive features on demand via `SDL_LoadObject` (`modules/tex` for LaTeX math layout, `modules/media` for SDL_AudioStream/FFmpeg).
- **Optional Go bindings:** FFI wrappers in `bindings/go/` (CGO and `purego`) are included for Go consumers, but are not required to build or use `libflange` from C/C++.

## Build & Test

### Dependencies

- CMake ≥ 3.25, C17/C++17 compiler, `glslc`
- SDL3, Vulkan 1.3 loader/headers
- `freetype2`, `harfbuzz`, `fontconfig` (via `pkg-config`)
- Optional: `librsvg-2.0`, `cairo` (for `FLANGE_ENABLE_SVG`)

### Commands

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

To build with optional modules:

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release -DFLANGE_BUILD_TEX=ON -DFLANGE_BUILD_MEDIA=ON
cmake --build build
```

## Using `flange` in C or C++ Projects

All public headers in `include/` are pure C17 with `extern "C"` guards, so `libflange` works natively in both C and C++ projects.

### CMake

```cmake
add_subdirectory(flange) # or find/install target
target_link_libraries(my_app PRIVATE flange::flange)
```

### pkg-config

After installing `libflange` (`cmake --install build`), compile and link with:

```sh
cc main.c $(pkg-config --cflags --libs flange) -o my_app
# or C++
c++ main.cpp $(pkg-config --cflags --libs flange) -o my_app
```

## Note on Go Bindings

The `go.mod`, `bindings/go/`, and `examples/06_go_spike/` directories provide **optional** Go FFI bindings (CGO and `purego`) for calling `libflange.so` from Go. They are completely separate from the C17 core library and are not required for C/C++ development or builds.

## Documentation

- [Architecture](docs/architecture.md)
- [API Contract](docs/api-contract.md)
- [Shaders](docs/shaders.md)
