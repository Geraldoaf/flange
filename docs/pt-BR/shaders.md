# Shaders — `libflange`

[English](../shaders.md) · **Português**

Todos os shaders são escritos em GLSL 450. O CMake os compila para SPIR-V Vulkan 1.3 (`glslc --target-env=vulkan1.3 -O`) em `${CMAKE_BINARY_DIR}/shaders/spv/`.

## Convenções comuns

- **Sem vertex buffers** — quads e glifos são expandidos proceduralmente a partir de `gl_VertexIndex` (6 vértices, 2 triângulos) e `gl_InstanceIndex`. Os dados vêm de storage buffers `std430` (`set = 0, binding = 0`).
- **Sistema de coordenadas** — as coordenadas de entrada estão em pixels, com origem no topo-esquerdo e eixo Y para baixo. Os vertex shaders convertem para NDC do Vulkan usando o `push_constant` `vec2 viewport_size`.
- **Blending** — os fragment shaders emitem **premultiplied alpha** (`vec4(rgb * a, a)`) para os fatores de blend `ONE / ONE_MINUS_SRC_ALPHA`.
- **Clipping** — `clip_id == 0` desativa o clipping. Índices não nulos referenciam o SSBO de retângulos de clip.

## Pipeline de quads (`shaders/quad.vert`, `shaders/quad.frag`)

- `FlangeQuad` corresponde byte a byte à struct C de 96 bytes.
- Os raios dos cantos seguem a ordem CSS `[TL, TR, BR, BL]`. Eles são reorganizados via swizzle para a ordem SDF Y-down de Inigo Quilez (`q.corner_radii.zywx`) e limitados a `min(half_size.x, half_size.y)`.
- SDF analítico de caixa arredondada:

```glsl
float sd_rounded_box(vec2 p, vec2 b, vec4 r) {
    r.xy = (p.x > 0.0) ? r.xy : r.zw;
    r.x  = (p.y > 0.0) ? r.x  : r.y;
    vec2 q = abs(p) - b + r.x;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r.x;
}
```

- O anti-aliasing da borda externa usa `clamp(0.5 - d, 0.0, 1.0)`.
- As bordas fazem transição suave ao longo de `d + border_width`.
- O shader de quads suporta `border_widths[4]` por lado, sombra analítica via `erf` (`FLANGE_QUAD_FLAG_SHADOW`), gradientes lineares (`FLANGE_QUAD_FLAG_GRADIENT`), sublinhados ondulados senoidais (`FLANGE_QUAD_FLAG_UNDERCURL`), primitivas de anel/arco SDF (`FLANGE_QUAD_FLAG_ARC`) e conversão `sRGB -> Linear`.

## Pipeline de texto (`shaders/text.vert`, `shaders/text.frag`)

- Lê entradas `FlangeGlyph` de 48 bytes em `set = 0, binding = 0`.
- Faz amostragem do atlas de glifos `R8_UNORM` em `set = 0, binding = 1` (`cov = texture(u_atlas, v_uv).r`).
- Emite *premultiplied alpha* `vec4(v_color.rgb * a, a)` com `a = v_color.a * cov`.

## Pipelines de imagem e pós-processamento

- `image.vert` e `image.frag` — quads texturizados com máscara SDF via `corner_radii` e `clip_id`.
- `fullscreen.vert` — triângulo fullscreen procedural para passes offscreen opcionais de pós-processamento (`vk_post.c`).
- `blur_down.frag` e `blur_up.frag` — passes de downsample e upsample do Dual Kawase backdrop blur. Eles são alocados sob demanda em `src/vk/vk_post.c` apenas quando solicitados.
