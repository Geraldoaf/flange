# Arquitetura — `libflange`

[English](../architecture.md) · **Português**

A `libflange` é uma biblioteca de renderização 2D/UI em C17. Ela usa **SDL3** (Wayland/X11) e **Vulkan 1.3** (`dynamicRendering`, `synchronization2`, `shaderDemoteToHelperInvocation`), com módulos dinâmicos opcionais carregados via `SDL_LoadObject`.

## Organização de camadas

```text
flange/
├── include/
│   ├── flange.h            # Handles opacos, structs POD e API C17 pública
│   ├── flange_events.h     # Tipos POD de eventos (input, janela, tema, diálogo, CSD)
│   ├── flange_layout.h     # API de Flexbox em arena + scroll + hit-testing
│   └── flange_module.h     # VTable e contrato ABI para módulos .so opcionais
├── src/
│   ├── flange_api.c        # Fachada da API pública, versão de ABI e callback de log
│   ├── module_loader.c     # Wrapper de SDL_LoadObject com verificação de abi_version
│   ├── svg.c               # Rasterização nativa de SVG (librsvg-2.0 + cairo, FLANGE_ENABLE_SVG)
│   ├── platform/           # Janela SDL3, multi-window, HiDPI, IME, clipboard, redraw pacing, CSD
│   ├── text/               # Fontconfig + FreeType2 + HarfBuzz, dirty-rect, subpixel, atlas de emojis
│   ├── layout/             # Engine de layout em arena (sem malloc por frame)
│   └── vk/                 # Contexto Vulkan 1.3, swapchain, SSBOs dinâmicos, sync2, blur, imagens
├── shaders/                # Fontes GLSL 450 (quad, text, image, fullscreen, Dual Kawase blur)
├── modules/
│   ├── tex/                # Módulo opcional libflange_tex.so (subconjunto LaTeX + hb-ot-math)
│   └── media/              # Módulo opcional libflange_media.so (SDL_AudioStream + FFmpeg)
└── bindings/go/            # Bindings FFI opcionais para Go (não exigidos em builds C/C++)
    ├── flange.go           # Bindings CGO zero-copy (compatível com cgocheck=1)
    └── purego/             # Contrato ABI sem CGO para carregamento dinâmico via purego
```

## Princípios de design

1. **Arenas *zero-copy* gerenciadas pelo chamador** — as submissões de frame (`FlangeFrameDesc`) recebem um buffer plano de bytes (`const void *data`) com *offsets* e contagens para quads, glifos, clips e comandos de desenho. Nenhum ponteiro interno fica armazenado em structs de GPU.
2. **Loop de eventos orientado a dirty-flag, *pacing* de animação e multi-window** — `flange_wait_events` dorme em `SDL_WaitEvent` quando ocioso (0% CPU). Chamar `flange_request_redraw(ctx)` alterna para `SDL_WaitEventTimeout` regulado por `max_fps` (padrão 60 Hz) até que nenhum redraw seja solicitado. Janelas secundárias usam `FlangeWindow` (veja `examples/10_multi_window.c`). Threads em segundo plano acordam a thread de UI com segurança via `flange_wake`.
3. **Handles geracionais** — recursos expostos via FFI (`FlangeHandle`) carregam `{ index, generation }`. Isso evita bugs de *use-after-free* em chamadores C, Go, Rust ou Zig.
4. **Disciplina estrita de ABI** — todas as structs POD enviadas à GPU têm alinhamento de 16 bytes. O layout é verificado com `_Static_assert` em C e `CheckABI()` em Go (tanto CGO quanto `purego`). A compatibilidade em runtime é validada via `flange_abi_version()`.
5. **Módulos opcionais sob demanda** — recursos pesados ou com licenças específicas (`libflange_tex.so`, `libflange_media.so`) ficam fora da `libflange.so`. Cada módulo exporta um único símbolo (`flange_module_entry`) que retorna uma `FlangeModuleVTable` protegida por `FLANGE_MODULE_ABI_VERSION`.

## Pipeline de texto e atlas (v2)

- **Geometria UTF-8** — o shaping via HarfBuzz alimenta `flange_text_hit_test` e `flange_text_cursor_x`. As funções respeitam UTF-8 multibyte, kerning e clusters de ligaturas.
- **Uploads parciais por *dirty-rect*** — `flange_atlas_get_dirty_rect()` envia apenas a sub-região modificada do atlas de glifos via `vkCmdCopyBufferToImage` (`bufferRowLength = atlas->width`). O upload completo ocorre só na criação inicial.
- **Posicionamento subpixel horizontal em 4 bins** — o `pen_x` fracionário é quantizado em `{ 0.00, 0.25, 0.50, 0.75 }` com `FT_Outline_Translate`. Isso melhora a nitidez em glifos pequenos de terminal.
- **Atlas de emojis coloridos** — atlas secundário opcional `RGBA8` (`bpp = 4`, `FT_LOAD_COLOR`) com rastreamento independente de *dirty-rect*, ao lado do atlas leve de texto `R8_UNORM`.

## Pipeline de renderização Vulkan 1.3 (v2)

- **Crescimento dinâmico de SSBOs** — os storage buffers de quads e glifos começam pequenos (1024 quads e 2048 glifos) e dobram sob demanda até `FLANGE_MAX_QUADS` e `FLANGE_MAX_GLYPHS`. Buffers antigos são aposentados com segurança via `vk_defer` por frame-in-flight.
- **Primitivas vetoriais no Uber-Quad** — `FLANGE_QUAD_FLAG_UNDERCURL` (sublinhado ondulado senoidal) e `FLANGE_QUAD_FLAG_ARC` (anel/arco SDF) renderizam dentro da mesma chamada instanciada `FlangeQuad` de 96 bytes.
- **Blur Dual Kawase opcional** — `shaders/blur_down.frag` e `shaders/blur_up.frag` implementam backdrop blur sob demanda em `src/vk/vk_post.c`. Os recursos só são alocados quando solicitados.

## Ciclo de vida do frame

```mermaid
flowchart LR
  Input["Eventos SDL3 (flange_wait_events / request_redraw)"] --> Layout["Layout em arena e hit-test"]
  Layout --> Arena["Arena plana de frame (Quads / Glifos / Clips)"]
  Arena --> Submit["flange_submit_frame(_ordered)"]
  Submit --> VK["Vulkan 1.3 SSBOs dinâmicos + Dirty-Rect Atlas + Sync2"]
  VK --> Post["Dual Kawase Blur / Pós-processamento opcional"]
  Post --> Present["vkQueuePresentKHR (semáforos por imagem da swapchain)"]
```

## Carregamento de módulos dinâmicos

- O core chama `flange_module_load(path, host, &mod)` usando `SDL_LoadObject`.
- O loader resolve `flange_module_entry`, verifica `abi_version == FLANGE_MODULE_ABI_VERSION` e `struct_size >= sizeof(FlangeModuleVTable)` e então chama `vtable->init(host, &state)`.
- Interfaces de funcionalidades são descobertas via `flange_module_query_interface(mod, FLANGE_TEX_INTERFACE_NAME)` ou `FLANGE_MEDIA_INTERFACE_NAME`.
- `flange_module_unload(mod)` chama `vtable->shutdown(state)` antes de `SDL_UnloadObject`.
