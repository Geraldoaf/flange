#include "flange.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define DEMO_QUAD_FLAG_SHADOW   (1u << 0)
#define DEMO_QUAD_FLAG_GRADIENT (1u << 1)

static uint32_t float_bits(float v) {
    uint32_t out = 0;
    memcpy(&out, &v, sizeof(out));
    return out;
}

int main(void) {
    FlangeConfig cfg = {
        .title = "Flange - 05 Shaders & Post-Processing",
        .width = 900,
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

    uint8_t arena[65536];
    uint32_t cursor = 0;

    FlangeQuad quads[3] = {
        /* 1. Sombra suave atras do painel */
        {
            .bounds = { 90.0f, 95.0f, 720.0f, 410.0f },
            .corner_radii = { 28.0f, 28.0f, 28.0f, 28.0f },
            .bg_color = { 0.0f, 0.0f, 0.0f, 0.65f },
            .flags = DEMO_QUAD_FLAG_SHADOW,
            ._pad = { float_bits(22.0f), float_bits(4.0f) },
        },
        /* 2. Painel com gradiente vertical (pi/2 rad) */
        {
            .bounds = { 90.0f, 90.0f, 720.0f, 410.0f },
            .corner_radii = { 28.0f, 28.0f, 28.0f, 28.0f },
            .bg_color = { 0.14f, 0.18f, 0.28f, 1.0f },
            .border_color = { 0.07f, 0.09f, 0.15f, 1.0f },
            .flags = DEMO_QUAD_FLAG_GRADIENT,
            ._pad = { float_bits(1.570796f), 0u },
        },
        /* 3. Barra de destaque com gradiente horizontal */
        {
            .bounds = { 140.0f, 175.0f, 620.0f, 6.0f },
            .corner_radii = { 3.0f, 3.0f, 3.0f, 3.0f },
            .bg_color = { 0.25f, 0.85f, 0.72f, 1.0f },
            .border_color = { 0.45f, 0.35f, 0.98f, 1.0f },
            .flags = DEMO_QUAD_FLAG_GRADIENT,
            ._pad = { float_bits(0.0f), 0u },
        },
    };

    uint32_t quad_offset = cursor;
    memcpy(arena + cursor, quads, sizeof(quads));
    cursor += (uint32_t)sizeof(quads);
    cursor = (cursor + 15u) & ~15u;

    uint32_t glyph_offset = cursor;
    FlangeGlyph *glyphs = (FlangeGlyph *)(arena + glyph_offset);
    uint32_t max_glyphs = (uint32_t)((sizeof(arena) - glyph_offset) / sizeof(FlangeGlyph));
    FlangeColor white = { 0.96f, 0.98f, 1.00f, 1.0f };
    FlangeColor mint  = { 0.35f, 0.95f, 0.78f, 1.0f };

    uint32_t gcount = 0;
    gcount += flange_shape_text(ctx, "Offscreen Post-Processing (vk_post.c)",
                                140.0f, 150.0f, white, glyphs + gcount, max_glyphs - gcount);
    gcount += flange_shape_text(ctx, "shaders/fullscreen.vert compilado em SPIR-V",
                                140.0f, 240.0f, mint, glyphs + gcount, max_glyphs - gcount);
    gcount += flange_shape_text(ctx, "Alocacao zero ate flange_vk_post_set_shader_* ser chamado.",
                                140.0f, 290.0f, white, glyphs + gcount, max_glyphs - gcount);
    cursor += gcount * (uint32_t)sizeof(FlangeGlyph);

    FlangeFrameDesc frame = {
        .data = arena,
        .size = cursor,
        .quad_offset = quad_offset,
        .quad_count = 3,
        .glyph_offset = glyph_offset,
        .glyph_count = gcount,
    };

    flange_submit_frame(ctx, &frame);
    while (flange_wait_events(ctx)) {
        flange_submit_frame(ctx, &frame);
    }

    flange_destroy(ctx);
    return 0;
}
