#include "flange.h"
#include "flange_events.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TITLEBAR_H      42.0f
#define RESIZE_BORDER   6
#define TAB_COUNT       3
#define MAX_QUADS_CAP   256u
#define MAX_GLYPHS_CAP  4096u
#define MAX_CMDS_CAP    16u
#define ARENA_CAPACITY  (512u * 1024u)

static const char *const k_tab_names[TAB_COUNT] = {
    "Terminal",
    "Editor",
    "Markdown",
};

static const char *const k_tab_subtitles[TAB_COUNT] = {
    "Borderless CSD shell ready — zero native window decorations.",
    "Drag titlebar to move, drag 6px edges/corners to resize natively.",
    "Press F11 or click the button below to toggle fullscreen mode.",
};

typedef struct {
    uint32_t   win_w;
    uint32_t   win_h;
    int        active_tab;
    bool       fullscreen;
    float      mouse_x;
    float      mouse_y;
    bool       mouse_down;
    bool       mouse_pressed;
    bool       mouse_released;
    bool       quit;

    FlangeRect tab_rects[TAB_COUNT];
    FlangeRect btn_min;
    FlangeRect btn_max;
    FlangeRect btn_close;
    FlangeRect btn_fs;
    char       status[128];
} AppState;

typedef struct {
    FlangeQuad    quads[MAX_QUADS_CAP];
    uint32_t      quad_count;
    FlangeGlyph   glyphs[MAX_GLYPHS_CAP];
    uint32_t      glyph_count;
    FlangeDrawCmd cmds[MAX_CMDS_CAP];
    uint32_t      cmd_count;
} FrameBuilder;

static bool pt_in(float px, float py, FlangeRect r) {
    return px >= r.x && px <= r.x + r.w && py >= r.y && py <= r.y + r.h;
}

static FlangeHitTestResult on_hit_test(int x, int y, void *userdata) {
    const AppState *app = (const AppState *)userdata;
    if (!app) {
        return FLANGE_HIT_NORMAL;
    }

    int w = (int)app->win_w;
    int h = (int)app->win_h;
    int b = RESIZE_BORDER;

    if (!app->fullscreen) {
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
    }

    if (y >= 0 && (float)y < TITLEBAR_H) {
        float fx = (float)x;
        float fy = (float)y;
        for (int i = 0; i < TAB_COUNT; i++) {
            if (pt_in(fx, fy, app->tab_rects[i])) {
                return FLANGE_HIT_NORMAL;
            }
        }
        if (pt_in(fx, fy, app->btn_min) ||
            pt_in(fx, fy, app->btn_max) ||
            pt_in(fx, fy, app->btn_close)) {
            return FLANGE_HIT_NORMAL;
        }
        return FLANGE_HIT_DRAGGABLE;
    }

    return FLANGE_HIT_NORMAL;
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

static uint32_t push_text_ellipsized(FrameBuilder *fb, FlangeContext *ctx, FlangeHandle font,
                                     const char *utf8, float x, float baseline_y,
                                     float max_width, FlangeColor color) {
    if (!utf8 || !utf8[0] || max_width <= 8.0f) {
        return 0;
    }
    char buf[256];
    uint32_t n = flange_ellipsize_text(ctx, font, utf8, max_width, buf, (uint32_t)sizeof(buf));
    if (n == 0 || !buf[0]) {
        return 0;
    }
    return push_text(fb, ctx, font, buf, x, baseline_y, color);
}

static void update_title(FlangeContext *ctx, int tab_idx) {
    char title[128];
    snprintf(title, sizeof(title), "libflange — %s", k_tab_names[tab_idx]);
    flange_window_set_title(ctx, title);
}

static void layout_ui(AppState *app) {
    float w = (float)app->win_w;
    float h = (float)app->win_h;

    /* Right-aligned window controls: _, [], X */
    float bw = 46.0f;
    app->btn_close = (FlangeRect){ w - bw,        0.0f, bw, TITLEBAR_H };
    app->btn_max   = (FlangeRect){ w - bw * 2.0f, 0.0f, bw, TITLEBAR_H };
    app->btn_min   = (FlangeRect){ w - bw * 3.0f, 0.0f, bw, TITLEBAR_H };

    /* Left-aligned tabs (responsive width when narrow) */
    float avail_tabs = fmaxf(120.0f, app->btn_min.x - 12.0f);
    float tab_w = fminf(128.0f, avail_tabs / (float)TAB_COUNT);
    for (int i = 0; i < TAB_COUNT; i++) {
        app->tab_rects[i] = (FlangeRect){
            10.0f + (float)i * (tab_w + 2.0f),
            6.0f,
            tab_w,
            TITLEBAR_H - 6.0f,
        };
    }

    /* Fullscreen button in body */
    float fs_w = fminf(240.0f, fmaxf(160.0f, w - 64.0f));
    app->btn_fs = (FlangeRect){
        32.0f,
        fminf(TITLEBAR_H + 150.0f, h - 76.0f),
        fs_w,
        42.0f,
    };
}

int main(void) {
    flange_set_app_metadata("Flange Borderless CSD", "0.2.0", "org.flange.borderless_csd");

    AppState app = {
        .win_w      = 920,
        .win_h      = 560,
        .active_tab = 0,
        .fullscreen = false,
    };
    snprintf(app.status, sizeof(app.status),
             "CSD active | min_size=480x320 | F11 = toggle fullscreen");

    FlangeConfig cfg = {
        .title       = "libflange — Terminal",
        .width       = app.win_w,
        .height      = app.win_h,
        .max_fps     = 0,
        .transparent = false,
        .borderless  = true,
    };

    FlangeContext *ctx = NULL;
    FlangeResult res = flange_create(&cfg, &ctx);
    if (res != FLANGE_OK) {
        fprintf(stderr, "flange_create failed: %d\n", (int)res);
        return 1;
    }

    flange_window_set_min_size(ctx, 480, 320);
    flange_set_window_hit_test(ctx, on_hit_test, &app);
    update_title(ctx, app.active_tab);

    FlangeHandle primary_font = flange_font_primary(ctx);
    FlangeHandle mono_font = primary_font;
    if (flange_font_load_family(ctx, "monospace", 15, 1.0f, &mono_font) != FLANGE_OK) {
        mono_font = primary_font;
    }

    uint8_t *frame_arena = calloc(1, ARENA_CAPACITY);
    FrameBuilder *fb = calloc(1, sizeof(FrameBuilder));
    if (!frame_arena || !fb) {
        free(fb);
        free(frame_arena);
        flange_set_window_hit_test(ctx, NULL, NULL);
        flange_destroy(ctx);
        return 1;
    }

    bool first_frame = true;
    while (!app.quit && (first_frame || flange_wait_events(ctx))) {
        first_frame = false;
        app.mouse_pressed = false;
        app.mouse_released = false;

        FlangeEvent ev;
        while (flange_poll_event(ctx, &ev)) {
            switch (ev.type) {
                case FLANGE_EVENT_QUIT:
                    app.quit = true;
                    break;
                case FLANGE_EVENT_RESIZED:
                    if (ev.x > 64.0f && ev.y > 64.0f) {
                        app.win_w = (uint32_t)ev.x;
                        app.win_h = (uint32_t)ev.y;
                    }
                    break;
                case FLANGE_EVENT_MOUSE_MOTION:
                    app.mouse_x = ev.x;
                    app.mouse_y = ev.y;
                    break;
                case FLANGE_EVENT_MOUSE_DOWN:
                    app.mouse_x = ev.x;
                    app.mouse_y = ev.y;
                    if (ev.button == 1) {
                        app.mouse_down = true;
                        app.mouse_pressed = true;
                    }
                    break;
                case FLANGE_EVENT_MOUSE_UP:
                    app.mouse_x = ev.x;
                    app.mouse_y = ev.y;
                    if (ev.button == 1) {
                        app.mouse_down = false;
                        app.mouse_released = true;
                    }
                    break;
                case FLANGE_EVENT_KEY_DOWN:
                    if (ev.scancode == 68u) { /* F11 */
                        app.fullscreen = !app.fullscreen;
                        flange_window_set_fullscreen(ctx, app.fullscreen);
                        snprintf(app.status, sizeof(app.status),
                                 "Fullscreen: %s", app.fullscreen ? "ON" : "OFF");
                    } else if (ev.keysym == 27u) { /* ESC */
                        if (app.fullscreen) {
                            app.fullscreen = false;
                            flange_window_set_fullscreen(ctx, false);
                            snprintf(app.status, sizeof(app.status), "Fullscreen: OFF");
                        } else {
                            app.quit = true;
                        }
                    }
                    break;
                default:
                    break;
            }
        }

        layout_ui(&app);

        bool hover_min   = pt_in(app.mouse_x, app.mouse_y, app.btn_min);
        bool hover_max   = pt_in(app.mouse_x, app.mouse_y, app.btn_max);
        bool hover_close = pt_in(app.mouse_x, app.mouse_y, app.btn_close);
        bool hover_fs    = pt_in(app.mouse_x, app.mouse_y, app.btn_fs);
        int  hover_tab   = -1;
        for (int i = 0; i < TAB_COUNT; i++) {
            if (pt_in(app.mouse_x, app.mouse_y, app.tab_rects[i])) {
                hover_tab = i;
                break;
            }
        }

        if (app.mouse_released) {
            if (hover_close) {
                app.quit = true;
            } else if (hover_max) {
                flange_window_toggle_maximize(ctx);
                snprintf(app.status, sizeof(app.status), "Toggled maximize.");
            } else if (hover_min) {
                flange_window_minimize(ctx);
                snprintf(app.status, sizeof(app.status), "Window minimized.");
            } else if (hover_tab >= 0) {
                app.active_tab = hover_tab;
                update_title(ctx, app.active_tab);
                snprintf(app.status, sizeof(app.status),
                         "Active tab: %s (title updated)", k_tab_names[app.active_tab]);
            } else if (hover_fs) {
                app.fullscreen = !app.fullscreen;
                flange_window_set_fullscreen(ctx, app.fullscreen);
                snprintf(app.status, sizeof(app.status),
                         "Fullscreen: %s", app.fullscreen ? "ON" : "OFF");
            }
        }

        /* Cursor feedback */
        if (hover_min || hover_max || hover_close || hover_tab >= 0 || hover_fs) {
            flange_set_cursor(FLANGE_CURSOR_POINTER);
        } else {
            flange_set_cursor(FLANGE_CURSOR_DEFAULT);
        }

        /* Colors (Zed/Ghostty dark palette) */
        const FlangeColor col_bg         = { 0.08f, 0.09f, 0.12f, 1.0f };
        const FlangeColor col_titlebar   = { 0.06f, 0.07f, 0.09f, 1.0f };
        const FlangeColor col_tab_active = { 0.12f, 0.14f, 0.19f, 1.0f };
        const FlangeColor col_tab_hover  = { 0.10f, 0.11f, 0.15f, 1.0f };
        const FlangeColor col_surface    = { 0.11f, 0.13f, 0.17f, 1.0f };
        const FlangeColor col_border     = { 0.22f, 0.26f, 0.34f, 1.0f };
        const FlangeColor col_accent     = { 0.30f, 0.66f, 0.99f, 1.0f };
        const FlangeColor col_text       = { 0.93f, 0.95f, 0.99f, 1.0f };
        const FlangeColor col_muted      = { 0.60f, 0.66f, 0.77f, 1.0f };
        const FlangeColor col_btn_hover  = { 0.18f, 0.21f, 0.28f, 1.0f };
        const FlangeColor col_close_hov  = { 0.85f, 0.22f, 0.25f, 1.0f };

        memset(fb, 0, sizeof(*fb));
        float w = (float)app.win_w;
        float h = (float)app.win_h;

        /* Background */
        push_quad(fb, (FlangeQuad){
            .bounds   = { 0.0f, 0.0f, w, h },
            .bg_color = col_bg,
        });

        /* Titlebar */
        push_quad(fb, (FlangeQuad){
            .bounds        = { 0.0f, 0.0f, w, TITLEBAR_H },
            .border_widths = { 0.0f, 0.0f, 1.0f, 0.0f },
            .bg_color      = col_titlebar,
            .border_color  = col_border,
        });

        /* Tabs */
        for (int i = 0; i < TAB_COUNT; i++) {
            bool active = (i == app.active_tab);
            bool hov = (i == hover_tab);
            if (active || hov) {
                push_quad(fb, (FlangeQuad){
                    .bounds       = app.tab_rects[i],
                    .corner_radii = { 7.0f, 7.0f, 0.0f, 0.0f },
                    .bg_color     = active ? col_tab_active : col_tab_hover,
                });
            }
            if (active) {
                push_quad(fb, (FlangeQuad){
                    .bounds   = { app.tab_rects[i].x, TITLEBAR_H - 2.0f, app.tab_rects[i].w, 2.0f },
                    .bg_color = col_accent,
                });
            }
        }

        /* Window control button hover backgrounds */
        if (hover_min) {
            push_quad(fb, (FlangeQuad){ .bounds = app.btn_min, .bg_color = col_btn_hover });
        }
        if (hover_max) {
            push_quad(fb, (FlangeQuad){ .bounds = app.btn_max, .bg_color = col_btn_hover });
        }
        if (hover_close) {
            push_quad(fb, (FlangeQuad){ .bounds = app.btn_close, .bg_color = col_close_hov });
        }

        /* Body card */
        FlangeRect card = {
            24.0f,
            TITLEBAR_H + 22.0f,
            fmaxf(120.0f, w - 48.0f),
            fmaxf(120.0f, h - TITLEBAR_H - 46.0f),
        };
        push_quad(fb, (FlangeQuad){
            .bounds        = card,
            .corner_radii  = { 12.0f, 12.0f, 12.0f, 12.0f },
            .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
            .bg_color      = col_surface,
            .border_color  = col_border,
        });

        /* Toggle Fullscreen button */
        push_quad(fb, (FlangeQuad){
            .bounds        = app.btn_fs,
            .corner_radii  = { 8.0f, 8.0f, 8.0f, 8.0f },
            .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
            .bg_color      = app.fullscreen ? col_accent : (hover_fs ? col_btn_hover : col_tab_active),
            .border_color  = (hover_fs || app.fullscreen) ? col_accent : col_border,
        });

        /* Subtle 1px outer window border for crisp edges on Wayland */
        if (!app.fullscreen) {
            push_quad(fb, (FlangeQuad){
                .bounds        = { 0.0f, 0.0f, w, h },
                .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
                .bg_color      = { 0.0f, 0.0f, 0.0f, 0.0f },
                .border_color  = col_border,
            });
        }

        fb->cmds[fb->cmd_count++] = (FlangeDrawCmd){
            .kind  = FLANGE_DRAW_CMD_QUADS,
            .first = 0,
            .count = fb->quad_count,
        };

        /* Tab labels */
        for (int i = 0; i < TAB_COUNT; i++) {
            bool active = (i == app.active_tab);
            push_text_ellipsized(fb, ctx, primary_font, k_tab_names[i],
                                 app.tab_rects[i].x + 14.0f,
                                 app.tab_rects[i].y + 23.0f,
                                 app.tab_rects[i].w - 24.0f,
                                 active ? col_text : col_muted);
        }

        /* Window control labels: _, [], X */
        push_text(fb, ctx, mono_font, "_",  app.btn_min.x + 19.0f,   26.0f, col_text);
        push_text(fb, ctx, mono_font, "[]", app.btn_max.x + 15.0f,   26.0f, col_text);
        push_text(fb, ctx, mono_font, "X",  app.btn_close.x + 19.0f, 26.0f, col_text);

        /* Body text */
        float cw = card.w - 40.0f;
        push_text_ellipsized(fb, ctx, primary_font, k_tab_names[app.active_tab],
                             card.x + 20.0f, card.y + 42.0f, cw, col_text);
        push_text_ellipsized(fb, ctx, mono_font, k_tab_subtitles[app.active_tab],
                             card.x + 20.0f, card.y + 78.0f, cw, col_muted);

        push_text_ellipsized(fb, ctx, primary_font,
                             app.fullscreen ? "Exit Fullscreen (F11)" : "Toggle Fullscreen (F11)",
                             app.btn_fs.x + 14.0f, app.btn_fs.y + 27.0f,
                             app.btn_fs.w - 28.0f, col_text);

        push_text_ellipsized(fb, ctx, mono_font, app.status,
                             card.x + 20.0f, card.y + card.h - 22.0f, cw, col_muted);

        fb->cmds[fb->cmd_count++] = (FlangeDrawCmd){
            .kind  = FLANGE_DRAW_CMD_GLYPHS,
            .first = 0,
            .count = fb->glyph_count,
        };

        /* Pack arena */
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
        flange_submit_frame_ordered(ctx, &frame, fb->cmds, fb->cmd_count, 0.0f);
    }

    free(fb);
    free(frame_arena);
    flange_set_window_hit_test(ctx, NULL, NULL);
    flange_destroy(ctx);
    return 0;
}
