#include "flange.h"
#include "flange_events.h"
#include "flange_layout.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    ID_ROOT          = 1,
    ID_HEADER        = 2,
    ID_CONTENT       = 3,
    ID_CARD_EDITOR   = 10,
    ID_CARD_CURL     = 11,
    ID_ROW_BOTTOM    = 12,
    ID_CARD_SPINNER  = 13,
    ID_CARD_CONTROLS = 14,
    ID_BTN_ANIM      = 20,
    ID_BTN_BLUR      = 21,
    ID_BTN_THEME     = 22,
    ID_STATUS_BAR    = 30,
};

#define MAX_QUADS_CAP  256u
#define MAX_GLYPHS_CAP 4096u
#define MAX_CMDS_CAP   32u
#define ARENA_CAPACITY (1024u * 1024u)
#define LAYOUT_NODES   64u
#define LAYOUT_CLIPS   16u

typedef struct {
    FlangeColor bg;
    FlangeColor surface;
    FlangeColor surface_alt;
    FlangeColor header;
    FlangeColor border;
    FlangeColor text;
    FlangeColor text_muted;
    FlangeColor accent;
    FlangeColor err_red;
    FlangeColor warn_amber;
    FlangeColor btn_bg;
    FlangeColor btn_hover;
    FlangeColor btn_press;
    FlangeColor shadow;
} Palette;

typedef struct {
    char       edit_buf[256];
    size_t     edit_len;
    uint32_t   cursor_byte;
    bool       dark_theme;
    bool       anim_on;
    bool       blur_on;
    float      spinner_angle;
    float      curl_phase;
    float      mouse_x;
    float      mouse_y;
    bool       mouse_down;
    bool       mouse_pressed;
    bool       mouse_released;
    uint32_t   win_w;
    uint32_t   win_h;
    FlangeRect header_rect;
    FlangeRect edit_text_origin;
    bool       quit;
    char       status[160];
} AppState;

typedef struct {
    FlangeQuad    quads[MAX_QUADS_CAP];
    uint32_t      quad_count;
    FlangeGlyph   glyphs[MAX_GLYPHS_CAP];
    uint32_t      glyph_count;
    FlangeDrawCmd cmds[MAX_CMDS_CAP];
    uint32_t      cmd_count;
} FrameBuilder;

static int g_log_count = 0;

static void on_flange_log(FlangeLogLevel level, const char *msg, void *userdata) {
    (void)level;
    (void)msg;
    int *counter = (int *)userdata;
    if (counter) {
        (*counter)++;
    }
}

static uint32_t float_bits(float v) {
    uint32_t out = 0;
    memcpy(&out, &v, sizeof(out));
    return out;
}

static FlangeHitTestResult on_hit_test(int x, int y, void *userdata) {
    const AppState *app = (const AppState *)userdata;
    if (!app) {
        return FLANGE_HIT_NORMAL;
    }
    if ((float)x >= app->header_rect.x &&
        (float)x <= app->header_rect.x + app->header_rect.w &&
        (float)y >= app->header_rect.y &&
        (float)y <= app->header_rect.y + app->header_rect.h) {
        return FLANGE_HIT_DRAGGABLE;
    }
    return FLANGE_HIT_NORMAL;
}

static Palette make_palette(bool dark) {
    if (dark) {
        return (Palette){
            .bg          = { 0.06f, 0.07f, 0.10f, 1.0f },
            .surface     = { 0.10f, 0.12f, 0.17f, 1.0f },
            .surface_alt = { 0.13f, 0.16f, 0.22f, 1.0f },
            .header      = { 0.09f, 0.11f, 0.15f, 1.0f },
            .border      = { 0.24f, 0.29f, 0.39f, 1.0f },
            .text        = { 0.94f, 0.96f, 0.99f, 1.0f },
            .text_muted  = { 0.64f, 0.70f, 0.81f, 1.0f },
            .accent      = { 0.28f, 0.64f, 0.98f, 1.0f },
            .err_red     = { 0.96f, 0.31f, 0.33f, 1.0f },
            .warn_amber  = { 0.97f, 0.72f, 0.22f, 1.0f },
            .btn_bg      = { 0.16f, 0.19f, 0.27f, 1.0f },
            .btn_hover   = { 0.22f, 0.27f, 0.38f, 1.0f },
            .btn_press   = { 0.28f, 0.56f, 0.92f, 1.0f },
            .shadow      = { 0.00f, 0.00f, 0.00f, 0.45f },
        };
    }
    return (Palette){
        .bg          = { 0.93f, 0.95f, 0.97f, 1.0f },
        .surface     = { 0.99f, 0.99f, 1.00f, 1.0f },
        .surface_alt = { 0.95f, 0.96f, 0.99f, 1.0f },
        .header      = { 0.89f, 0.92f, 0.96f, 1.0f },
        .border      = { 0.74f, 0.79f, 0.86f, 1.0f },
        .text        = { 0.10f, 0.12f, 0.18f, 1.0f },
        .text_muted  = { 0.36f, 0.42f, 0.52f, 1.0f },
        .accent      = { 0.12f, 0.46f, 0.88f, 1.0f },
        .err_red     = { 0.86f, 0.18f, 0.22f, 1.0f },
        .warn_amber  = { 0.82f, 0.52f, 0.06f, 1.0f },
        .btn_bg      = { 0.84f, 0.88f, 0.93f, 1.0f },
        .btn_hover   = { 0.77f, 0.82f, 0.90f, 1.0f },
        .btn_press   = { 0.18f, 0.50f, 0.90f, 1.0f },
        .shadow      = { 0.10f, 0.14f, 0.22f, 0.20f },
    };
}

static void push_quad(FrameBuilder *fb, FlangeQuad q) {
    if (fb->quad_count < MAX_QUADS_CAP) {
        fb->quads[fb->quad_count++] = q;
    }
}

static void push_cmd_quads(FrameBuilder *fb, uint32_t first, uint32_t count) {
    if (count > 0 && fb->cmd_count < MAX_CMDS_CAP) {
        fb->cmds[fb->cmd_count++] = (FlangeDrawCmd){
            .kind  = FLANGE_DRAW_CMD_QUADS,
            .first = first,
            .count = count,
        };
    }
}

static void push_cmd_glyphs(FrameBuilder *fb, uint32_t first, uint32_t count) {
    if (count > 0 && fb->cmd_count < MAX_CMDS_CAP) {
        fb->cmds[fb->cmd_count++] = (FlangeDrawCmd){
            .kind  = FLANGE_DRAW_CMD_GLYPHS,
            .first = first,
            .count = count,
        };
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

static uint32_t utf8_prev(const char *buf, uint32_t pos) {
    if (pos == 0) {
        return 0;
    }
    pos--;
    while (pos > 0 && (((unsigned char)buf[pos]) & 0xC0u) == 0x80u) {
        pos--;
    }
    return pos;
}

static uint32_t utf8_next(const char *buf, uint32_t len, uint32_t pos) {
    if (pos >= len) {
        return len;
    }
    pos++;
    while (pos < len && (((unsigned char)buf[pos]) & 0xC0u) == 0x80u) {
        pos++;
    }
    return pos;
}

static void utf8_insert(AppState *app, const char *text) {
    size_t add = strlen(text);
    if (add == 0 || app->edit_len + add >= sizeof(app->edit_buf)) {
        return;
    }
    if (app->cursor_byte > (uint32_t)app->edit_len) {
        app->cursor_byte = (uint32_t)app->edit_len;
    }
    memmove(app->edit_buf + app->cursor_byte + add,
            app->edit_buf + app->cursor_byte,
            app->edit_len - app->cursor_byte + 1u);
    memcpy(app->edit_buf + app->cursor_byte, text, add);
    app->edit_len += add;
    app->cursor_byte += (uint32_t)add;
}

static void utf8_backspace(AppState *app) {
    if (app->cursor_byte == 0 || app->edit_len == 0) {
        return;
    }
    uint32_t prev = utf8_prev(app->edit_buf, app->cursor_byte);
    uint32_t del = app->cursor_byte - prev;
    memmove(app->edit_buf + prev,
            app->edit_buf + app->cursor_byte,
            app->edit_len - app->cursor_byte + 1u);
    app->edit_len -= del;
    app->cursor_byte = prev;
}

static void draw_button(FrameBuilder *fb, FlangeContext *ctx, FlangeHandle font,
                        const FlangeLayoutBox *box, const char *label,
                        bool active, const Palette *pal) {
    if (!box->found) {
        return;
    }
    FlangeColor bg = active ? pal->accent : pal->btn_bg;
    if (box->pressed) {
        bg = pal->btn_press;
    } else if (box->hovered && !active) {
        bg = pal->btn_hover;
    }
    push_quad(fb, (FlangeQuad){
        .bounds        = box->rect,
        .corner_radii  = { 8.0f, 8.0f, 8.0f, 8.0f },
        .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
        .bg_color      = bg,
        .border_color  = (box->hovered || active) ? pal->accent : pal->border,
    });
    float tw = 0.0f, th = 0.0f;
    flange_measure_text(ctx, font, label, &tw, &th);
    float ty = box->rect.y + (box->rect.h + th * 0.55f) * 0.5f;
    FlangeColor fg = (active || box->pressed)
        ? (FlangeColor){ 1.0f, 1.0f, 1.0f, 1.0f }
        : pal->text;
    push_text_ellipsized(fb, ctx, font, label, box->rect.x + 12.0f, ty,
                         box->rect.w - 24.0f, fg);
}

int main(void) {
    flange_set_log_callback(on_flange_log, &g_log_count);
    flange_set_app_metadata("Flange v2 Features", "0.2.0", "org.flange.v2_features");

    AppState app = {
        .dark_theme = (flange_get_system_theme() != FLANGE_THEME_LIGHT),
        .anim_on    = true,
        .blur_on    = false,
        .win_w      = 960,
        .win_h      = 640,
    };
    snprintf(app.edit_buf, sizeof(app.edit_buf),
             "Olá libflange v2! Clique aqui -> çãé");
    app.edit_len = strlen(app.edit_buf);
    app.cursor_byte = (uint32_t)app.edit_len;
    snprintf(app.status, sizeof(app.status),
             "Drag header (CSD hit-test), click text to place cursor, toggle blur/animation.");

    FlangeConfig cfg = {
        .title       = "libflange — 08 v2 Features",
        .width       = app.win_w,
        .height      = app.win_h,
        .max_fps     = 60,
        .transparent = false,
    };

    FlangeContext *ctx = NULL;
    FlangeResult res = flange_create(&cfg, &ctx);
    if (res != FLANGE_OK) {
        fprintf(stderr, "flange_create failed: %d\n", (int)res);
        return 1;
    }

    flange_set_window_hit_test(ctx, on_hit_test, &app);

    FlangeHandle primary_font = flange_font_primary(ctx);
    FlangeHandle mono_font = primary_font;
    if (flange_font_load_family(ctx, "monospace", 16, 1.0f, &mono_font) != FLANGE_OK) {
        mono_font = primary_font;
    }

    size_t layout_arena_bytes = flange_layout_arena_size(LAYOUT_NODES, LAYOUT_CLIPS);
    void *layout_arena = calloc(1, layout_arena_bytes);
    uint8_t *frame_arena = calloc(1, ARENA_CAPACITY);
    FrameBuilder *fb = calloc(1, sizeof(FrameBuilder));
    if (!layout_arena || !frame_arena || !fb) {
        fprintf(stderr, "Out of memory allocating arenas.\n");
        free(fb);
        free(frame_arena);
        free(layout_arena);
        flange_destroy(ctx);
        return 1;
    }

    FlangeLayout layout;
    if (flange_layout_init(&layout, layout_arena, layout_arena_bytes,
                           LAYOUT_NODES, LAYOUT_CLIPS) != FLANGE_OK) {
        free(fb);
        free(frame_arena);
        free(layout_arena);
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
                case FLANGE_EVENT_SYSTEM_THEME_CHANGED:
                    app.dark_theme = (ev.theme != FLANGE_THEME_LIGHT);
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
                    if (ev.keysym == 27u) { /* ESC */
                        app.quit = true;
                    } else if (ev.keysym == 8u) { /* Backspace */
                        utf8_backspace(&app);
                    } else if (ev.scancode == 80u) { /* Left arrow */
                        app.cursor_byte = utf8_prev(app.edit_buf, app.cursor_byte);
                    } else if (ev.scancode == 79u) { /* Right arrow */
                        app.cursor_byte = utf8_next(app.edit_buf, (uint32_t)app.edit_len,
                                                    app.cursor_byte);
                    }
                    break;
                case FLANGE_EVENT_TEXT_INPUT:
                    utf8_insert(&app, ev.text);
                    break;
                default:
                    break;
            }
        }

        if (app.anim_on) {
            app.spinner_angle += 0.08f;
            app.curl_phase += 0.14f;
            if (app.spinner_angle > 6.2831853f) {
                app.spinner_angle -= 6.2831853f;
            }
            if (app.curl_phase > 6.2831853f) {
                app.curl_phase -= 6.2831853f;
            }
            flange_request_redraw(ctx);
        }

        /* Layout */
        FlangeLayoutInput l_in = {
            .mouse_x        = app.mouse_x,
            .mouse_y        = app.mouse_y,
            .mouse_down     = app.mouse_down,
            .mouse_pressed  = app.mouse_pressed,
            .mouse_released = app.mouse_released,
        };
        flange_layout_begin(&layout, (float)app.win_w, (float)app.win_h, &l_in);
        flange_layout_open(&layout, &(FlangeLayoutStyle){
            .id = ID_ROOT, .dir = FLANGE_DIR_COLUMN,
            .align = FLANGE_ALIGN_STRETCH,
            .width = (float)app.win_w, .height = (float)app.win_h,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_HEADER, .height = 54.0f });

        flange_layout_open(&layout, &(FlangeLayoutStyle){
            .id = ID_CONTENT, .dir = FLANGE_DIR_COLUMN,
            .align = FLANGE_ALIGN_STRETCH, .grow = 1.0f,
            .padding = { 20.0f, 22.0f, 20.0f, 22.0f }, .gap = 16.0f,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){
            .id = ID_CARD_EDITOR, .height = 148.0f, .interactive = true,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){
            .id = ID_CARD_CURL, .height = 128.0f,
        });
        flange_layout_open(&layout, &(FlangeLayoutStyle){
            .id = ID_ROW_BOTTOM, .dir = FLANGE_DIR_ROW,
            .align = FLANGE_ALIGN_STRETCH, .grow = 1.0f, .gap = 16.0f,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){
            .id = ID_CARD_SPINNER, .grow = 1.0f,
        });
        flange_layout_open(&layout, &(FlangeLayoutStyle){
            .id = ID_CARD_CONTROLS, .dir = FLANGE_DIR_COLUMN,
            .align = FLANGE_ALIGN_STRETCH, .width = 280.0f,
            .padding = { 18.0f, 18.0f, 18.0f, 18.0f }, .gap = 12.0f,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){
            .id = ID_BTN_ANIM, .height = 42.0f, .interactive = true,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){
            .id = ID_BTN_BLUR, .height = 42.0f, .interactive = true,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){
            .id = ID_BTN_THEME, .height = 42.0f, .interactive = true,
        });
        flange_layout_close(&layout); /* CONTROLS */
        flange_layout_close(&layout); /* ROW_BOTTOM */
        flange_layout_close(&layout); /* CONTENT */

        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_STATUS_BAR, .height = 34.0f });
        flange_layout_close(&layout); /* ROOT */
        flange_layout_end(&layout);

        /* Button actions */
        if (flange_layout_is_clicked(&layout, ID_BTN_ANIM)) {
            app.anim_on = !app.anim_on;
            if (app.anim_on) {
                flange_request_redraw(ctx);
            }
            snprintf(app.status, sizeof(app.status),
                     "Animation %s (%s)", app.anim_on ? "ON" : "OFF",
                     app.anim_on ? "paced 60 FPS" : "0% CPU idle");
        }
        if (flange_layout_is_clicked(&layout, ID_BTN_BLUR)) {
            app.blur_on = !app.blur_on;
            flange_post_set_blur(ctx, app.blur_on, 2.5f);
            snprintf(app.status, sizeof(app.status),
                     "Dual Kawase blur: %s", app.blur_on ? "ON (offset 2.5)" : "OFF");
        }
        if (flange_layout_is_clicked(&layout, ID_BTN_THEME)) {
            app.dark_theme = !app.dark_theme;
        }

        /* Query boxes */
        FlangeLayoutBox b_header = {0}, b_editor = {0}, b_curl = {0};
        FlangeLayoutBox b_spinner = {0}, b_controls = {0}, b_status = {0};
        FlangeLayoutBox b_btn_anim = {0}, b_btn_blur = {0}, b_btn_theme = {0};
        flange_layout_get_box(&layout, ID_HEADER, &b_header);
        flange_layout_get_box(&layout, ID_CARD_EDITOR, &b_editor);
        flange_layout_get_box(&layout, ID_CARD_CURL, &b_curl);
        flange_layout_get_box(&layout, ID_CARD_SPINNER, &b_spinner);
        flange_layout_get_box(&layout, ID_CARD_CONTROLS, &b_controls);
        flange_layout_get_box(&layout, ID_STATUS_BAR, &b_status);
        flange_layout_get_box(&layout, ID_BTN_ANIM, &b_btn_anim);
        flange_layout_get_box(&layout, ID_BTN_BLUR, &b_btn_blur);
        flange_layout_get_box(&layout, ID_BTN_THEME, &b_btn_theme);

        app.header_rect = b_header.rect;

        /* Hit-test UTF-8 text on click inside editor card */
        float edit_tx = b_editor.rect.x + 22.0f;
        float edit_ty = b_editor.rect.y + 84.0f;
        if (app.mouse_pressed && b_editor.found &&
            app.mouse_x >= b_editor.rect.x && app.mouse_x <= b_editor.rect.x + b_editor.rect.w &&
            app.mouse_y >= b_editor.rect.y && app.mouse_y <= b_editor.rect.y + b_editor.rect.h) {
            float rel_x = app.mouse_x - edit_tx;
            app.cursor_byte = flange_text_hit_test(ctx, primary_font, app.edit_buf, rel_x);
            snprintf(app.status, sizeof(app.status),
                     "flange_text_hit_test(%.1f px) -> cursor_byte = %u / %zu",
                     rel_x, app.cursor_byte, app.edit_len);
        }

        if (b_btn_anim.hovered || b_btn_blur.hovered || b_btn_theme.hovered) {
            flange_set_cursor(FLANGE_CURSOR_POINTER);
        } else if (b_editor.hovered) {
            flange_set_cursor(FLANGE_CURSOR_TEXT);
        } else if (b_header.hovered) {
            flange_set_cursor(FLANGE_CURSOR_MOVE);
        } else {
            flange_set_cursor(FLANGE_CURSOR_DEFAULT);
        }

        /* Build frame */
        memset(fb, 0, sizeof(*fb));
        Palette pal = make_palette(app.dark_theme);

        /* Base quads */
        uint32_t q_start = fb->quad_count;
        push_quad(fb, (FlangeQuad){
            .bounds   = { 0.0f, 0.0f, (float)app.win_w, (float)app.win_h },
            .bg_color = pal.bg,
        });
        if (b_header.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_header.rect,
                .border_widths = { 0.0f, 0.0f, 1.0f, 0.0f },
                .bg_color      = pal.header,
                .border_color  = pal.border,
            });
        }
        if (b_editor.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_editor.rect,
                .corner_radii  = { 12.0f, 12.0f, 12.0f, 12.0f },
                .border_widths = { 1.5f, 1.5f, 1.5f, 1.5f },
                .bg_color      = pal.surface,
                .border_color  = b_editor.hovered ? pal.accent : pal.border,
            });
        }
        if (b_curl.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_curl.rect,
                .corner_radii  = { 12.0f, 12.0f, 12.0f, 12.0f },
                .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
                .bg_color      = pal.surface,
                .border_color  = pal.border,
            });
        }
        if (b_spinner.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_spinner.rect,
                .corner_radii  = { 12.0f, 12.0f, 12.0f, 12.0f },
                .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
                .bg_color      = pal.surface,
                .border_color  = pal.border,
            });
            /* Background track ring + animated spinning arc */
            float sz = 104.0f;
            float sx = b_spinner.rect.x + (b_spinner.rect.w - sz) * 0.5f;
            float sy = b_spinner.rect.y + 62.0f + fmaxf(0.0f, (b_spinner.rect.h - 62.0f - sz - 16.0f) * 0.5f);
            push_quad(fb, (FlangeQuad){
                .bounds        = { sx, sy, sz, sz },
                .border_widths = { 8.0f, 0.0f, 0.0f, 0.0f },
                .bg_color      = pal.border,
                .flags         = FLANGE_QUAD_FLAG_ARC,
                ._pad          = { float_bits(0.0f), float_bits(6.2831853f) },
            });
            push_quad(fb, (FlangeQuad){
                .bounds        = { sx, sy, sz, sz },
                .border_widths = { 8.0f, 0.0f, 0.0f, 0.0f },
                .bg_color      = pal.accent,
                .flags         = FLANGE_QUAD_FLAG_ARC,
                ._pad          = { float_bits(app.spinner_angle), float_bits(2.15f) },
            });
        }
        if (b_controls.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_controls.rect,
                .corner_radii  = { 12.0f, 12.0f, 12.0f, 12.0f },
                .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
                .bg_color      = pal.surface_alt,
                .border_color  = pal.border,
            });
        }
        if (b_status.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_status.rect,
                .border_widths = { 1.0f, 0.0f, 0.0f, 0.0f },
                .bg_color      = pal.header,
                .border_color  = pal.border,
            });
        }

        /* Sidebar/control buttons (note: labels captured starting at glyph 0!) */
        draw_button(fb, ctx, primary_font, &b_btn_anim,
                    app.anim_on ? "Animation: ON (60 FPS)" : "Animation: OFF (0% CPU)",
                    app.anim_on, &pal);
        draw_button(fb, ctx, primary_font, &b_btn_blur,
                    app.blur_on ? "Dual Kawase Blur: ON" : "Dual Kawase Blur: OFF",
                    app.blur_on, &pal);
        draw_button(fb, ctx, primary_font, &b_btn_theme,
                    app.dark_theme ? "Theme: Dark" : "Theme: Light",
                    false, &pal);

        /* Undercurl vector primitives in code preview card */
        if (b_curl.found) {
            const char *prefix_err = "int value = ";
            const char *err_word   = "undeclared_var";
            const char *prefix_wrn = "float ratio = ";
            const char *wrn_word   = "unused_symbol";
            float code_x = b_curl.rect.x + 22.0f;
            float row1_y = b_curl.rect.y + 66.0f;
            float row2_y = b_curl.rect.y + 100.0f;

            float pw1 = 0.0f, ew1 = 0.0f, ph = 0.0f;
            float pw2 = 0.0f, ww2 = 0.0f;
            flange_measure_text(ctx, mono_font, prefix_err, &pw1, &ph);
            flange_measure_text(ctx, mono_font, err_word, &ew1, &ph);
            flange_measure_text(ctx, mono_font, prefix_wrn, &pw2, &ph);
            flange_measure_text(ctx, mono_font, wrn_word, &ww2, &ph);

            push_quad(fb, (FlangeQuad){
                .bounds        = { code_x + pw1, row1_y + 3.0f, ew1, 7.0f },
                .border_widths = { 1.6f, 0.0f, 0.0f, 0.0f },
                .bg_color      = pal.err_red,
                .flags         = FLANGE_QUAD_FLAG_UNDERCURL,
                ._pad          = { float_bits(8.0f), float_bits(app.curl_phase) },
            });
            push_quad(fb, (FlangeQuad){
                .bounds        = { code_x + pw2, row2_y + 3.0f, ww2, 7.0f },
                .border_widths = { 1.5f, 0.0f, 0.0f, 0.0f },
                .bg_color      = pal.warn_amber,
                .flags         = FLANGE_QUAD_FLAG_UNDERCURL,
                ._pad          = { float_bits(7.0f), float_bits(-app.curl_phase * 0.7f) },
            });
        }

        /* UTF-8 cursor bar via flange_text_cursor_x() */
        if (b_editor.found) {
            float cx = edit_tx + flange_text_cursor_x(ctx, primary_font, app.edit_buf, app.cursor_byte);
            push_quad(fb, (FlangeQuad){
                .bounds   = { cx, edit_ty - 20.0f, 2.0f, 26.0f },
                .bg_color = pal.accent,
            });
        }

        push_cmd_quads(fb, q_start, fb->quad_count - q_start);

        /* All glyphs (starting from 0 so draw_button labels are included!) */
        if (b_header.found) {
            char right_badge[96];
            snprintf(right_badge, sizeof(right_badge),
                     "ABI v%u | logs: %d", flange_abi_version(), g_log_count);
            float bw = 0.0f, bh = 0.0f;
            flange_measure_text(ctx, mono_font, right_badge, &bw, &bh);
            bool show_badge = (b_header.rect.w > bw + 160.0f);
            float title_w = show_badge ? (b_header.rect.w - bw - 52.0f) : (b_header.rect.w - 36.0f);
            push_text_ellipsized(fb, ctx, primary_font,
                                 "libflange v2 Features (drag header to move)",
                                 b_header.rect.x + 18.0f, b_header.rect.y + 34.0f,
                                 title_w, pal.text);
            if (show_badge) {
                push_text(fb, ctx, mono_font, right_badge,
                          b_header.rect.x + b_header.rect.w - bw - 18.0f,
                          b_header.rect.y + 33.0f, pal.text_muted);
            }
        }

        if (b_editor.found) {
            float cw = b_editor.rect.w - 44.0f;
            push_text_ellipsized(fb, ctx, primary_font,
                                 "UTF-8 Hit-Test & Cursor (click text, type, Arrows, Backspace)",
                                 b_editor.rect.x + 22.0f, b_editor.rect.y + 36.0f, cw, pal.text);
            push_text_ellipsized(fb, ctx, primary_font, app.edit_buf,
                                 edit_tx, edit_ty, cw, pal.text);
            char info[128];
            snprintf(info, sizeof(info), "cursor_byte = %u / %zu  |  cursor_x = %.1f px",
                     app.cursor_byte, app.edit_len,
                     flange_text_cursor_x(ctx, primary_font, app.edit_buf, app.cursor_byte));
            push_text_ellipsized(fb, ctx, mono_font, info,
                                 b_editor.rect.x + 22.0f, b_editor.rect.y + 122.0f, cw, pal.text_muted);
        }

        if (b_curl.found) {
            float cw = b_curl.rect.w - 44.0f;
            push_text_ellipsized(fb, ctx, primary_font,
                                 "Vector Primitives: FLANGE_QUAD_FLAG_UNDERCURL",
                                 b_curl.rect.x + 22.0f, b_curl.rect.y + 34.0f, cw, pal.text);
            push_text_ellipsized(fb, ctx, mono_font,
                                 "int value = undeclared_var;  // error undercurl",
                                 b_curl.rect.x + 22.0f, b_curl.rect.y + 66.0f, cw, pal.text_muted);
            push_text_ellipsized(fb, ctx, mono_font,
                                 "float ratio = unused_symbol; // warning undercurl",
                                 b_curl.rect.x + 22.0f, b_curl.rect.y + 100.0f, cw, pal.text_muted);
        }

        if (b_spinner.found) {
            float cw = b_spinner.rect.w - 40.0f;
            push_text_ellipsized(fb, ctx, primary_font,
                                 "FLANGE_QUAD_FLAG_ARC + request_redraw()",
                                 b_spinner.rect.x + 20.0f, b_spinner.rect.y + 36.0f, cw, pal.text);
        }

        if (b_status.found) {
            push_text_ellipsized(fb, ctx, mono_font, app.status,
                                 b_status.rect.x + 14.0f, b_status.rect.y + 21.0f,
                                 b_status.rect.w - 28.0f, pal.text_muted);
        }

        push_cmd_glyphs(fb, 0, fb->glyph_count);

        /* Pack frame arena */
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
    free(layout_arena);
    flange_set_window_hit_test(ctx, NULL, NULL);
    flange_destroy(ctx);
    return 0;
}
