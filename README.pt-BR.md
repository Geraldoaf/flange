# flange

![C17](https://img.shields.io/badge/C-C17-blue)
![Vulkan](https://img.shields.io/badge/Vulkan-1.3-AC162C)
![SDL3](https://img.shields.io/badge/SDL-3-173F5F)
![Go Bindings](https://img.shields.io/badge/Go-bindings%20(CGO%20%7C%20PureGo)-00ADD8)
![License](https://img.shields.io/badge/License-Apache--2.0-green)

A `libflange` é uma biblioteca independente de renderização 2D/UI em **C17**. Ela usa **SDL3** (Wayland/X11) e **Vulkan 1.3** (`dynamicRendering`, `synchronization2`). As submissões de frame usam uma arena *zero-copy* gerenciada pelo chamador.

[English](README.md) · **Português**

[Capturas de tela](#capturas-de-tela) · [Funcionalidades](#funcionalidades) · [Build](#requisitos-e-build) · [Início rápido](#início-rápido) · [Estrutura](#estrutura-do-projeto) · [Documentação](#exemplos-e-documentação)

---

## Capturas de tela

![Exemplo 07_showcase — sombras, gradientes, TeX e texturas](docs/screenshots/07_showcase.png)
*Showcase ([`examples/07_showcase.c`](examples/07_showcase.c)) — sombra analítica, gradiente, fórmula TeX via `libflange_tex.so`, textura RGBA8 e scroll clipping.*

| Recursos v2 ([`examples/08_v2_features.c`](examples/08_v2_features.c)) | Uber-Quads SDF ([`examples/02_quads.c`](examples/02_quads.c)) |
| :---: | :---: |
| ![Exemplo 08_v2_features — cursor UTF-8, undercurl e arco SDF](docs/screenshots/08_v2_features.png) | ![Exemplo 02_quads — Uber-Quads SDF](docs/screenshots/02_quads.png) |

---

## Funcionalidades

- **Arena de frame *zero-copy*** — `FlangeFrameDesc` recebe um buffer plano (`const void *data`) de propriedade do chamador, com *offsets* e contagens para quads, glifos e retângulos de clip. As structs de GPU não carregam ponteiros internos.
- **Pipeline Uber-Quad SDF** — retângulos arredondados com raios individuais (`[TL, TR, BR, BL]`), bordas por lado (`border_widths[4]`), sombra analítica via `erf` (`FLANGE_QUAD_FLAG_SHADOW`), gradiente linear (`FLANGE_QUAD_FLAG_GRADIENT`), sublinhado ondulado (`FLANGE_QUAD_FLAG_UNDERCURL`) e anéis/arcos SDF (`FLANGE_QUAD_FLAG_ARC`).
- **Pipeline de texto** — shaping com Fontconfig, FreeType2 e HarfBuzz. A geometria UTF-8 (`flange_text_hit_test` e `flange_text_cursor_x`) respeita kerning e ligaturas. Também inclui posicionamento subpixel horizontal em 4 bins (`0.00`, `0.25`, `0.50`, `0.75`), *upload* parcial por *dirty-rect* no atlas `R8_UNORM` e um atlas secundário opcional `RGBA8` para emojis coloridos (`FT_LOAD_COLOR`).
- **Rasterização nativa de SVG** — suporte opcional via `librsvg-2.0` e `cairo` (`FLANGE_ENABLE_SVG=OFF` por padrão).
- **Janelas e loop de eventos (SDL3)**:
  - Loop orientado a eventos (*dirty-driven*) que dorme em `SDL_WaitEvent` quando ocioso (0% CPU). Chamar `flange_request_redraw(ctx)` alterna para `SDL_WaitEventTimeout` em `max_fps`.
  - Múltiplas janelas (`FlangeWindow`) compartilhando o mesmo contexto Vulkan.
  - Decorações do lado do cliente (CSD / janelas *borderless*) via `flange_set_window_hit_test`.
  - Suporte a HiDPI, IME e clipboard.
- **Pós-processamento** — blur Dual Kawase (`blur_down.frag` e `blur_up.frag`) alocado sob demanda em `src/vk/vk_post.c`.
- **Módulos dinâmicos opcionais** — carregados sob demanda via `SDL_LoadObject` com verificação de `FLANGE_MODULE_ABI_VERSION`:
  - `libflange_tex.so` (`modules/tex`) — subconjunto LaTeX + `hb-ot-math` (`"flange.tex.v1"`).
  - `libflange_media.so` (`modules/media`) — `SDL_AudioStream` + FFmpeg (`"flange.media.v1"`).
- **Bindings opcionais para Go**:
  - `bindings/go` — wrapper CGO *zero-copy* compatível com `cgocheck=1`.
  - `bindings/go/purego` — definições ABI sem CGO (`CGO_ENABLED=0`) para carregamento dinâmico com `github.com/ebitengine/purego`.
- **Compatibilidade C/C++ e C ABI** — headers C17 puros com guards `extern "C"`, prontos para uso em C, C++ e FFI em outras linguagens.

---

## Requisitos e build

### Requisitos

- **SO** — Linux (Wayland/X11 via SDL3).
- **Ferramentas de build** — CMake `>= 3.25`, compilador C17/C++17 (GCC ou Clang) e `glslc` (GLSL 450 para SPIR-V Vulkan 1.3).
- **Dependências obrigatórias** — `SDL3` (usa o pacote do sistema quando instalado; se não encontrado, baixa e compila automaticamente via CMake `FetchContent` com `FLANGE_FETCH_SDL3=ON`), `Vulkan 1.3` (headers e loader) e `pkg-config` com `freetype2`, `harfbuzz` e `fontconfig`.
- **Dependências opcionais**:
  - `librsvg-2.0` e `cairo` para `FLANGE_ENABLE_SVG=ON` (desligado por padrão).
  - Toolchain **Go** (`go.mod` declara `go 1.27.4`) apenas para `bindings/go` (`CGO_ENABLED=1`) ou `bindings/go/purego` (`CGO_ENABLED=0`).

#### Instalação de dependências por distro

> Em distros LTS onde `libsdl3-dev` não existe no `apt`, não inclua o pacote no mesmo comando para não abortar a instalação dos demais — o CMake baixa e compila o SDL3 automaticamente.

- **Ubuntu 24.04 / Zorin OS 18 / Linux Mint 22 / Debian 12** (sem `libsdl3-dev`):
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

### Compilação e testes

```bash
# Build em Release
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build

# Smoke test headless
ctest --test-dir build --output-on-failure
```

Para builds `Debug` com sanitizers (ASan/UBSan):

```bash
cmake -B build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug
LSAN_OPTIONS=suppressions=$(pwd)/lsan.supp ctest --test-dir build-debug --output-on-failure
```

### Opções do CMake

| Flag CMake | Padrão | Descrição |
| :--- | :---: | :--- |
| `FLANGE_BUILD_SHARED` | `ON` | Compila `libflange.so` (ou biblioteca estática se `OFF`) |
| `FLANGE_BUILD_EXAMPLES` | `ON` | Compila os exemplos C em `examples/` |
| `FLANGE_BUILD_TESTS` | `ON` | Compila e registra `flange_smoke_test` |
| `FLANGE_ENABLE_SANITIZERS` | `ON` | Habilita ASan/UBSan em builds `Debug` (use com `lsan.supp`) |
| `FLANGE_ENABLE_SVG` | `OFF` | Habilita rasterização SVG via `librsvg-2.0` + `cairo` |
| `FLANGE_ENABLE_SHADER_HOTRELOAD` | `OFF` | Define `FLANGE_ENABLE_SHADER_HOTRELOAD=1` |
| `FLANGE_BUILD_TEX` | `OFF` | Compila o módulo opcional `libflange_tex.so` |
| `FLANGE_BUILD_MEDIA` | `OFF` | Compila o módulo opcional `libflange_media.so` |
| `FLANGE_FETCH_SDL3` | `ON` | Baixa e compila o SDL3 via `FetchContent` se não encontrado no sistema |

### Instalação e integração (CMake / `pkg-config`)

```bash
cmake --install build
```

```bash
# via pkg-config (gerado a partir de flange.pc.in)
cc main.c $(pkg-config --cflags --libs flange) -o my_app
c++ main.cpp $(pkg-config --cflags --libs flange) -o my_app
```

```cmake
# via CMake
add_subdirectory(flange)
target_link_libraries(my_app PRIVATE flange::flange)
```

### Bindings em Go

Os bindings CGO em `bindings/go/flange.go` procuram os headers em `../../include` e a biblioteca compilada em `../../build`. Após compilar `libflange.so` em `build/`, execute:

```bash
CGO_ENABLED=1 go run ./examples/06_go_spike
```

Para validar apenas o pacote de contrato sem CGO (`bindings/go/purego`), execute:

```bash
CGO_ENABLED=0 go build ./bindings/go/purego
```

---

## Início rápido

### C (arena na stack, zero alocações por frame)

Baseado em [`examples/02_quads.c`](examples/02_quads.c):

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
        fprintf(stderr, "Erro ao criar contexto: %d\n", res);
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

### Go (CGO + arena `[]byte` *zero-copy*)

Baseado em [`examples/06_go_spike/main.go`](examples/06_go_spike/main.go):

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
	// SDL3/Wayland exige que criação da janela e WaitEvents fiquem na mesma OS thread.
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
		fmt.Fprintf(os.Stderr, "erro: %v\n", err)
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
	gcount := ctx.ShapeText("libflange rodando em Go via CGO!", 130, 210, white, glyphs)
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

## Uso em C++ e outras linguagens (C ABI / FFI)

A biblioteca expõe uma ABI C17 para uso direto em C, C++ e linguagens com suporte a FFI (como Rust via `bindgen` ou Zig):

- **Headers C/C++** — todos os headers em `include/` (`flange.h`, `flange_events.h`, `flange_layout.h`, `flange_module.h`) usam guards `#ifdef __cplusplus extern "C" { ... } #endif`.
- **Tipos opacos** — `FlangeContext` e `FlangeWindow` são manipulados apenas como ponteiros opacos.
- **Handles geracionais** — recursos internos usam `FlangeHandle` (8 bytes com `index` e `generation`).
- **Verificação de ABI em runtime** — compare `flange_abi_version()` com `FLANGE_ABI_VERSION`. Os módulos dinâmicos usam `FLANGE_MODULE_ABI_VERSION`.
- **Callbacks** — ponteiros de função C simples com `void *userdata`, como `FlangeLogFn` (`flange_set_log_callback`) e `FlangeHitTestFn` (`flange_set_window_hit_test`).
- **Layout POD** — structs de frame e primitivas têm alinhamento de 16 bytes e não carregam ponteiros internos. Bindings não oficiais devem validar `sizeof` e *offsets* na compilação ou inicialização (como `flange.CheckABI()` faz em Go).

Os detalhes completos estão em [`docs/pt-BR/api-contract.md`](docs/pt-BR/api-contract.md).

---

## Estrutura do projeto

```text
flange/
├── include/
│   ├── flange.h            # Handles opacos, structs POD e API C17 principal
│   ├── flange_events.h     # Tipos POD de eventos (input, janela, tema, CSD)
│   ├── flange_layout.h     # Engine de layout em arena (Flexbox, scroll, hit-test)
│   └── flange_module.h     # VTable e contrato ABI para módulos .so opcionais
├── src/
│   ├── flange_api.c        # Fachada da API pública, versão de ABI e callback de log
│   ├── module_loader.c     # Carregamento dinâmico via SDL_LoadObject
│   ├── svg.c               # Rasterização SVG via librsvg-2.0 + cairo
│   ├── platform/           # Janela SDL3, multi-window, HiDPI, IME, redraw pacing, CSD
│   ├── text/               # Fontconfig + FreeType2 + HarfBuzz, dirty-rect, subpixel, emoji
│   ├── layout/             # Engine de layout sem malloc por frame
│   └── vk/                 # Contexto Vulkan 1.3, swapchain, SSBOs dinâmicos, sync2, blur
├── shaders/                # Fontes GLSL 450 (quad, text, image, fullscreen, Dual Kawase)
├── modules/
│   ├── tex/                # Módulo opcional libflange_tex.so
│   └── media/              # Módulo opcional libflange_media.so
├── bindings/go/
│   ├── flange.go           # Bindings CGO zero-copy (opcional)
│   └── purego/             # Contrato ABI sem CGO para purego (opcional)
├── examples/               # Exemplos em C (01..10) e spike em Go (06_go_spike)
├── tests/golden/           # Smoke test headless (test_smoke.c)
├── docs/                   # Documentação técnica (EN / PT-BR) e screenshots
├── CMakeLists.txt
├── flange.pc.in
└── go.mod
```

---

## Exemplos e documentação

### Exemplos em C (`examples/`)

- [`01_window.c`](examples/01_window.c) — janela mínima SDL3 + Vulkan 1.3
- [`02_quads.c`](examples/02_quads.c) — Uber-Quads SDF com arena na stack
- [`03_text.c`](examples/03_text.c) — shaping e renderização de texto
- [`04_images.c`](examples/04_images.c) — texturas e imagens
- [`04_input.c`](examples/04_input.c) — tratamento de eventos de entrada
- [`05_shaders.c`](examples/05_shaders.c) — shaders customizados
- [`07_showcase.c`](examples/07_showcase.c) — vitrine de recursos
- [`08_v2_features.c`](examples/08_v2_features.c) — recursos v2 (`UNDERCURL`, `ARC`, geometria de texto)
- [`09_borderless_csd.c`](examples/09_borderless_csd.c) — janela *borderless* com CSD/hit-test
- [`10_multi_window.c`](examples/10_multi_window.c) — múltiplas janelas (`FlangeWindow`)

### Documentação técnica

- [`docs/pt-BR/architecture.md`](docs/pt-BR/architecture.md) — organização de camadas, atlas, pipeline Vulkan 1.3 e módulos
- [`docs/pt-BR/api-contract.md`](docs/pt-BR/api-contract.md) — contrato da ABI, structs POD, códigos de erro e regras de thread
- [`docs/pt-BR/shaders.md`](docs/pt-BR/shaders.md) — convenções GLSL 450 e pipelines SDF, texto, imagem e blur

A documentação em inglês está em [`docs/`](docs/).

---

## Contribuição e Licença

Contribuições são bem-vindas via issues e pull requests. Ao alterar structs públicas ou shaders, mantenha o alinhamento de 16 bytes, as verificações `_Static_assert`/`CheckABI()` e a documentação em `docs/` atualizados.

Distribuído sob a licença **Apache-2.0**. Consulte [`LICENSE`](LICENSE) para os termos completos.
