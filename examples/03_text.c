#include "flange.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    FlangeConfig cfg = {
        .title = "Flange - 03 Texto (FreeType + HarfBuzz + SDF)",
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

    /* Arena única contígua na stack (quads + glyphs) */
    uint8_t arena[65536];
    uint32_t cursor = 0;

    FlangeQuad quads[3] = {
        {
            .bounds = { 80.0f, 80.0f, 640.0f, 440.0f },
            .corner_radii = { 20.0f, 20.0f, 20.0f, 20.0f },
            .border_widths = { 2.0f, 2.0f, 2.0f, 2.0f },
            .bg_color = { 0.12f, 0.15f, 0.22f, 1.0f },
            .border_color = { 0.28f, 0.36f, 0.52f, 1.0f },
        },
        {
            .bounds = { 130.0f, 380.0f, 240.0f, 56.0f },
            .corner_radii = { 999.0f, 999.0f, 999.0f, 999.0f },
            .bg_color = { 0.22f, 0.52f, 0.96f, 1.0f },
        },
        {
            .bounds = { 130.0f, 130.0f, 180.0f, 40.0f },
            .corner_radii = { 16.0f, 4.0f, 16.0f, 4.0f },
            .border_widths = { 1.5f, 1.5f, 1.5f, 1.5f },
            .bg_color = { 0.18f, 0.80f, 0.55f, 0.22f },
            .border_color = { 0.18f, 0.80f, 0.55f, 0.90f },
        },
    };

    uint32_t quad_offset = cursor;
    memcpy(arena + cursor, quads, sizeof(quads));
    cursor += (uint32_t)sizeof(quads);

    /* Alinha cursor a 16 bytes antes dos glyphs */
    cursor = (cursor + 15u) & ~15u;
    uint32_t glyph_offset = cursor;
    FlangeGlyph *glyphs = (FlangeGlyph *)(arena + glyph_offset);
    uint32_t max_glyphs = (uint32_t)((sizeof(arena) - glyph_offset) / sizeof(FlangeGlyph));
    uint32_t gcount = 0;

    FlangeColor white = { 0.95f, 0.97f, 1.00f, 1.0f };
    FlangeColor muted = { 0.72f, 0.78f, 0.88f, 1.0f };
    FlangeColor mint  = { 0.40f, 0.95f, 0.72f, 1.0f };

    gcount += flange_shape_text(ctx, "libflange 0.1", 150.0f, 158.0f, mint,
                                glyphs + gcount, max_glyphs - gcount);
    gcount += flange_shape_text(ctx, "Vulkan 1.3 + SDL3 + HarfBuzz + FreeType",
                                130.0f, 240.0f, white,
                                glyphs + gcount, max_glyphs - gcount);
    gcount += flange_shape_text(ctx, "Arena contigua, zero ponteiros, 2 draw calls!",
                                130.0f, 285.0f, muted,
                                glyphs + gcount, max_glyphs - gcount);
    gcount += flange_shape_text(ctx, "Tudo pronto!",
                                182.0f, 416.0f, white,
                                glyphs + gcount, max_glyphs - gcount);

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
