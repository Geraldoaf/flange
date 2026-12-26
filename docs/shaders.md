# Shaders — `libflange`

All shaders are GLSL 450 compiled to Vulkan 1.3 SPIR-V (`glslc --target-env=vulkan1.3 -O`) by CMake into `${CMAKE_BINARY_DIR}/shaders/spv/`.

## Common Conventions

- **No vertex buffers:** Quads and glyphs are expanded procedurally from `gl_VertexIndex` (6 vertices = 2 triangles) and `gl_InstanceIndex` reading from `std430` storage buffers (`set = 0, binding = 0`).
- **Coordinate system:** Input coordinates are in pixels (origin top-left, Y-down). Vertex shaders convert to Vulkan NDC via `push_constant` `vec2 viewport_size`.
- **Blending:** Fragment shaders output **premultiplied alpha** (`vec4(rgb * a, a)`) for pipeline blend factors `ONE / ONE_MINUS_SRC_ALPHA`.
- **Clipping:** `clip_id == 0` disables clipping; non-zero indices reference the clip rectangle SSBO.

## Quad Pipeline (`shaders/quad.vert`, `shaders/quad.frag`)

- `FlangeQuad` matches the 96-byte C struct byte-for-byte.
- Corner radii are supplied in CSS order `[TL, TR, BR, BL]` and swizzled to Inigo Quilez Y-down SDF order (`q.corner_radii.zywx`), clamped to `min(half_size.x, half_size.y)`.
- Analytical rounded-box SDF:

```glsl
float sd_rounded_box(vec2 p, vec2 b, vec4 r) {
    r.xy = (p.x > 0.0) ? r.xy : r.zw;
    r.x  = (p.y > 0.0) ? r.x  : r.y;
    vec2 q = abs(p) - b + r.x;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r.x;
}
```

- Outer edge anti-aliasing uses `clamp(0.5 - d, 0.0, 1.0)`.
- Borders transition smoothly across `d + border_width`.
- The quad shader supports per-side `border_widths[4]`, analytical `erf` box-shadow (`FLANGE_QUAD_FLAG_SHADOW`), linear gradients (`FLANGE_QUAD_FLAG_GRADIENT`), sinusoidal wave underlines (`FLANGE_QUAD_FLAG_UNDERCURL`), SDF ring/arc primitives (`FLANGE_QUAD_FLAG_ARC`), and `sRGB -> Linear` conversion.

## Text Pipeline (`shaders/text.vert`, `shaders/text.frag`)

- Reads 48-byte `FlangeGlyph` entries from `set = 0, binding = 0`.
- Samples the `R8_UNORM` glyph atlas at `set = 0, binding = 1` (`cov = texture(u_atlas, v_uv).r`).
- Outputs premultiplied alpha `vec4(v_color.rgb * a, a)` with `a = v_color.a * cov`.

## Image & Post-Processing Pipelines

- `image.vert` / `image.frag`: textured quads with `corner_radii` SDF masking and `clip_id`.
- `fullscreen.vert`: procedural fullscreen triangle for optional offscreen post-processing passes (`vk_post.c`).
- `blur_down.frag` / `blur_up.frag`: Dual Kawase backdrop blur downsample and upsample passes, lazily allocated in `src/vk/vk_post.c` only when requested.
