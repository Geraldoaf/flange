#include "flange.h"
#include "flange_events.h"
#include <stdio.h>
#include <string.h>

#define TITLEBAR_H    40.0f
#define RESIZE_BORDER 6
#define CORNER_R      12.0f
#define MAX_QUADS     32u
#define MAX_GLYPHS    1024u

typedef struct {
    float      win_w;
    float      win_h;
    float      mouse_x;
    float      mouse_y;
    bool       blur_enabled;
    bool       running;
    FlangeRect btn_min;
    FlangeRect btn_max;
    FlangeRect btn_close;
} BlurApp;

typedef struct {
    FlangeQuad  quads[MAX_QUADS];
    FlangeGlyph glyphs[MAX_GLYPHS];
} BlurArena;

static bool pt_in(float px, float py, FlangeRect r) {
    return px >= r.x && px <= r.x + r.w && py >= r.y && py <= r.y + r.h;
}

static void update_layout(BlurApp *app) {
    float bw = 42.0f;
    float bh = TITLEBAR_H;
    app->btn_close = (FlangeRect){ app->win_w - bw,        0.0f, bw, bh };
    app->btn_max   = (FlangeRect){ app->win_w - bw * 2.0f, 0.0f, bw, bh };
    app->btn_min   = (FlangeRect){ app->win_w - bw * 3.0f, 0.0f, bw, bh };
}

static FlangeHitTestResult on_hit_test(int x, int y, void *userdata) {
    const BlurApp *app = (const BlurApp *)userdata;
    if (!app) {
        return FLANGE_HIT_NORMAL;
    }

    int w = (int)app->win_w;
    int h = (int)app->win_h;
    int b = RESIZE_BORDER;

    bool left   = (x >= 0 && x < b);
    bool right  = (x >= w - b && x < w);
    bool top    = (y >= 0 && y < b);
    bool bottom = (y >= h - b && y < h);

    if (top && left)     return FLANGE_HIT_RESIZE_TOPLEFT;
    if (top && right)    return FLANGE_HIT_RESIZE_TOPRIGHT;
    if (bottom && left)  return FLANGE_HIT_RESIZE_BOTTOMLEFT;
    if (bottom && right) return FLANGE_HIT_RESIZE_BOTTOMRIGHT;
    if (top)             return FLANGE_HIT_RESIZE_TOP;
    if (bottom)          return FLANGE_HIT_RESIZE_BOTTOM;
    if (left)            return FLANGE_HIT_RESIZE_LEFT;
    if (right)           return FLANGE_HIT_RESIZE_RIGHT;

    if (y >= 0 && (float)y < TITLEBAR_H) {
        float fx = (float)x;
        float fy = (float)y;
        if (pt_in(fx, fy, app->btn_min) ||
            pt_in(fx, fy, app->btn_max) ||
            pt_in(fx, fy, app->btn_close)) {
            return FLANGE_HIT_NORMAL;
        }
        return FLANGE_HIT_DRAGGABLE;
    }

    return FLANGE_HIT_NORMAL;
}

static uint32_t emit_text_centered(FlangeContext *ctx, FlangeHandle font,
                                   const char *text, FlangeRect box,
                                   FlangeColor color,
                                   FlangeGlyph *dst, uint32_t max_glyphs) {
    float tw = 0.0f, th = 0.0f;
    flange_measure_text(ctx, font, text, &tw, &th);
    float tx = box.x + (box.w - tw) * 0.5f;
    float ty = box.y + (box.h + th * 0.35f) * 0.5f;
    return flange_shape_text_font(ctx, font, text, tx, ty, color, dst, max_glyphs);
}

int main(void) {
    FlangeConfig cfg = {
        .title = "Flange - 11 Backdrop Blur (CSD)",
        .width = 680,
        .height = 440,
        .max_fps = 0,
        .transparent = true,
        .borderless = true,
    };

    FlangeContext *ctx = NULL;
    FlangeResult res = flange_create(&cfg, &ctx);
    if (res != FLANGE_OK) {
        fprintf(stderr, "Erro ao criar contexto: %d\n", res);
        return 1;
    }

    BlurApp app = {
        .win_w = (float)cfg.width,
        .win_h = (float)cfg.height,
        .blur_enabled = true,
        .running = true,
    };
    update_layout(&app);
    flange_window_set_min_size(ctx, 360, 220);
    flange_set_window_hit_test(ctx, on_hit_test, &app);

    bool ok = flange_window_set_backdrop_blur(ctx, app.blur_enabled);
    printf("Backdrop blur %s: %s\n",
           app.blur_enabled ? "ON" : "OFF",
           ok ? "aceito pelo compositor" : "nao suportado");
    printf("Arraste a titlebar para mover, bordas para redimensionar, Espaco alterna blur, Esc sai.\n");

    FlangeHandle font = flange_font_primary(ctx);
    BlurArena arena;

    while (app.running) {
        FlangeEvent ev;
        while (flange_poll_event(ctx, &ev)) {
            if (ev.type == FLANGE_EVENT_QUIT) {
                app.running = false;
            } else if (ev.type == FLANGE_EVENT_RESIZED) {
                app.win_w = ev.x;
                app.win_h = ev.y;
                update_layout(&app);
            } else if (ev.type == FLANGE_EVENT_MOUSE_MOTION) {
                app.mouse_x = ev.x;
                app.mouse_y = ev.y;
            } else if (ev.type == FLANGE_EVENT_MOUSE_DOWN && ev.button == 1) {
                if (pt_in(ev.x, ev.y, app.btn_close)) {
                    app.running = false;
                } else if (pt_in(ev.x, ev.y, app.btn_max)) {
                    flange_window_toggle_maximize(ctx);
                } else if (pt_in(ev.x, ev.y, app.btn_min)) {
                    flange_window_minimize(ctx);
                }
            } else if (ev.type == FLANGE_EVENT_KEY_DOWN) {
                if (ev.keysym == 27u) { /* Escape */
                    app.running = false;
                } else if (ev.keysym == ' ') {
                    app.blur_enabled = !app.blur_enabled;
                    bool applied = flange_window_set_backdrop_blur(ctx, app.blur_enabled);
                    printf("Backdrop blur %s (%s)\n",
                           app.blur_enabled ? "ON" : "OFF",
                           applied ? "OK" : "nao suportado");
                }
            }
        }
        if (!app.running) {
            break;
        }

        memset(&arena, 0, sizeof(arena));
        uint32_t qcount = 0;
        uint32_t gcount = 0;

        /* 1. Moldura/corpo principal translucido com cantos arredondados */
        arena.quads[qcount++] = (FlangeQuad){
            .bounds = { 0.0f, 0.0f, app.win_w, app.win_h },
            .corner_radii = { CORNER_R, CORNER_R, CORNER_R, CORNER_R },
            .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
            .bg_color = { 0.08f, 0.09f, 0.12f, 0.45f },
            .border_color = { 1.0f, 1.0f, 1.0f, 0.20f },
        };

        /* 2. Titlebar CSD translucida (cantos superiores arredondados) */
        arena.quads[qcount++] = (FlangeQuad){
            .bounds = { 0.0f, 0.0f, app.win_w, TITLEBAR_H },
            .corner_radii = { CORNER_R, CORNER_R, 0.0f, 0.0f },
            .border_widths = { 0.0f, 0.0f, 1.0f, 0.0f },
            .bg_color = { 0.12f, 0.14f, 0.18f, 0.35f },
            .border_color = { 1.0f, 1.0f, 1.0f, 0.14f },
        };

        /* 3. Botoes da titlebar com hover */
        bool hover_min   = pt_in(app.mouse_x, app.mouse_y, app.btn_min);
        bool hover_max   = pt_in(app.mouse_x, app.mouse_y, app.btn_max);
        bool hover_close = pt_in(app.mouse_x, app.mouse_y, app.btn_close);

        if (hover_min) {
            arena.quads[qcount++] = (FlangeQuad){
                .bounds = app.btn_min,
                .bg_color = { 1.0f, 1.0f, 1.0f, 0.14f },
            };
        }
        if (hover_max) {
            arena.quads[qcount++] = (FlangeQuad){
                .bounds = app.btn_max,
                .bg_color = { 1.0f, 1.0f, 1.0f, 0.14f },
            };
        }
        if (hover_close) {
            arena.quads[qcount++] = (FlangeQuad){
                .bounds = app.btn_close,
                .corner_radii = { 0.0f, CORNER_R, 0.0f, 0.0f },
                .bg_color = { 0.85f, 0.22f, 0.26f, 0.78f },
            };
        }

        /* Textos */
        const FlangeColor fg = { 0.96f, 0.97f, 0.99f, 1.0f };
        const FlangeColor fg_dim = { 0.82f, 0.86f, 0.92f, 0.88f };

        float title_ascent = 0.0f, title_descent = 0.0f, title_lh = 0.0f;
        flange_font_metrics(ctx, font, &title_ascent, &title_descent, &title_lh);
        float title_by = (TITLEBAR_H + title_ascent + title_descent) * 0.5f;
        gcount += flange_shape_text_font(ctx, font, "Flange - Backdrop Blur (CSD)",
                                         16.0f, title_by, fg,
                                         arena.glyphs + gcount, MAX_GLYPHS - gcount);

        gcount += emit_text_centered(ctx, font, "_", app.btn_min, fg_dim,
                                     arena.glyphs + gcount, MAX_GLYPHS - gcount);
        gcount += emit_text_centered(ctx, font, "[]", app.btn_max, fg_dim,
                                     arena.glyphs + gcount, MAX_GLYPHS - gcount);
        gcount += emit_text_centered(ctx, font, "X", app.btn_close, fg,
                                     arena.glyphs + gcount, MAX_GLYPHS - gcount);

        FlangeRect body = { 0.0f, TITLEBAR_H, app.win_w, app.win_h - TITLEBAR_H };
        const char *status = app.blur_enabled
            ? "Backdrop Blur: ON   [Espaco] alternar  [Esc] sair"
            : "Backdrop Blur: OFF  [Espaco] alternar  [Esc] sair";
        gcount += emit_text_centered(ctx, font, status, body, fg,
                                     arena.glyphs + gcount, MAX_GLYPHS - gcount);

        FlangeFrameDesc frame = {
            .data = &arena,
            .size = (uint32_t)sizeof(arena),
            .quad_offset = 0,
            .quad_count = qcount,
            .glyph_offset = (uint32_t)sizeof(arena.quads),
            .glyph_count = gcount,
        };
        flange_submit_frame(ctx, &frame);

        if (!flange_wait_events(ctx)) {
            break;
        }
    }

    flange_destroy(ctx);
    return 0;
}
