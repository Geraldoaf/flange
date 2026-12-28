# flange

![C17](https://img.shields.io/badge/C-C17-blue)
![Vulkan](https://img.shields.io/badge/Vulkan-1.3-AC162C)
![SDL3](https://img.shields.io/badge/SDL-3-173F5F)
![Go Bindings](https://img.shields.io/badge/Go-bindings%20(CGO%20%7C%20PureGo)-00ADD8)
![License](https://img.shields.io/badge/License-Apache--2.0-green)

`libflange` is an independent 2D/UI rendering library in **C17**. It builds on **SDL3** (Wayland/X11) and **Vulkan 1.3** (`dynamicRendering`, `synchronization2`). Frame submissions use a caller-owned zero-copy arena.

**English** · [Português](README.pt-BR.md)

[Screenshots](#screenshots) · [Features](#features) · [Build](#requirements-and-build) · [Quick Start](#quick-start) · [Structure](#project-structure) · [Docs](#examples-and-documentation)

---

## Screenshots

![07_showcase example — shadows, gradients, TeX, and textures](docs/screenshots/07_showcase.png)
*Showcase ([`examples/07_showcase.c`](examples/07_showcase.c)) — analytical shadow, gradient, TeX formula via `libflange_tex.so`, RGBA8 texture and scroll clipping.*

| v2 Features ([`examples/08_v2_features.c`](examples/08_v2_features.c)) | Uber-Quads SDF ([`examples/02_quads.c`](examples/02_quads.c)) |
| :---: | :---: |
| ![08_v2_features example — UTF-8 cursor, undercurl, and SDF arc](docs/screenshots/08_v2_features.png) | ![02_quads example — Uber-Quads SDF](docs/screenshots/02_quads.png) |

---

## Features

- **Zero-copy frame arena** — `FlangeFrameDesc` accepts a flat caller-owned buffer (`const void *data`) with byte offsets and counts for quads, glyphs and clip rectangles. GPU structs carry no internal pointers.
- **Uber-Quad SDF pipeline** — rounded rectangles with per-corner radii (`[TL, TR, BR, BL]`), per-side borders (`border_widths[4]`), analytical `erf` box-shadow (`FLANGE_QUAD_FLAG_SHADOW`), linear gradients (`FLANGE_QUAD_FLAG_GRADIENT`), sinusoidal undercurl (`FLANGE_QUAD_FLAG_UNDERCURL`) and SDF ring/arc primitives (`FLANGE_QUAD_FLAG_ARC`).
- **Text pipeline** — Fontconfig + FreeType2 + HarfBuzz shaping with UTF-8 geometry (`flange_text_hit_test` and `flange_text_cursor_x`) that respects kerning and ligatures. It also provides 4-bin horizontal subpixel positioning (`0.00`, `0.25`, `0.50`, `0.75`), dirty-rect partial uploads to the `R8_UNORM` atlas and an optional `RGBA8` atlas for color emojis (`FT_LOAD_COLOR`).
- **Native SVG rasterization** — optional support via `librsvg-2.0` and `cairo` (`FLANGE_ENABLE_SVG=OFF` by default).
- **Windowing and event loop (SDL3)**:
  - Dirty-driven event loop that sleeps in `SDL_WaitEvent` when idle (0% CPU). Calling `flange_request_redraw(ctx)` switches to `SDL_WaitEventTimeout` paced to `max_fps`.
  - Multi-window support (`FlangeWindow`) sharing one Vulkan context.
  - Client-side decorations (CSD / borderless windows) via `flange_set_window_hit_test`.
  - HiDPI, IME and clipboard support.
- **Post-processing** — lazy Dual Kawase backdrop blur (`blur_down.frag` / `blur_up.frag`) allocated on demand in `src/vk/vk_post.c`.
- **Optional dynamic modules** — loaded on demand via `SDL_LoadObject` with `FLANGE_MODULE_ABI_VERSION` checks:
  - `libflange_tex.so` (`modules/tex`) — LaTeX math subset + `hb-ot-math` (`"flange.tex.v1"`).
  - `libflange_media.so` (`modules/media`) — `SDL_AudioStream` + FFmpeg (`"flange.media.v1"`).
- **Optional Go bindings**:
  - `bindings/go` — zero-copy CGO wrapper safe with `cgocheck=1`.
  - `bindings/go/purego` — CGO-free ABI definitions (`CGO_ENABLED=0`) for dynamic loading with `github.com/ebitengine/purego`.
- **C/C++ and C ABI compatibility** — pure C17 headers with `extern "C"` guards for direct use from C, C++ and FFI in other languages.

---

## Requirements and build

### Requirements

- **OS** — Linux (Wayland/X11 via SDL3).
- **Build tools** — CMake `>= 3.25`, a C17/C++17 compiler (GCC or Clang) and `glslc` (GLSL 450 to Vulkan 1.3 SPIR-V).
- **Required dependencies** — `SDL3` (uses the system package when available; otherwise automatically fetched and built via CMake `FetchContent` with `FLANGE_FETCH_SDL3=ON`), `Vulkan 1.3` (headers and loader) and `pkg-config` with `freetype2`, `harfbuzz` and `fontconfig`.
- **Optional dependencies**:
  - `librsvg-2.0` and `cairo` for `FLANGE_ENABLE_SVG=ON` (off by default).
  - **Go** toolchain (`go.mod` specifies `go 1.27.4`) only for `bindings/go` (`CGO_ENABLED=1`) or `bindings/go/purego` (`CGO_ENABLED=0`).

#### Installing dependencies by distro

> On LTS distros where `libsdl3-dev` is not available in `apt`, do not include it in the same install command so the remaining packages are not aborted — CMake will fetch and build SDL3 automatically.

- **Ubuntu 24.04 / Zorin OS 18 / Linux Mint 22 / Debian 12** (without `libsdl3-dev`):
  ```bash
  sudo apt install -y build-essential cmake pkg-config glslc \
    libvulkan-dev libfreetype-dev libharfbuzz-dev libfontconfig1-dev \
    libwayland-dev libxkbcommon-dev libx11-dev libxext-dev libxrandr-dev \
    libxi-dev libxfixes-dev libxcursor-dev libxss-dev libdbus-1-dev
  ```
- **Ubuntu 25.04+ / Debian 13+**:
  ```bash
  sudo apt install -y build-essential cmake pkg-config glslc libsdl3-dev \
    libvulkan-dev libfreetype-dev libharfbuzz-dev libfontconfig1-dev
  ```
- **Fedora**:
  ```bash
  sudo dnf install -y gcc-c++ cmake pkgconf-pkg-config glslc SDL3-devel \
    vulkan-loader-devel vulkan-headers freetype-devel harfbuzz-devel fontconfig-devel
  ```
- **Arch Linux**:
  ```bash
  sudo pacman -S --needed base-devel cmake pkgconf shaderc sdl3 \
    vulkan-headers vulkan-icd-loader freetype2 harfbuzz fontconfig
  ```

### Build and test

```bash
# Release build
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build

# Headless smoke test
ctest --test-dir build --output-on-failure
```

For `Debug` builds with sanitizers (ASan/UBSan):

```bash
cmake -B build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug
LSAN_OPTIONS=suppressions=$(pwd)/lsan.supp ctest --test-dir build-debug --output-on-failure
```

### CMake options

| CMake Flag | Default | Description |
| :--- | :---: | :--- |
| `FLANGE_BUILD_SHARED` | `ON` | Build `libflange.so` (static library if `OFF`) |
| `FLANGE_BUILD_EXAMPLES` | `ON` | Build C examples in `examples/` |
| `FLANGE_BUILD_TESTS` | `ON` | Build and register `flange_smoke_test` |
| `FLANGE_ENABLE_SANITIZERS` | `ON` | Enable ASan/UBSan in `Debug` builds (use with `lsan.supp`) |
| `FLANGE_ENABLE_SVG` | `OFF` | Enable SVG rasterization via `librsvg-2.0` + `cairo` |
| `FLANGE_ENABLE_SHADER_HOTRELOAD` | `OFF` | Define `FLANGE_ENABLE_SHADER_HOTRELOAD=1` |
| `FLANGE_BUILD_TEX` | `OFF` | Build optional `libflange_tex.so` module |
| `FLANGE_BUILD_MEDIA` | `OFF` | Build optional `libflange_media.so` module |
| `FLANGE_FETCH_SDL3` | `ON` | Fetch and build SDL3 via `FetchContent` if not found on the system |

### Install and integration (CMake / `pkg-config`)

```bash
cmake --install build
```

```bash
# via pkg-config (generated from flange.pc.in)
cc main.c $(pkg-config --cflags --libs flange) -o my_app
c++ main.cpp $(pkg-config --cflags --libs flange) -o my_app
```

```cmake
# via CMake
add_subdirectory(flange)
target_link_libraries(my_app PRIVATE flange::flange)
```

### Go bindings

The CGO bindings in `bindings/go/flange.go` look for headers in `../../include` and the built library in `../../build`. After building `libflange.so` into `build/`, run:

```bash
CGO_ENABLED=1 go run ./examples/06_go_spike
```

To check the CGO-free ABI package (`bindings/go/purego`), run:

```bash
CGO_ENABLED=0 go build ./bindings/go/purego
```

---

## Quick Start

### C (stack arena, zero per-frame allocations)

Based on [`examples/02_quads.c`](examples/02_quads.c):

```c
#include "flange.h"
#include <stdio.h>

int main(void) {
    FlangeConfig cfg = {
        .title = "Flange - Quick Start",
        .width = 800,
        .height = 600,
        .max_fps = 0,
        .transparent = false,
    };

    FlangeContext *ctx = NULL;
    FlangeResult res = flange_create(&cfg, &ctx);
    if (res != FLANGE_OK) {
        fprintf(stderr, "Failed to create context: %d\n", res);
        return 1;
    }

    FlangeQuad quads[2] = {
        {
            .bounds = { 80.0f, 80.0f, 640.0f, 440.0f },
            .corner_radii = { 20.0f, 20.0f, 20.0f, 20.0f },
            .border_widths = { 2.0f, 2.0f, 2.0f, 2.0f },
            .bg_color = { 0.12f, 0.15f, 0.22f, 1.0f },
            .border_color = { 0.28f, 0.36f, 0.52f, 1.0f },
        },
        {
            .bounds = { 130.0f, 380.0f, 220.0f, 56.0f },
            .corner_radii = { 999.0f, 999.0f, 999.0f, 999.0f },
            .bg_color = { 0.22f, 0.52f, 0.96f, 1.0f },
        },
    };

    FlangeFrameDesc frame = {
        .data = quads,
        .size = (uint32_t)sizeof(quads),
        .quad_offset = 0,
        .quad_count = 2,
    };

    flange_submit_frame(ctx, &frame);
    while (flange_wait_events(ctx)) {
        flange_submit_frame(ctx, &frame);
    }

    flange_destroy(ctx);
    return 0;
}
```

### Go (CGO + zero-copy `[]byte` arena)

Based on [`examples/06_go_spike/main.go`](examples/06_go_spike/main.go):

```go
package main

import (
	"fmt"
	"os"
	"runtime"
	"unsafe"

	flange "github.com/Geraldoaf/flange/bindings/go"
)

func main() {
	// SDL3/Wayland requires window creation and WaitEvents on the same OS thread.
	runtime.LockOSThread()
	defer runtime.UnlockOSThread()

	if err := flange.CheckABI(); err != nil {
		fmt.Fprintf(os.Stderr, "abi: %v\n", err)
		os.Exit(1)
	}

	ctx, err := flange.Create(flange.Config{
		Title:  fmt.Sprintf("Flange %d.%d - Go", flange.VersionMajor, flange.VersionMinor),
		Width:  800,
		Height: 600,
	})
	if err != nil {
		fmt.Fprintf(os.Stderr, "error: %v\n", err)
		os.Exit(1)
	}
	defer ctx.Destroy()

	arena := make([]byte, 65536)
	quads := []flange.Quad{
		{
			Bounds:       flange.Rect{X: 80, Y: 80, W: 640, H: 440},
			CornerRadii:  [4]float32{20, 20, 20, 20},
			BorderWidths: [4]float32{2, 2, 2, 2},
			BgColor:      flange.ColorFromRGBHex(0x1E2638),
			BorderColor:  flange.ColorFromRGBHex(0x475C85),
		},
	}

	quadBytes := unsafe.Slice((*byte)(unsafe.Pointer(&quads[0])), len(quads)*int(unsafe.Sizeof(flange.Quad{})))
	copy(arena[0:], quadBytes)

	cursor := (uint32(len(quadBytes)) + 15) &^ 15
	glyphOff := cursor
	maxGlyphs := int(uint32(len(arena))-glyphOff) / int(unsafe.Sizeof(flange.Glyph{}))
	glyphs := unsafe.Slice((*flange.Glyph)(unsafe.Pointer(&arena[glyphOff])), maxGlyphs)

	white := flange.Color{R: 0.95, G: 0.97, B: 1.0, A: 1.0}
	gcount := ctx.ShapeText("libflange running in Go via CGO!", 130, 210, white, glyphs)
	size := glyphOff + gcount*uint32(unsafe.Sizeof(flange.Glyph{}))

	if err := ctx.SubmitRaw(arena, size, 0, uint32(len(quads)), glyphOff, gcount); err != nil {
		fmt.Fprintf(os.Stderr, "submit: %v\n", err)
		os.Exit(1)
	}
	for ctx.WaitEvents() {
		if err := ctx.SubmitRaw(arena, size, 0, uint32(len(quads)), glyphOff, gcount); err != nil {
			fmt.Fprintf(os.Stderr, "submit: %v\n", err)
			os.Exit(1)
		}
	}
}
```

---

## Using from C++ and other languages (C ABI / FFI)

The library exposes a C17 ABI for direct use from C, C++ and FFI-capable languages (such as Rust via `bindgen` or Zig):

- **C/C++ headers** — all headers in `include/` (`flange.h`, `flange_events.h`, `flange_layout.h`, `flange_module.h`) include `#ifdef __cplusplus extern "C" { ... } #endif` guards.
- **Opaque types** — `FlangeContext` and `FlangeWindow` are handled exclusively as opaque pointers.
- **Generational handles** — internal resources use `FlangeHandle` (8 bytes with `index` and `generation`).
- **Runtime ABI check** — compare `flange_abi_version()` against `FLANGE_ABI_VERSION`. Dynamic modules use `FLANGE_MODULE_ABI_VERSION`.
- **Callbacks** — plain C function pointers with `void *userdata`, such as `FlangeLogFn` (`flange_set_log_callback`) and `FlangeHitTestFn` (`flange_set_window_hit_test`).
- **POD layout** — primitive and frame structs are 16-byte aligned with no internal pointers. Unofficial bindings should validate `sizeof` and field offsets at compile or init time (as `flange.CheckABI()` does in Go).

Full details are in [`docs/api-contract.md`](docs/api-contract.md).

---

## Project structure

```text
flange/
├── include/
│   ├── flange.h            # Opaque handles, POD structs, and core C17 API
│   ├── flange_events.h     # POD event types (input, window, theme, CSD)
│   ├── flange_layout.h     # Arena layout engine (Flexbox, scroll, hit-test)
│   └── flange_module.h     # VTable and ABI contract for optional .so modules
├── src/
│   ├── flange_api.c        # Public API façade, ABI version, log callback
│   ├── module_loader.c     # Dynamic module loader via SDL_LoadObject
│   ├── svg.c               # SVG rasterization via librsvg-2.0 + cairo
│   ├── platform/           # SDL3 windowing, multi-window, HiDPI, IME, redraw pacing, CSD
│   ├── text/               # Fontconfig + FreeType2 + HarfBuzz, dirty-rect, subpixel, emoji
│   ├── layout/             # Zero-malloc-per-frame layout engine
│   └── vk/                 # Vulkan 1.3 context, swapchain, dynamic SSBOs, sync2, blur
├── shaders/                # GLSL 450 sources (quad, text, image, fullscreen, Dual Kawase)
├── modules/
│   ├── tex/                # Optional libflange_tex.so module
│   └── media/              # Optional libflange_media.so module
├── bindings/go/
│   ├── flange.go           # Zero-copy CGO bindings (optional)
│   └── purego/             # CGO-free ABI contract for purego (optional)
├── examples/               # C examples (01..10) and Go spike (06_go_spike)
├── tests/golden/           # Headless smoke test (test_smoke.c)
├── docs/                   # Technical documentation (EN / PT-BR) and screenshots
├── CMakeLists.txt
├── flange.pc.in
└── go.mod
```

---

## Examples and documentation

### C examples (`examples/`)

- [`01_window.c`](examples/01_window.c) — minimal SDL3 + Vulkan 1.3 window
- [`02_quads.c`](examples/02_quads.c) — Uber-Quads SDF with stack arena
- [`03_text.c`](examples/03_text.c) — text shaping and rendering
- [`04_images.c`](examples/04_images.c) — textures and images
- [`04_input.c`](examples/04_input.c) — input event handling
- [`05_shaders.c`](examples/05_shaders.c) — custom shaders
- [`07_showcase.c`](examples/07_showcase.c) — feature showcase
- [`08_v2_features.c`](examples/08_v2_features.c) — v2 features (`UNDERCURL`, `ARC`, text geometry, etc.)
- [`09_borderless_csd.c`](examples/09_borderless_csd.c) — borderless window with CSD/hit-test
- [`10_multi_window.c`](examples/10_multi_window.c) — multi-window (`FlangeWindow`)

### Technical documentation

- [`docs/architecture.md`](docs/architecture.md) — layer layout, atlas, Vulkan 1.3 pipeline and modules
- [`docs/api-contract.md`](docs/api-contract.md) — ABI contract, POD structs, error codes and threading rules
- [`docs/shaders.md`](docs/shaders.md) — GLSL 450 conventions, SDF, text, image and blur pipelines

Documentation in Portuguese is available in [`docs/pt-BR/`](docs/pt-BR/).

---

## Contributing and License

Contributions are welcome via issues and pull requests. When modifying public structs or shaders, keep 16-byte alignment, `_Static_assert`/`CheckABI()` checks and the documentation in `docs/` up to date.

Licensed under the **Apache-2.0** License. See [`LICENSE`](LICENSE) for details.
