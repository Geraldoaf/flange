#include "flange.h"
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Flags espelhados de shaders/quad.vert & src/vk/vk_internal.h */
#define DEMO_QUAD_FLAG_SHADOW   (1u << 0)
#define DEMO_QUAD_FLAG_GRADIENT (1u << 1)

static uint32_t float_bits(float v) {
    uint32_t out = 0;
    memcpy(&out, &v, sizeof(out));
    return out;
}

int main(void) {
    FlangeConfig cfg = {
        .title = "Flange - 04 Images, Borders, Shadows & Clipping",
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

    /* clip_rects[0] = sentinela (sem clip); clip_id = 1 indexa clip_rects[1] */
    FlangeRect clips[2] = {
        { 0.0f, 0.0f, 0.0f, 0.0f },
        { 100.0f, 80.0f, 700.0f, 440.0f },
    };
    uint32_t clip_offset = cursor;
    memcpy(arena + cursor, clips, sizeof(clips));
    cursor += (uint32_t)sizeof(clips);
    cursor = (cursor + 15u) & ~15u;

    FlangeQuad quads[4] = {
        /* 1. Box-shadow analitica via erf */
        {
            .bounds = { 120.0f, 110.0f, 660.0f, 380.0f },
            .corner_radii = { 24.0f, 24.0f, 24.0f, 24.0f },
            .bg_color = { 0.0f, 0.0f, 0.0f, 0.55f },
            .clip_id = 0,
            .flags = DEMO_QUAD_FLAG_SHADOW,
            ._pad = { float_bits(18.0f), float_bits(2.0f) },
        },
        /* 2. Card principal com bordas individuais (top, right, bottom, left) */
        {
            .bounds = { 120.0f, 100.0f, 660.0f, 380.0f },
            .corner_radii = { 24.0f, 24.0f, 24.0f, 24.0f },
            .border_widths = { 4.0f, 1.0f, 2.0f, 6.0f },
            .bg_color = { 0.11f, 0.14f, 0.21f, 1.0f },
            .border_color = { 0.35f, 0.65f, 0.98f, 1.0f },
            .clip_id = 1,
        },
        /* 3. Gradiente linear diagonal dentro do clip */
        {
            .bounds = { 160.0f, 160.0f, 260.0f, 180.0f },
            .corner_radii = { 18.0f, 18.0f, 18.0f, 18.0f },
            .bg_color = { 0.16f, 0.56f, 0.96f, 1.0f },
            .border_color = { 0.56f, 0.24f, 0.94f, 1.0f },
            .clip_id = 1,
            .flags = DEMO_QUAD_FLAG_GRADIENT,
            ._pad = { float_bits(0.785398f), 0u }, /* 45 deg */
        },
        /* 4. Placeholder de avatar circular (pronto para flange_image_create + DRAW_IMAGES) */
        {
            .bounds = { 480.0f, 160.0f, 180.0f, 180.0f },
            .corner_radii = { 90.0f, 90.0f, 90.0f, 90.0f },
            .border_widths = { 3.0f, 3.0f, 3.0f, 3.0f },
            .bg_color = { 0.18f, 0.80f, 0.55f, 0.28f },
            .border_color = { 0.40f, 0.95f, 0.72f, 0.95f },
            .clip_id = 1,
        },
    };

    uint32_t quad_offset = cursor;
    memcpy(arena + cursor, quads, sizeof(quads));
    cursor += (uint32_t)sizeof(quads);
    cursor = (cursor + 15u) & ~15u;

    uint32_t glyph_offset = cursor;
    FlangeGlyph *glyphs = (FlangeGlyph *)(arena + glyph_offset);
    uint32_t max_glyphs = (uint32_t)((sizeof(arena) - glyph_offset) / sizeof(FlangeGlyph));
    FlangeColor white = { 0.95f, 0.97f, 1.00f, 1.0f };
    FlangeColor muted = { 0.72f, 0.78f, 0.88f, 1.0f };

    uint32_t gcount = 0;
    gcount += flange_shape_text(ctx, "Uber-Quad v2 + Clip SSBO + sRGB",
                                160.0f, 405.0f, white, glyphs + gcount, max_glyphs - gcount);
    gcount += flange_shape_text(ctx, "vk_image.c pronto para texturas RGBA8 com corner_radii SDF",
                                160.0f, 440.0f, muted, glyphs + gcount, max_glyphs - gcount);
    cursor += gcount * (uint32_t)sizeof(FlangeGlyph);

    FlangeFrameDesc frame = {
        .data = arena,
        .size = cursor,
        .quad_offset = quad_offset,
        .quad_count = 4,
        .glyph_offset = glyph_offset,
        .glyph_count = gcount,
        .clip_offset = clip_offset,
        .clip_count = 2,
    };

    flange_submit_frame(ctx, &frame);
    while (flange_wait_events(ctx)) {
        flange_submit_frame(ctx, &frame);
    }

    flange_destroy(ctx);
    return 0;
}
