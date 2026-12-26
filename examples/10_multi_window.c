#include "flange.h"
#include "flange_events.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint32_t pack_scene(uint8_t *arena, size_t cap,
                           const FlangeQuad *quads, uint32_t qcount,
                           const FlangeGlyph *glyphs, uint32_t gcount,
                           FlangeFrameDesc *out_frame) {
    uint32_t cursor = 0;
    uint32_t quad_off = cursor;
    size_t qb = (size_t)qcount * sizeof(FlangeQuad);
    if (cursor + qb <= cap && qcount > 0) {
        memcpy(arena + cursor, quads, qb);
        cursor += (uint32_t)qb;
        cursor = (cursor + 15u) & ~15u;
    }
    uint32_t glyph_off = cursor;
    size_t gb = (size_t)gcount * sizeof(FlangeGlyph);
    if (cursor + gb <= cap && gcount > 0) {
        memcpy(arena + cursor, glyphs, gb);
        cursor += (uint32_t)gb;
        cursor = (cursor + 15u) & ~15u;
    }
    *out_frame = (FlangeFrameDesc){
        .data         = arena,
        .size         = cursor,
        .quad_offset  = quad_off,
        .quad_count   = qcount,
        .glyph_offset = glyph_off,
        .glyph_count  = gcount,
    };
    return cursor;
}

int main(void) {
    flange_set_app_metadata("Flange Multi-Window", "0.2.0", "org.flange.multi_window");

    FlangeConfig cfg1 = {
        .title       = "libflange — Primary Window (1/2)",
        .width       = 640,
        .height      = 400,
        .max_fps     = 0,
        .transparent = false,
    };
    FlangeContext *ctx = NULL;
    if (flange_create(&cfg1, &ctx) != FLANGE_OK) {
        fprintf(stderr, "flange_create failed\n");
        return 1;
    }

    FlangeConfig cfg2 = {
        .title       = "libflange — Secondary Window (2/2)",
        .width       = 520,
        .height      = 320,
        .max_fps     = 0,
        .transparent = false,
    };
    FlangeWindow *win2 = NULL;
    if (flange_window_create(ctx, &cfg2, &win2) != FLANGE_OK) {
        fprintf(stderr, "flange_window_create failed\n");
        flange_destroy(ctx);
        return 1;
    }

    uint32_t win2_id = flange_window_id(win2);
    uint8_t arena1[32768];
    uint8_t arena2[32768];
    FlangeGlyph g1[256];
    FlangeGlyph g2[256];
    FlangeColor white = { 0.95f, 0.97f, 1.0f, 1.0f };
    FlangeColor muted = { 0.70f, 0.76f, 0.86f, 1.0f };

    FlangeQuad q1 = {
        .bounds        = { 36.0f, 36.0f, 568.0f, 328.0f },
        .corner_radii  = { 16.0f, 16.0f, 16.0f, 16.0f },
        .border_widths = { 1.5f, 1.5f, 1.5f, 1.5f },
        .bg_color      = { 0.11f, 0.14f, 0.21f, 1.0f },
        .border_color  = { 0.28f, 0.62f, 0.98f, 1.0f },
    };
    uint32_t n1 = 0;
    n1 += flange_shape_text(ctx, "Primary Window (shared VkDevice)", 64.0f, 110.0f, white, g1 + n1, 256 - n1);
    n1 += flange_shape_text(ctx, "Close Window 2 first — this stays alive!", 64.0f, 152.0f, muted, g1 + n1, 256 - n1);
    FlangeFrameDesc f1 = {0};
    pack_scene(arena1, sizeof(arena1), &q1, 1, g1, n1, &f1);

    FlangeQuad q2 = {
        .bounds        = { 32.0f, 32.0f, 456.0f, 256.0f },
        .corner_radii  = { 16.0f, 16.0f, 16.0f, 16.0f },
        .border_widths = { 1.5f, 1.5f, 1.5f, 1.5f },
        .bg_color      = { 0.13f, 0.12f, 0.20f, 1.0f },
        .border_color  = { 0.62f, 0.42f, 0.98f, 1.0f },
    };
    uint32_t n2 = 0;
    n2 += flange_shape_text(ctx, "Secondary FlangeWindow*", 60.0f, 108.0f, white, g2 + n2, 256 - n2);
    n2 += flange_shape_text(ctx, "Shares glyph atlas & pipelines.", 60.0f, 150.0f, muted, g2 + n2, 256 - n2);
    FlangeFrameDesc f2 = {0};
    pack_scene(arena2, sizeof(arena2), &q2, 1, g2, n2, &f2);

    flange_submit_frame(ctx, &f1);
    flange_window_submit_frame(win2, &f2);

    bool running = true;
    while (running && flange_wait_events(ctx)) {
        FlangeEvent ev;
        while (flange_poll_event(ctx, &ev)) {
            if (ev.type == FLANGE_EVENT_QUIT) {
                if (win2 && ev.window_id == win2_id) {
                    flange_window_destroy(win2);
                    win2 = NULL;
                    win2_id = 0;
                } else {
                    running = false;
                }
            }
        }
        if (running) {
            flange_submit_frame(ctx, &f1);
            if (win2) {
                flange_window_submit_frame(win2, &f2);
            }
        }
    }

    if (win2) {
        flange_window_destroy(win2);
    }
    flange_destroy(ctx);
    return 0;
}
