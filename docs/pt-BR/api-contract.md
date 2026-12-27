# Contrato da API — `libflange`

[English](../api-contract.md) · **Português**

A API pública é C17 pura (`-std=c17 -Wall -Wextra -Wpedantic`) com guards `extern "C"` em todos os headers de `include/`. Ela atende consumo direto em C e C++, além de Go (bindings opcionais CGO ou `purego`), Rust (`bindgen`) e Zig.

## Versionamento, ABI e logging

- Macros de versão do core — `FLANGE_VERSION_MAJOR` e `FLANGE_VERSION_MINOR` em [`include/flange.h`](../../include/flange.h).
- Versão de ABI do core — `FLANGE_ABI_VERSION`, consultada em runtime via `uint32_t flange_abi_version(void)`.
- Versão de ABI de módulos — `FLANGE_MODULE_ABI_VERSION` (atualmente `1`) em [`include/flange_module.h`](../../include/flange_module.h).
- Callback de log — `flange_set_log_callback(FlangeLogFn fn, void *userdata)` substitui a saída padrão em `stderr` por mensagens estruturadas com `FlangeLogLevel`.
- Validação em Go — os bindings validam os tamanhos das structs no `init()` do pacote via `flange.CheckABI()` (tanto `bindings/go` quanto `bindings/go/purego`).

## Códigos de erro (`FlangeResult`)

| Valor | Significado |
| :--- | :--- |
| `FLANGE_OK` (0) | Sucesso |
| `FLANGE_ERR_INVALID_ARG` (-1) | Ponteiro nulo, tamanho/offset inválido, incompatibilidade de ABI ou símbolo de entrada ausente |
| `FLANGE_ERR_OUT_OF_MEMORY` (-2) | Falha de alocação |
| `FLANGE_ERR_PLATFORM_INIT` (-3) | Falha ao inicializar janela SDL3, áudio, loader ou backend opcional |
| `FLANGE_ERR_VULKAN_INIT` (-4) | Falha em device Vulkan, swapchain, pipeline ou shader |

## Structs POD principais (alinhamento de 16 bytes)

| Struct | Tamanho | Resumo do layout |
| :--- | ---: | :--- |
| `FlangeRect` | 16 B | `float x, y, w, h` |
| `FlangeColor` | 16 B | `float r, g, b, a` (sRGB `[0..1]`, *straight alpha* na entrada) |
| `FlangeGlyph` | 48 B | `FlangeRect bounds`, `FlangeRect uv`, `FlangeColor color` |
| `FlangeQuad` | 96 B | `bounds`, `corner_radii[4]`, `border_widths[4]`, `bg_color`, `border_color`, `clip_id`, `flags`, `_pad[2]` |
| `FlangeHandle` | 8 B | `uint32_t index`, `uint32_t generation` |

### Flags de `FlangeQuad` (bitmask `flags`)

| Flag | Bit | Descrição |
| :--- | :--- | :--- |
| `FLANGE_QUAD_FLAG_SHADOW` | `1u << 0` | Sombra analítica via `erf` |
| `FLANGE_QUAD_FLAG_GRADIENT` | `1u << 1` | Gradiente linear entre `bg_color` e `border_color` |
| `FLANGE_QUAD_FLAG_UNDERCURL` | `1u << 2` | Sublinhado ondulado senoidal (diagnósticos de editor/terminal) |
| `FLANGE_QUAD_FLAG_ARC` | `1u << 3` | Anel/arco SDF (spinners e indicadores de progresso) |

## Geometria de texto (v2)

```c
uint32_t flange_text_hit_test(FlangeContext *ctx, FlangeHandle font,
                              const char *utf8, float target_x);

float flange_text_cursor_x(FlangeContext *ctx, FlangeHandle font,
                           const char *utf8, uint32_t byte_offset);
```

- Usa shaping HarfBuzz e `infos[i].cluster` para respeitar UTF-8 multibyte, kerning e ligaturas.
- Faz *clamp* de `target_x <= 0` para `0` e de `target_x >= total_w` para `strlen(utf8)`.
- O atlas de texto usa **posicionamento subpixel horizontal em 4 bins** (`0.00`, `0.25`, `0.50`, `0.75`) para glifos não coloridos. Além disso, suporta **uploads parciais na GPU por *dirty-rect*** e um **atlas secundário opcional `RGBA8`** para emojis coloridos (`FT_LOAD_COLOR`).

## Loop desktop e janelas (v2)

```c
void flange_request_redraw(FlangeContext *ctx);
bool flange_set_window_hit_test(FlangeContext *ctx,
                                FlangeHitTestFn fn,
                                void *userdata);
```

- `flange_request_redraw(ctx)` acorda o loop de eventos e regula `flange_wait_events` via `SDL_WaitEventTimeout` conforme `max_fps` (padrão 60 Hz). Quando não há redraw pendente, volta a bloquear em `SDL_WaitEvent` com 0% de CPU.
- `flange_set_window_hit_test` encapsula `SDL_SetWindowHitTest` para Client-Side Decorations (`FLANGE_HIT_NORMAL`, `FLANGE_HIT_DRAGGABLE`, `FLANGE_HIT_RESIZE_*`). Passar `NULL` desativa o hit-test.
- **Multi-window (`FlangeWindow`)** — janelas secundárias compartilham o contexto Vulkan. Veja o uso em `examples/10_multi_window.c`.
- **SVG nativo (`FLANGE_ENABLE_SVG`)** — desligado por padrão (`OFF`). Quando habilitado com `librsvg-2.0` e `cairo` disponíveis, `src/svg.c` rasteriza SVGs em buffers RGBA para texturas de imagem.

## Submissão de frame (`FlangeFrameDesc`)

```c
typedef struct {
    const void *data;        /* arena contígua de propriedade do chamador */
    uint32_t    size;        /* total de bytes usados neste frame */
    uint32_t    quad_offset;
    uint32_t    quad_count;
    uint32_t    glyph_offset;
    uint32_t    glyph_count;
    uint32_t    clip_offset;
    uint32_t    clip_count;
} FlangeFrameDesc;
```

Todas as verificações de offset e contagem são validadas contra `size` antes do upload para a GPU. Usar `clip_id == 0` desativa o clipping para uma primitiva.

Os SSBOs de quads e glifos crescem dinamicamente dobrando de tamanho sob demanda. Os buffers antigos são aposentados com segurança via `vk_defer`. O **backdrop blur Dual Kawase** opcional fica em `vk_post.c` e só é alocado quando solicitado.

## Regras de thread

- Criação de janela, `flange_wait_events` e `flange_destroy` devem rodar na thread principal/OS por exigência do SDL3/Wayland. Em Go, chame `runtime.LockOSThread()`.
- `flange_wake(ctx)` é *thread-safe* e envia um evento de usuário SDL customizado para desbloquear `flange_wait_events`.

## Contrato de módulos dinâmicos (`include/flange_module.h`)

Todo módulo `.so` opcional exporta exatamente um símbolo:

```c
const FlangeModuleVTable *flange_module_entry(void);
```

Interfaces padrão disponíveis:

- `"flange.tex.v1"` → `FlangeTexInterface` (`layout_math`, `get_math_constant`)
- `"flange.media.v1"` → `FlangeMediaInterface` (`audio_open`, `audio_push_pcm`, `audio_clear`, `audio_close`, `media_probe`)

## Bindings opcionais para Go

Os bindings para Go são opcionais e não são necessários para build ou uso em C/C++.

- **CGO (`bindings/go/flange.go`)** — submissão de frame *zero-copy* (compatível com `cgocheck=1`), `ColorFromHex`, `ColorFromRGBHex` e `CheckABI()`.
- **PureGo (`bindings/go/purego/flange_purego.go`)** — definições ABI sem CGO, validação de tamanhos de structs e contrato de carregamento dinâmico para `github.com/ebitengine/purego`.

## Integração com `pkg-config`

Após instalar `libflange`, consulte as flags com:

```sh
pkg-config --cflags --libs flange
```

O template está em [`flange.pc.in`](../../flange.pc.in).
