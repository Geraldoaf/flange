#define _POSIX_C_SOURCE 200809L

#include "flange.h"
#include "flange_events.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_QUADS_CAP   512u
#define MAX_GLYPHS_CAP  4096u
#define MAX_CMDS_CAP    8u
#define ARENA_CAPACITY  (512u * 1024u)
#define HISTORY_LEN     96u
#define KEY_R           0x72u /* 'r' */
#define KEY_ESCAPE      0x1Bu

typedef struct {
    FlangeQuad    quads[MAX_QUADS_CAP];
    uint32_t      quad_count;
    FlangeGlyph   glyphs[MAX_GLYPHS_CAP];
    uint32_t      glyph_count;
    FlangeDrawCmd cmds[MAX_CMDS_CAP];
    uint32_t      cmd_count;
} FrameBuilder;

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void push_quad(FrameBuilder *fb, FlangeQuad q) {
    if (fb->quad_count < MAX_QUADS_CAP) {
        fb->quads[fb->quad_count++] = q;
    }
}

static uint32_t push_text(FrameBuilder *fb, FlangeContext *ctx, FlangeHandle font,
                          const char *utf8, float x, float baseline_y, FlangeColor color) {
    if (!utf8 || !utf8[0] || fb->glyph_count >= MAX_GLYPHS_CAP) {
        return 0;
    }
    uint32_t avail = MAX_GLYPHS_CAP - fb->glyph_count;
    uint32_t n = flange_shape_text_font(ctx, font, utf8, x, baseline_y, color,
                                        fb->glyphs + fb->glyph_count, avail);
    fb->glyph_count += n;
    return n;
}

int main(void) {
    flange_set_app_metadata("Flange Smooth Resize", "0.2.0", "org.flange.smooth_resize");

    FlangeConfig cfg = {
        .title       = "Flange - 12 Smooth Resize (oldSwapchain + maintenance1)",
        .width       = 960,
        .height      = 640,
        .max_fps     = 0,
        .transparent = false,
    };

    FlangeContext *ctx = NULL;
    FlangeResult res = flange_create(&cfg, &ctx);
    if (res != FLANGE_OK) {
        fprintf(stderr, "flange: erro ao criar contexto: %d\n", res);
        return 1;
    }

    FlangeHandle font_primary = flange_font_primary(ctx);
    FlangeHandle font_title = font_primary;
    FlangeHandle font_ui = font_primary;
    FlangeHandle font_mono = font_primary;
    if (flange_font_load_family(ctx, "sans-serif", 19, 1.0f, &font_title) != FLANGE_OK) {
        font_title = font_primary;
    }
    if (flange_font_load_family(ctx, "sans-serif", 14, 1.0f, &font_ui) != FLANGE_OK) {
        font_ui = font_primary;
    }
    if (flange_font_load_family(ctx, "monospace", 12, 1.0f, &font_mono) != FLANGE_OK) {
        font_mono = font_primary;
    }

    FrameBuilder *fb = calloc(1, sizeof(*fb));
    uint8_t *frame_arena = calloc(1, ARENA_CAPACITY);
    if (!fb || !frame_arena) {
        free(fb);
        free(frame_arena);
        flange_destroy(ctx);
        return 1;
    }

    float win_w = (float)cfg.width;
    float win_h = (float)cfg.height;
    float display_scale = 1.0f;
    uint32_t resize_count = 0;

    float history[HISTORY_LEN];
    memset(history, 0, sizeof(history));
    uint32_t hist_head = 0;
    double frame_ms = 0.0;
    double avg_ms = 0.0;
    double peak_ms = 0.0;

    double start_t = now_sec();
    double prev_t = start_t;
    bool running = true;

    const FlangeColor col_bg      = { 0.07f, 0.09f, 0.13f, 1.0f };
    const FlangeColor col_panel   = { 0.11f, 0.14f, 0.20f, 1.0f };
    const FlangeColor col_card    = { 0.14f, 0.18f, 0.26f, 1.0f };
    const FlangeColor col_border  = { 0.24f, 0.30f, 0.42f, 1.0f };
    const FlangeColor col_text    = { 0.92f, 0.95f, 0.99f, 1.0f };
    const FlangeColor col_muted   = { 0.62f, 0.69f, 0.80f, 1.0f };
    const FlangeColor col_green   = { 0.22f, 0.82f, 0.52f, 1.0f };
    const FlangeColor col_yellow  = { 0.96f, 0.76f, 0.24f, 1.0f };
    const FlangeColor col_red     = { 0.94f, 0.34f, 0.38f, 1.0f };
    const FlangeColor col_accent  = { 0.32f, 0.62f, 0.98f, 1.0f };

    const FlangeColor card_accents[6] = {
        { 0.32f, 0.62f, 0.98f, 1.0f },
        { 0.22f, 0.82f, 0.52f, 1.0f },
        { 0.96f, 0.76f, 0.24f, 1.0f },
        { 0.76f, 0.46f, 0.98f, 1.0f },
        { 0.24f, 0.80f, 0.86f, 1.0f },
        { 0.94f, 0.44f, 0.54f, 1.0f },
    };

    const char *card_titles[6] = {
        "oldSwapchain",
        "Present Fences",
        "Zero WaitIdle",
        "Resize Coalescing",
        "Deferred Cleanup",
        "Wayland Smooth",
    };

    const char *card_descs[6] = {
        "Aposenta swapchain antigo sem travar",
        "VK_EXT_swapchain_maintenance1",
        "Sem vkDeviceWaitIdle no arraste",
        "Agrupa eventos RESIZED na fila",
        "Destroi views/sems apos fence",
        "Animacao continua durante resize",
    };

    printf("12_smooth_resize: arraste as bordas da janela | [R] zerar pico | [Esc] sair\n");

    bool first_frame = true;
    while (running && (first_frame || flange_wait_events(ctx))) {
        first_frame = false;
        FlangeEvent ev;
        while (flange_poll_event(ctx, &ev)) {
            if (ev.type == FLANGE_EVENT_QUIT) {
                running = false;
                break;
            } else if (ev.type == FLANGE_EVENT_RESIZED) {
                if (ev.x > 0.0f && ev.y > 0.0f) {
                    win_w = ev.x;
                    win_h = ev.y;
                }
                if (ev.scale > 0.0f) {
                    display_scale = ev.scale;
                }
                resize_count++;
            } else if (ev.type == FLANGE_EVENT_KEY_DOWN) {
                if (ev.keysym == KEY_ESCAPE) {
                    running = false;
                    break;
                } else if (ev.keysym == KEY_R || ev.keysym == 'R') {
                    peak_ms = 0.0;
                }
            }
        }
        if (!running) {
            break;
        }

        double t_now = now_sec();
        double dt = t_now - prev_t;
        prev_t = t_now;
        double elapsed = t_now - start_t;

        frame_ms = dt * 1000.0;
        if (avg_ms <= 0.0) {
            avg_ms = frame_ms;
        } else {
            avg_ms = avg_ms * 0.92 + frame_ms * 0.08;
        }
        if (frame_ms > peak_ms && elapsed > 0.25) {
            peak_ms = frame_ms;
        }
        history[hist_head] = (float)frame_ms;
        hist_head = (hist_head + 1u) % HISTORY_LEN;

        memset(fb, 0, sizeof(*fb));

        float pad = 18.0f;
        float header_h = 84.0f;
        float chart_h = fmaxf(88.0f, fminf(130.0f, win_h * 0.22f));

        /* Fundo */
        push_quad(fb, (FlangeQuad){
            .bounds = { 0.0f, 0.0f, win_w, win_h },
            .bg_color = col_bg,
        });

        /* Header */
        FlangeRect header = { pad, pad, fmaxf(120.0f, win_w - pad * 2.0f), header_h };
        push_quad(fb, (FlangeQuad){
            .bounds = header,
            .corner_radii = { 12.0f, 12.0f, 12.0f, 12.0f },
            .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
            .bg_color = col_panel,
            .border_color = col_border,
        });

        /* Barra animada continua no header para evidenciar qualquer travamento */
        float bar_track_x = header.x + 18.0f;
        float bar_track_y = header.y + header.h - 16.0f;
        float bar_track_w = fmaxf(80.0f, header.w - 36.0f);
        push_quad(fb, (FlangeQuad){
            .bounds = { bar_track_x, bar_track_y, bar_track_w, 6.0f },
            .corner_radii = { 3.0f, 3.0f, 3.0f, 3.0f },
            .bg_color = { 0.20f, 0.25f, 0.35f, 1.0f },
        });
        float knob_w = fminf(120.0f, bar_track_w * 0.25f);
        float phase = 0.5f + 0.5f * sinf((float)elapsed * 2.5f);
        push_quad(fb, (FlangeQuad){
            .bounds = { bar_track_x + (bar_track_w - knob_w) * phase, bar_track_y, knob_w, 6.0f },
            .corner_radii = { 3.0f, 3.0f, 3.0f, 3.0f },
            .bg_color = col_accent,
        });

        /* Grade responsiva de cards */
        float grid_y = header.y + header.h + 14.0f;
        float chart_y = fmaxf(grid_y + 90.0f, win_h - pad - chart_h);
        float grid_h = fmaxf(80.0f, chart_y - grid_y - 14.0f);
        float grid_w = fmaxf(120.0f, win_w - pad * 2.0f);

        int cols = (win_w < 700.0f) ? 2 : 3;
        int rows = (6 + cols - 1) / cols;
        float gap = 12.0f;
        float card_w = fmaxf(60.0f, (grid_w - gap * (float)(cols - 1)) / (float)cols);
        float card_h = fmaxf(44.0f, (grid_h - gap * (float)(rows - 1)) / (float)rows);

        for (int i = 0; i < 6; i++) {
            int r = i / cols;
            int c = i % cols;
            float cx = pad + (float)c * (card_w + gap);
            float cy = grid_y + (float)r * (card_h + gap);

            push_quad(fb, (FlangeQuad){
                .bounds = { cx, cy, card_w, card_h },
                .corner_radii = { 10.0f, 10.0f, 10.0f, 10.0f },
                .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
                .bg_color = col_card,
                .border_color = col_border,
            });

            /* Strip animado superior do card */
            float strip_phase = 0.5f + 0.5f * sinf((float)elapsed * 2.0f + (float)i * 0.9f);
            float strip_w = fmaxf(24.0f, (card_w - 24.0f) * (0.25f + 0.75f * strip_phase));
            push_quad(fb, (FlangeQuad){
                .bounds = { cx + 12.0f, cy + 12.0f, strip_w, 4.0f },
                .corner_radii = { 2.0f, 2.0f, 2.0f, 2.0f },
                .bg_color = card_accents[i],
            });
        }

        /* Painel do sparkline de frame times */
        FlangeRect chart = { pad, chart_y, grid_w, chart_h };
        push_quad(fb, (FlangeQuad){
            .bounds = chart,
            .corner_radii = { 12.0f, 12.0f, 12.0f, 12.0f },
            .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
            .bg_color = col_panel,
            .border_color = col_border,
        });

        float bars_x = chart.x + 14.0f;
        float bars_y = chart.y + 30.0f;
        float bars_w = fmaxf(60.0f, chart.w - 28.0f);
        float bars_h = fmaxf(24.0f, chart.h - 42.0f);
        float bar_step = bars_w / (float)HISTORY_LEN;
        float bar_w = fmaxf(1.5f, bar_step - 1.5f);

        for (uint32_t i = 0; i < HISTORY_LEN; i++) {
            float ms = history[(hist_head + i) % HISTORY_LEN];
            float norm = ms / 50.0f;
            if (norm > 1.0f) norm = 1.0f;
            if (norm < 0.04f) norm = 0.04f;
            float bh = bars_h * norm;
            FlangeColor bc = (ms >= 33.0f) ? col_red : ((ms >= 20.0f) ? col_yellow : col_green);
            push_quad(fb, (FlangeQuad){
                .bounds = { bars_x + (float)i * bar_step, bars_y + bars_h - bh, bar_w, bh },
                .corner_radii = { 1.5f, 1.5f, 1.5f, 1.5f },
                .bg_color = bc,
            });
        }

        fb->cmds[fb->cmd_count++] = (FlangeDrawCmd){
            .kind = FLANGE_DRAW_CMD_QUADS,
            .first = 0,
            .count = fb->quad_count,
        };

        /* Textos */
        push_text(fb, ctx, font_title, "Smooth Swapchain Resize",
                  header.x + 18.0f, header.y + 30.0f, col_text);

        char stats[192];
        snprintf(stats, sizeof(stats),
                 "Janela: %.0fx%.0f @ %.2fx   |   Resizes (coalescidos): %u   |   Frame: %.1f ms (avg %.1f / pico %.1f ms)",
                 win_w, win_h, display_scale, resize_count, frame_ms, avg_ms, peak_ms);
        push_text(fb, ctx, font_ui, stats,
                  header.x + 18.0f, header.y + 54.0f, col_muted);

        for (int i = 0; i < 6; i++) {
            int r = i / cols;
            int c = i % cols;
            float cx = pad + (float)c * (card_w + gap);
            float cy = grid_y + (float)r * (card_h + gap);
            push_text(fb, ctx, font_ui, card_titles[i], cx + 12.0f, cy + 36.0f, col_text);
            if (card_h >= 72.0f && card_w >= 170.0f) {
                push_text(fb, ctx, font_mono, card_descs[i], cx + 12.0f, cy + 56.0f, col_muted);
            }
        }

        push_text(fb, ctx, font_mono,
                  "Frame Time (ultimos 96 frames)   |   Arraste as bordas da janela   |   [R] Zerar pico   |   [Esc] Sair",
                  chart.x + 14.0f, chart.y + 20.0f, col_muted);

        fb->cmds[fb->cmd_count++] = (FlangeDrawCmd){
            .kind = FLANGE_DRAW_CMD_GLYPHS,
            .first = 0,
            .count = fb->glyph_count,
        };

        uint32_t cursor = 0;
        uint32_t quad_offset = cursor;
        if (fb->quad_count > 0) {
            size_t bytes = (size_t)fb->quad_count * sizeof(FlangeQuad);
            memcpy(frame_arena + cursor, fb->quads, bytes);
            cursor += (uint32_t)bytes;
            cursor = (cursor + 15u) & ~15u;
        }
        uint32_t glyph_offset = cursor;
        if (fb->glyph_count > 0) {
            size_t bytes = (size_t)fb->glyph_count * sizeof(FlangeGlyph);
            memcpy(frame_arena + cursor, fb->glyphs, bytes);
            cursor += (uint32_t)bytes;
            cursor = (cursor + 15u) & ~15u;
        }

        FlangeFrameDesc frame = {
            .data         = frame_arena,
            .size         = cursor,
            .quad_offset  = quad_offset,
            .quad_count   = fb->quad_count,
            .glyph_offset = glyph_offset,
            .glyph_count  = fb->glyph_count,
        };
        flange_submit_frame_ordered(ctx, &frame, fb->cmds, fb->cmd_count, (float)elapsed);
        flange_request_redraw(ctx);
    }

    free(fb);
    free(frame_arena);
    flange_destroy(ctx);
    return 0;
}
