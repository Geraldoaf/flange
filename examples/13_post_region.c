#define _POSIX_C_SOURCE 199309L
#include "flange.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static uint32_t align16(uint32_t v) {
    return (v + 15u) & ~15u;
}

int main(void) {
    FlangeConfig cfg = {
        .title = "Flange - 13 Multi-Shader por Area",
        .width = 1120,
        .height = 660,
        .max_fps = 0,
        .transparent = false,
    };

    FlangeContext *ctx = NULL;
    if (flange_create(&cfg, &ctx) != FLANGE_OK) {
        fprintf(stderr, "Erro ao criar contexto Flange\n");
        return 1;
    }

    FlangeHandle crt_eff = { 0, 0 };
    FlangeHandle wave_eff = { 0, 0 };
    if (flange_post_effect_create_file(ctx, "build/shaders/spv/post_crt_demo.frag.spv", &crt_eff) != FLANGE_OK) {
        fprintf(stderr, "Aviso: falha ao carregar post_crt_demo.frag.spv (execute da raiz do repo)\n");
    }
    if (flange_post_effect_create_file(ctx, "build/shaders/spv/post_wave_demo.frag.spv", &wave_eff) != FLANGE_OK) {
        fprintf(stderr, "Aviso: falha ao carregar post_wave_demo.frag.spv (execute da raiz do repo)\n");
    }

    double t0 = now_sec();
    uint32_t win_w = cfg.width;
    uint32_t win_h = cfg.height;
    bool running = true;

    uint8_t arena[131072];

    while (running) {
        FlangeEvent ev;
        while (flange_poll_event(ctx, &ev)) {
            if (ev.type == FLANGE_EVENT_QUIT) {
                running = false;
            } else if (ev.type == FLANGE_EVENT_RESIZED) {
                win_w = (uint32_t)ev.x;
                win_h = (uint32_t)ev.y;
            } else if (ev.type == FLANGE_EVENT_KEY_DOWN && ev.keysym == 27u /* ESC */) {
                running = false;
            }
        }
        if (!running) {
            break;
        }

        float w = (float)(win_w > 0 ? win_w : 1);
        float h = (float)(win_h > 0 ? win_h : 1);
        float sidebar_w = 220.0f;
        float header_h = 56.0f;
        float pad = 18.0f;

        float content_x = sidebar_w + pad;
        float content_y = header_h + pad;
        float content_w = w - content_x - pad;
        float content_h = h - content_y - pad;
        if (content_w < 160.0f) content_w = 160.0f;
        if (content_h < 80.0f) content_h = 80.0f;

        float gap = 16.0f;
        float panel_w = (content_w - gap) * 0.5f;
        float p1_x = content_x;
        float p2_x = content_x + panel_w + gap;

        uint32_t cursor = 0;

        FlangeQuad quads[7] = {
            /* 0: Header nitido */
            {
                .bounds = { 0.0f, 0.0f, w, header_h },
                .bg_color = { 0.11f, 0.13f, 0.18f, 1.0f },
                .border_widths = { 0.0f, 0.0f, 1.0f, 0.0f },
                .border_color = { 0.22f, 0.26f, 0.36f, 1.0f },
            },
            /* 1: Sidebar nitida */
            {
                .bounds = { 0.0f, header_h, sidebar_w, h - header_h },
                .bg_color = { 0.09f, 0.11f, 0.16f, 1.0f },
                .border_widths = { 0.0f, 1.0f, 0.0f, 0.0f },
                .border_color = { 0.20f, 0.24f, 0.33f, 1.0f },
            },
            /* 2: Painel 1 (CRT verde) */
            {
                .bounds = { p1_x, content_y, panel_w, content_h },
                .corner_radii = { 12.0f, 12.0f, 12.0f, 12.0f },
                .bg_color = { 0.04f, 0.07f, 0.08f, 1.0f },
                .border_widths = { 2.0f, 2.0f, 2.0f, 2.0f },
                .border_color = { 0.18f, 0.65f, 0.48f, 1.0f },
            },
            /* 3: Cursor no painel 1 */
            {
                .bounds = { p1_x + 24.0f, content_y + 180.0f, 14.0f, 24.0f },
                .bg_color = { 0.30f, 0.95f, 0.72f, 1.0f },
            },
            /* 4: Painel 2 (Wave ambar) */
            {
                .bounds = { p2_x, content_y, panel_w, content_h },
                .corner_radii = { 12.0f, 12.0f, 12.0f, 12.0f },
                .bg_color = { 0.08f, 0.06f, 0.04f, 1.0f },
                .border_widths = { 2.0f, 2.0f, 2.0f, 2.0f },
                .border_color = { 0.85f, 0.56f, 0.20f, 1.0f },
            },
            /* 5: Barra destaque no painel 2 */
            {
                .bounds = { p2_x + 24.0f, content_y + 180.0f, 180.0f, 22.0f },
                .corner_radii = { 6.0f, 6.0f, 6.0f, 6.0f },
                .bg_color = { 0.96f, 0.68f, 0.22f, 1.0f },
            },
            /* 6: Badge flutuante nitido por cima */
            {
                .bounds = { content_x + content_w - 230.0f, content_y + 16.0f, 212.0f, 36.0f },
                .corner_radii = { 18.0f, 18.0f, 18.0f, 18.0f },
                .bg_color = { 0.16f, 0.20f, 0.32f, 0.95f },
                .border_widths = { 1.5f, 1.5f, 1.5f, 1.5f },
                .border_color = { 0.45f, 0.70f, 1.0f, 1.0f },
            },
        };

        uint32_t quad_off = cursor;
        memcpy(arena + cursor, quads, sizeof(quads));
        cursor += (uint32_t)sizeof(quads);
        cursor = align16(cursor);

        uint32_t glyph_off = cursor;
        FlangeGlyph *glyphs = (FlangeGlyph *)(arena + glyph_off);
        uint32_t max_g = (uint32_t)((sizeof(arena) - glyph_off) / sizeof(FlangeGlyph));
        uint32_t g = 0;

        FlangeColor white = { 0.95f, 0.97f, 1.00f, 1.0f };
        FlangeColor muted = { 0.64f, 0.70f, 0.80f, 1.0f };
        FlangeColor mint  = { 0.35f, 0.96f, 0.75f, 1.0f };
        FlangeColor amber = { 0.98f, 0.74f, 0.32f, 1.0f };
        FlangeColor sky   = { 0.55f, 0.78f, 1.00f, 1.0f };

        /* UI externa (nitida) */
        uint32_t g_ui_first = g;
        g += flange_shape_text(ctx, "Flange 13 - Multi-Shader por Area (Pool Vulkan 1.3)",
                               20.0f, 36.0f, white, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "UI Sem Shader", 18.0f, header_h + 40.0f,
                               white, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "• Area 1: CRT", 18.0f, header_h + 78.0f,
                               mint, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "• Area 2: Wave", 18.0f, header_h + 110.0f,
                               amber, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "• Sidebar nitida", 18.0f, header_h + 142.0f,
                               muted, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "• ESC para sair", 18.0f, header_h + 190.0f,
                               muted, glyphs + g, max_g - g);
        uint32_t g_ui_count = g - g_ui_first;

        /* Painel 1 (CRT) */
        uint32_t g_p1_first = g;
        g += flange_shape_text(ctx, "Regiao 1: post_crt_demo.frag", p1_x + 24.0f, content_y + 56.0f,
                               mint, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "Scanlines + aberacao cromatica", p1_x + 24.0f, content_y + 98.0f,
                               white, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "Target offscreen proprio [0]", p1_x + 24.0f, content_y + 134.0f,
                               muted, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "  _  terminal@crt", p1_x + 36.0f, content_y + 200.0f,
                               mint, glyphs + g, max_g - g);
        uint32_t g_p1_count = g - g_p1_first;

        /* Painel 2 (Wave) */
        uint32_t g_p2_first = g;
        g += flange_shape_text(ctx, "Regiao 2: post_wave_demo.frag", p2_x + 24.0f, content_y + 56.0f,
                               amber, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "Onda horizontal + tom ambar", p2_x + 24.0f, content_y + 98.0f,
                               white, glyphs + g, max_g - g);
        g += flange_shape_text(ctx, "Target offscreen proprio [1]", p2_x + 24.0f, content_y + 134.0f,
                               muted, glyphs + g, max_g - g);
        uint32_t g_p2_count = g - g_p2_first;

        /* Badge flutuante por cima */
        uint32_t g_top_first = g;
        g += flange_shape_text(ctx, "Overlay Nitido", content_x + content_w - 196.0f, content_y + 40.0f,
                               sky, glyphs + g, max_g - g);
        uint32_t g_top_count = g - g_top_first;

        cursor += g * (uint32_t)sizeof(FlangeGlyph);

        FlangeDrawCmd cmds[] = {
            /* Fora das regioes (atras) */
            { .kind = FLANGE_DRAW_CMD_QUADS,  .first = 0, .count = 2 },
            { .kind = FLANGE_DRAW_CMD_GLYPHS, .first = g_ui_first, .count = g_ui_count },

            /* Regiao 1: shader CRT */
            { .kind = FLANGE_DRAW_CMD_POST_REGION_BEGIN,
              .image_handle = crt_eff,
              .bounds = { p1_x, content_y, panel_w, content_h } },
            { .kind = FLANGE_DRAW_CMD_QUADS,  .first = 2, .count = 2 },
            { .kind = FLANGE_DRAW_CMD_GLYPHS, .first = g_p1_first, .count = g_p1_count },
            { .kind = FLANGE_DRAW_CMD_POST_REGION_END },

            /* Regiao 2: shader Wave */
            { .kind = FLANGE_DRAW_CMD_POST_REGION_BEGIN,
              .image_handle = wave_eff,
              .bounds = { p2_x, content_y, panel_w, content_h } },
            { .kind = FLANGE_DRAW_CMD_QUADS,  .first = 4, .count = 2 },
            { .kind = FLANGE_DRAW_CMD_GLYPHS, .first = g_p2_first, .count = g_p2_count },
            { .kind = FLANGE_DRAW_CMD_POST_REGION_END },

            /* Overlay nitido por cima */
            { .kind = FLANGE_DRAW_CMD_QUADS,  .first = 6, .count = 1 },
            { .kind = FLANGE_DRAW_CMD_GLYPHS, .first = g_top_first, .count = g_top_count },
        };

        FlangeFrameDesc frame = {
            .data = arena,
            .size = cursor,
            .quad_offset = quad_off,
            .quad_count = 7,
            .glyph_offset = glyph_off,
            .glyph_count = g,
        };

        float t = (float)(now_sec() - t0);
        flange_submit_frame_ordered(ctx, &frame, cmds,
                                    (uint32_t)(sizeof(cmds) / sizeof(cmds[0])), t);
        flange_request_redraw(ctx);
        if (!flange_wait_events(ctx)) {
            break;
        }
    }

    flange_post_effect_destroy(ctx, crt_eff);
    flange_post_effect_destroy(ctx, wave_eff);
    flange_destroy(ctx);
    return 0;
}
