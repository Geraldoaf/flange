#include "flange.h"
#include <stdio.h>

int main(void) {
    FlangeConfig cfg = {
        .title = "Flange - 02 Uber-Quads SDF",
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

    /* Arena contígua na stack: zero alocações por frame */
    FlangeQuad quads[3] = {
        /* 1. Card escuro com borda e cantos arredondados */
        {
            .bounds = { 80.0f, 80.0f, 640.0f, 440.0f },
            .corner_radii = { 20.0f, 20.0f, 20.0f, 20.0f },
            .border_widths = { 2.0f, 2.0f, 2.0f, 2.0f },
            .bg_color = { 0.12f, 0.15f, 0.22f, 1.0f },
            .border_color = { 0.28f, 0.36f, 0.52f, 1.0f },
        },
        /* 2. Botão pílula azul */
        {
            .bounds = { 130.0f, 380.0f, 220.0f, 56.0f },
            .corner_radii = { 999.0f, 999.0f, 999.0f, 999.0f },
            .border_widths = { 0.0f, 0.0f, 0.0f, 0.0f },
            .bg_color = { 0.22f, 0.52f, 0.96f, 1.0f },
            .border_color = { 0.0f, 0.0f, 0.0f, 0.0f },
        },
        /* 3. Badge com cantos mistos e transparência */
        {
            .bounds = { 130.0f, 140.0f, 160.0f, 44.0f },
            .corner_radii = { 16.0f, 4.0f, 16.0f, 4.0f },
            .border_widths = { 1.5f, 1.5f, 1.5f, 1.5f },
            .bg_color = { 0.18f, 0.80f, 0.55f, 0.22f },
            .border_color = { 0.18f, 0.80f, 0.55f, 0.90f },
        },
    };

    FlangeFrameDesc frame = {
        .data = quads,
        .size = (uint32_t)sizeof(quads),
        .quad_offset = 0,
        .quad_count = 3,
        .clip_offset = 0,
        .clip_count = 0,
    };

    flange_submit_frame(ctx, &frame);
    while (flange_wait_events(ctx)) {
        flange_submit_frame(ctx, &frame);
    }

    flange_destroy(ctx);
    return 0;
}
