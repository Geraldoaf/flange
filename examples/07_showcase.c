#include "flange.h"
#include "flange_events.h"
#include "flange_layout.h"
#include "flange_module.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Layout node IDs */
enum {
    ID_ROOT          = 1,
    ID_HEADER        = 2,
    ID_BODY          = 3,
    ID_SIDEBAR       = 4,
    ID_MAIN          = 5,
    ID_STATUS_BAR    = 6,
    ID_BTN_FILE      = 10,
    ID_BTN_CLIP      = 11,
    ID_BTN_THEME     = 12,
    ID_BTN_MODAL     = 13,
    ID_BTN_TEX       = 14,
    ID_SCROLL_PANEL  = 20,
    ID_CARD_GRADIENT = 21,
    ID_CARD_BORDERS  = 22,
    ID_CARD_INPUT    = 23,
    ID_CARD_TEX      = 24,
    ID_CARD_MATH     = 25,
    ID_IMAGE_PREVIEW = 26,
    ID_MODAL_CLOSE   = 30,
};

#define ARENA_CAPACITY (2u * 1024u * 1024u)
#define MAX_QUADS_CAP  512u
#define MAX_GLYPHS_CAP 8192u
#define MAX_CMDS_CAP   64u
#define LAYOUT_NODES   128u
#define LAYOUT_CLIPS   32u

typedef struct {
    FlangeColor bg;
    FlangeColor surface;
    FlangeColor surface_alt;
    FlangeColor sidebar;
    FlangeColor border;
    FlangeColor text;
    FlangeColor text_muted;
    FlangeColor accent;
    FlangeColor accent_2;
    FlangeColor btn_bg;
    FlangeColor btn_hover;
    FlangeColor btn_press;
    FlangeColor shadow;
    FlangeColor backdrop;
} Palette;

typedef struct {
    char     last_file[256];
    char     status_note[128];
    char     typed_text[128];
    size_t   typed_len;
    bool     dark_theme;
    bool     modal_open;
    bool     tex_loaded;
    char     tex_status[96];
    FlangeLoadedModule       *tex_mod;
    const FlangeTexInterface *tex_iface;
    void                     *tex_state;
    uint32_t                  formula_idx;
    float    mouse_x;
    float    mouse_y;
    float    scroll_dx;
    float    scroll_dy;
    bool     mouse_down;
    bool     mouse_pressed;
    bool     mouse_released;
    bool       scrollbar_dragging;
    float      scrollbar_drag_offset;
    FlangeRect last_track_rect;
    FlangeRect last_thumb_rect;
    float      last_max_scroll;
    float      last_thumb_travel;
    uint32_t win_w;
    uint32_t win_h;
    bool     quit;
} AppState;

typedef struct {
    FlangeQuad   quads[MAX_QUADS_CAP];
    uint32_t     quad_count;
    FlangeGlyph  glyphs[MAX_GLYPHS_CAP];
    uint32_t     glyph_count;
    FlangeDrawCmd cmds[MAX_CMDS_CAP];
    uint32_t     cmd_count;
} FrameBuilder;

static uint32_t float_bits(float v) {
    uint32_t out = 0;
    memcpy(&out, &v, sizeof(out));
    return out;
}

static Palette make_palette(bool dark) {
    if (dark) {
        return (Palette){
            .bg          = { 0.07f, 0.08f, 0.11f, 1.0f },
            .surface     = { 0.11f, 0.13f, 0.18f, 1.0f },
            .surface_alt = { 0.14f, 0.17f, 0.23f, 1.0f },
            .sidebar     = { 0.09f, 0.11f, 0.15f, 1.0f },
            .border      = { 0.24f, 0.29f, 0.39f, 1.0f },
            .text        = { 0.94f, 0.96f, 0.99f, 1.0f },
            .text_muted  = { 0.65f, 0.71f, 0.82f, 1.0f },
            .accent      = { 0.26f, 0.61f, 0.96f, 1.0f },
            .accent_2    = { 0.52f, 0.32f, 0.92f, 1.0f },
            .btn_bg      = { 0.16f, 0.19f, 0.27f, 1.0f },
            .btn_hover   = { 0.22f, 0.27f, 0.38f, 1.0f },
            .btn_press   = { 0.26f, 0.52f, 0.86f, 1.0f },
            .shadow      = { 0.00f, 0.00f, 0.00f, 0.52f },
            .backdrop    = { 0.02f, 0.03f, 0.05f, 0.60f },
        };
    }
    return (Palette){
        .bg          = { 0.93f, 0.95f, 0.97f, 1.0f },
        .surface     = { 0.99f, 0.99f, 1.00f, 1.0f },
        .surface_alt = { 0.95f, 0.96f, 0.99f, 1.0f },
        .sidebar     = { 0.90f, 0.92f, 0.96f, 1.0f },
        .border      = { 0.74f, 0.79f, 0.86f, 1.0f },
        .text        = { 0.10f, 0.12f, 0.18f, 1.0f },
        .text_muted  = { 0.36f, 0.42f, 0.52f, 1.0f },
        .accent      = { 0.12f, 0.46f, 0.88f, 1.0f },
        .accent_2    = { 0.42f, 0.22f, 0.82f, 1.0f },
        .btn_bg      = { 0.85f, 0.88f, 0.93f, 1.0f },
        .btn_hover   = { 0.78f, 0.83f, 0.90f, 1.0f },
        .btn_press   = { 0.18f, 0.50f, 0.90f, 1.0f },
        .shadow      = { 0.10f, 0.14f, 0.22f, 0.22f },
        .backdrop    = { 0.05f, 0.07f, 0.12f, 0.42f },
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

static void push_cmd_glyphs(FrameBuilder *fb, uint32_t first, uint32_t count, uint32_t clip_id) {
    if (count > 0 && fb->cmd_count < MAX_CMDS_CAP) {
        fb->cmds[fb->cmd_count++] = (FlangeDrawCmd){
            .kind    = FLANGE_DRAW_CMD_GLYPHS,
            .first   = first,
            .count   = count,
            .clip_id = clip_id,
        };
    }
}

static void push_cmd_image(FrameBuilder *fb, FlangeHandle img, FlangeRect bounds,
                           const float radii[4], uint32_t clip_id) {
    if (fb->cmd_count < MAX_CMDS_CAP) {
        fb->cmds[fb->cmd_count++] = (FlangeDrawCmd){
            .kind         = FLANGE_DRAW_CMD_IMAGES,
            .first        = 0,
            .count        = 1,
            .clip_id      = clip_id,
            .image_handle = img,
            .bounds       = bounds,
            .uv           = { 0.0f, 0.0f, 1.0f, 1.0f },
            .corner_radii = { radii[0], radii[1], radii[2], radii[3] },
            .tint         = { 1.0f, 1.0f, 1.0f, 1.0f },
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

static void generate_procedural_texture(uint8_t *rgba, uint32_t w, uint32_t h) {
    for (uint32_t y = 0; y < h; y++) {
        for (uint32_t x = 0; x < w; x++) {
            float u = (float)x / (float)(w > 1 ? w - 1 : 1);
            float v = (float)y / (float)(h > 1 ? h - 1 : 1);
            bool check = (((x / 16u) + (y / 16u)) & 1u) != 0u;
            float wave = 0.5f + 0.5f * sinf((u * 6.28318f) + (v * 3.14159f));
            float r = 0.14f + 0.72f * u;
            float g = 0.28f + 0.58f * v * wave;
            float b = 0.52f + 0.44f * (1.0f - u);
            if (check) {
                r *= 0.80f;
                g *= 0.80f;
                b *= 0.80f;
            }
            size_t idx = ((size_t)y * w + x) * 4u;
            rgba[idx + 0] = (uint8_t)(r * 255.0f);
            rgba[idx + 1] = (uint8_t)(g * 255.0f);
            rgba[idx + 2] = (uint8_t)(b * 255.0f);
            rgba[idx + 3] = 255u;
        }
    }
}

static void on_file_dialog_done(void *userdata, const char *const *filelist, int filter) {
    (void)filter;
    AppState *app = (AppState *)userdata;
    if (!app) {
        return;
    }
    if (!filelist || !filelist[0]) {
        snprintf(app->status_note, sizeof(app->status_note), "File dialog cancelled.");
        return;
    }
    snprintf(app->last_file, sizeof(app->last_file), "%s", filelist[0]);
    snprintf(app->status_note, sizeof(app->status_note), "Selected: %.100s", filelist[0]);
}

static uint32_t host_shape_text(void *user_data, const char *utf8,
                                float x, float baseline_y, FlangeColor color,
                                FlangeGlyph *out_glyphs, uint32_t max_glyphs) {
    FlangeContext *ctx = (FlangeContext *)user_data;
    return flange_shape_text(ctx, utf8, x, baseline_y, color, out_glyphs, max_glyphs);
}

static const char *const k_formulas[] = {
    "\\frac{-b \\pm \\sqrt{b^2 - 4ac}}{2a}",
    "\\sum_{i=1}^{n} i = \\frac{n(n+1)}{2}",
    "\\int_0^{\\infty} e^{-x^2} dx = \\frac{\\sqrt{\\pi}}{2}",
};

static void unload_tex_module(AppState *app) {
    if (app->tex_mod) {
        const FlangeModuleVTable *vt = flange_module_get_vtable(app->tex_mod);
        if (vt && vt->shutdown && app->tex_state) {
            vt->shutdown(app->tex_state);
        }
        flange_module_unload(app->tex_mod);
        app->tex_mod = NULL;
    }
    app->tex_state = NULL;
    app->tex_iface = NULL;
    app->tex_loaded = false;
}

static void probe_tex_module(AppState *app, FlangeContext *ctx) {
    unload_tex_module(app);

    static const char *const candidates[] = {
        "build/modules/tex/libflange_tex.so",
        "modules/tex/libflange_tex.so",
        "./libflange_tex.so",
        "libflange_tex.so",
    };

    FlangeModuleHost host = {
        .user_data  = ctx,
        .shape_text = host_shape_text,
    };

    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        FlangeLoadedModule *mod = NULL;
        if (flange_module_load(candidates[i], &host, &mod) == FLANGE_OK && mod) {
            const FlangeModuleVTable *vt = flange_module_get_vtable(mod);
            const FlangeTexInterface *tex =
                (const FlangeTexInterface *)flange_module_query_interface(
                    mod, FLANGE_TEX_INTERFACE_NAME);
            void *state = NULL;
            if (vt && vt->init && tex && tex->layout_math &&
                vt->init(&host, &state) == FLANGE_OK) {
                app->tex_mod = mod;
                app->tex_iface = tex;
                app->tex_state = state;
                app->tex_loaded = true;
                snprintf(app->tex_status, sizeof(app->tex_status),
                         "tex: loaded (%s)", tex->has_ot_math ? "OT MATH" : "basic");
                return;
            }
            flange_module_unload(mod);
        }
    }
    snprintf(app->tex_status, sizeof(app->tex_status), "tex: unavailable (optional)");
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

static void draw_button(FrameBuilder *fb, FlangeContext *ctx, FlangeHandle font,
                        const FlangeLayoutBox *box, const char *label,
                        const Palette *pal) {
    if (!box->found) {
        return;
    }
    FlangeColor bg = pal->btn_bg;
    if (box->pressed) {
        bg = pal->btn_press;
    } else if (box->hovered) {
        bg = pal->btn_hover;
    }
    push_quad(fb, (FlangeQuad){
        .bounds        = box->rect,
        .corner_radii  = { 8.0f, 8.0f, 8.0f, 8.0f },
        .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
        .bg_color      = bg,
        .border_color  = box->hovered ? pal->accent : pal->border,
        .clip_id       = box->clip_id,
    });
    float text_w = 0.0f, text_h = 0.0f;
    flange_measure_text(ctx, font, label, &text_w, &text_h);
    float tx = box->rect.x + 12.0f;
    float ty = box->rect.y + (box->rect.h + text_h * 0.55f) * 0.5f;
    FlangeColor fg = box->pressed ? (FlangeColor){ 1.0f, 1.0f, 1.0f, 1.0f } : pal->text;
    push_text_ellipsized(fb, ctx, font, label, tx, ty, box->rect.w - 24.0f, fg);
}

static void set_layout_scroll_y(FlangeLayout *layout, uint64_t id, float sy) {
    for (uint32_t i = 0; i < FLANGE_LAYOUT_MAX_SCROLL; i++) {
        FlangeScrollState *s = &layout->scroll_states[i];
        if (s->used && s->id == id) {
            s->scroll_y = sy;
            return;
        }
    }
    for (uint32_t i = 0; i < FLANGE_LAYOUT_MAX_SCROLL; i++) {
        FlangeScrollState *s = &layout->scroll_states[i];
        if (!s->used) {
            s->id = id;
            s->scroll_x = 0.0f;
            s->scroll_y = sy;
            s->used = true;
            return;
        }
    }
}

static bool point_in_rect(float px, float py, FlangeRect r) {
    return px >= r.x && px <= r.x + r.w && py >= r.y && py <= r.y + r.h;
}

static void pop_utf8_char(char *buf, size_t *len) {
    if (*len == 0) {
        return;
    }
    size_t i = *len - 1;
    while (i > 0 && ((unsigned char)buf[i] & 0xC0u) == 0x80u) {
        i--;
    }
    buf[i] = '\0';
    *len = i;
}

int main(void) {
    flange_set_app_metadata("Flange Showcase", "0.1.0", "org.flange.showcase");

    AppState app = {
        .win_w = 1080,
        .win_h = 700,
        .dark_theme = (flange_get_system_theme() != FLANGE_THEME_LIGHT),
    };
    snprintf(app.status_note, sizeof(app.status_note), "Ready. Scroll the main panel or click buttons.");
    snprintf(app.typed_text, sizeof(app.typed_text), "Type UTF-8 here...");
    app.typed_len = strlen(app.typed_text);
    snprintf(app.tex_status, sizeof(app.tex_status), "tex: loading...");

    FlangeConfig cfg = {
        .title       = "libflange — 07 Showcase (Weeks 7-14 & Phase 3)",
        .width       = app.win_w,
        .height      = app.win_h,
        .max_fps     = 0,
        .transparent = false,
    };

    FlangeContext *ctx = NULL;
    FlangeResult res = flange_create(&cfg, &ctx);
    if (res != FLANGE_OK) {
        fprintf(stderr, "flange_create failed: %d\n", (int)res);
        return 1;
    }

    probe_tex_module(&app, ctx);

    /* Multi-font: primary + monospace */
    FlangeHandle primary_font = flange_font_primary(ctx);
    FlangeHandle mono_font = primary_font;
    if (flange_font_load_family(ctx, "monospace", 15, 1.0f, &mono_font) != FLANGE_OK) {
        mono_font = primary_font;
    }

    /* Procedural RGBA8 texture */
    enum { TEX_W = 192, TEX_H = 128 };
    uint8_t tex_pixels[TEX_W * TEX_H * 4];
    generate_procedural_texture(tex_pixels, TEX_W, TEX_H);
    FlangeHandle tex_handle = { 0, 0 };
    if (flange_image_create(ctx, TEX_W, TEX_H, tex_pixels, &tex_handle) != FLANGE_OK) {
        tex_handle = (FlangeHandle){ 0, 0 };
    }

    /* Caller-owned layout & frame arenas */
    size_t layout_arena_bytes = flange_layout_arena_size(LAYOUT_NODES, LAYOUT_CLIPS);
    void *layout_arena = calloc(1, layout_arena_bytes);
    uint8_t *frame_arena = calloc(1, ARENA_CAPACITY);
    FrameBuilder *fb = calloc(1, sizeof(FrameBuilder));
    if (!layout_arena || !frame_arena || !fb) {
        fprintf(stderr, "Out of memory allocating showcase arenas.\n");
        free(fb);
        free(frame_arena);
        free(layout_arena);
        if (tex_handle.generation != 0) {
            flange_image_destroy(ctx, tex_handle);
        }
        flange_destroy(ctx);
        if (app.tex_mod) {
            flange_module_unload(app.tex_mod);
        }
        return 1;
    }

    FlangeLayout layout;
    if (flange_layout_init(&layout, layout_arena, layout_arena_bytes,
                           LAYOUT_NODES, LAYOUT_CLIPS) != FLANGE_OK) {
        fprintf(stderr, "flange_layout_init failed.\n");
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
        app.scroll_dx = 0.0f;
        app.scroll_dy = 0.0f;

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
                    snprintf(app.status_note, sizeof(app.status_note),
                             "System theme changed: %s", app.dark_theme ? "dark" : "light");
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
                case FLANGE_EVENT_MOUSE_WHEEL:
                    app.scroll_dx += ev.dx * 28.0f;
                    app.scroll_dy += ev.dy * 28.0f;
                    break;
                case FLANGE_EVENT_KEY_DOWN:
                    if (ev.keysym == 27u) { /* ESC */
                        if (app.modal_open) {
                            app.modal_open = false;
                        } else {
                            app.quit = true;
                        }
                    } else if (ev.keysym == 8u) { /* Backspace */
                        pop_utf8_char(app.typed_text, &app.typed_len);
                    }
                    break;
                case FLANGE_EVENT_TEXT_INPUT: {
                    size_t add = strlen(ev.text);
                    if (add > 0 && app.typed_len + add < sizeof(app.typed_text)) {
                        memcpy(app.typed_text + app.typed_len, ev.text, add);
                        app.typed_len += add;
                        app.typed_text[app.typed_len] = '\0';
                    }
                    break;
                }
                default:
                    break;
            }
        }

        /* Handle interactive vertical scrollbar press/drag BEFORE layout */
        if (app.mouse_released) {
            app.scrollbar_dragging = false;
        }
        bool over_thumb = (app.last_max_scroll > 0.5f) &&
                          point_in_rect(app.mouse_x, app.mouse_y, app.last_thumb_rect);
        bool over_track = (app.last_max_scroll > 0.5f) &&
                          point_in_rect(app.mouse_x, app.mouse_y, app.last_track_rect);
        if (app.mouse_pressed && app.last_max_scroll > 0.5f) {
            if (over_thumb) {
                app.scrollbar_dragging = true;
                app.scrollbar_drag_offset = app.mouse_y - app.last_thumb_rect.y;
            } else if (over_track) {
                app.scrollbar_dragging = true;
                app.scrollbar_drag_offset = app.last_thumb_rect.h * 0.5f;
            }
        }
        if (app.scrollbar_dragging && app.mouse_down && app.last_thumb_travel > 0.0f) {
            float desired_y = app.mouse_y - app.scrollbar_drag_offset;
            float t = (desired_y - app.last_track_rect.y) / app.last_thumb_travel;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            set_layout_scroll_y(&layout, ID_SCROLL_PANEL, t * app.last_max_scroll);
        }

        /* Build Flexbox 2D layout */
        FlangeLayoutInput l_in = {
            .mouse_x        = app.mouse_x,
            .mouse_y        = app.mouse_y,
            .scroll_dx      = app.scroll_dx,
            .scroll_dy      = app.scroll_dy,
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

        /* Header */
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){
            .id = ID_HEADER, .height = 54.0f,
        });

        /* Body: Sidebar + Main */
        flange_layout_open(&layout, &(FlangeLayoutStyle){
            .id = ID_BODY, .dir = FLANGE_DIR_ROW,
            .align = FLANGE_ALIGN_STRETCH,
            .grow = 1.0f,
        });

        float sidebar_w = 236.0f;
        if ((float)app.win_w < 720.0f) {
            sidebar_w = fminf(236.0f, fmaxf(140.0f, (float)app.win_w * 0.30f));
        }

        flange_layout_open(&layout, &(FlangeLayoutStyle){
            .id = ID_SIDEBAR, .dir = FLANGE_DIR_COLUMN,
            .align = FLANGE_ALIGN_STRETCH,
            .width = sidebar_w,
            .padding = { 16.0f, 14.0f, 16.0f, 14.0f }, .gap = 10.0f,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_BTN_FILE,  .height = 42.0f, .interactive = true });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_BTN_CLIP,  .height = 42.0f, .interactive = true });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_BTN_THEME, .height = 42.0f, .interactive = true });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_BTN_MODAL, .height = 42.0f, .interactive = true });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_BTN_TEX,   .height = 42.0f, .interactive = true });
        flange_layout_close(&layout); /* SIDEBAR */

        /* Main scrollable panel */
        flange_layout_open(&layout, &(FlangeLayoutStyle){
            .id = ID_SCROLL_PANEL, .dir = FLANGE_DIR_COLUMN,
            .align = FLANGE_ALIGN_STRETCH,
            .grow = 1.0f,
            .padding = { 20.0f, 24.0f, 24.0f, 24.0f }, .gap = 18.0f,
            .scroll_y = true,
        });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_CARD_GRADIENT, .height = 120.0f });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_CARD_MATH,     .height = 152.0f });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_CARD_TEX,      .height = 172.0f });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_CARD_BORDERS,  .height = 120.0f });
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){ .id = ID_CARD_INPUT,    .height = 120.0f, .interactive = true });
        flange_layout_close(&layout); /* SCROLL_PANEL */

        flange_layout_close(&layout); /* BODY */

        /* Status bar */
        flange_layout_leaf(&layout, &(FlangeLayoutStyle){
            .id = ID_STATUS_BAR, .height = 34.0f,
        });

        flange_layout_close(&layout); /* ROOT */
        flange_layout_end(&layout);

        /* Handle clicks */
        if (flange_layout_is_clicked(&layout, ID_BTN_FILE)) {
            static const FlangeFileFilter filters[] = {
                { "All files", "*" },
                { "Images", "png;jpg;webp" },
            };
            flange_show_file_dialog(ctx, FLANGE_DIALOG_OPEN_FILE, filters, 2,
                                    NULL, false, on_file_dialog_done, &app);
            snprintf(app.status_note, sizeof(app.status_note), "Opening native XDG file dialog...");
        }
        if (flange_layout_is_clicked(&layout, ID_BTN_CLIP)) {
            flange_set_clipboard("libflange showcase clipboard payload!");
            snprintf(app.status_note, sizeof(app.status_note), "Copied text to system clipboard.");
        }
        if (flange_layout_is_clicked(&layout, ID_BTN_THEME)) {
            app.dark_theme = !app.dark_theme;
            snprintf(app.status_note, sizeof(app.status_note),
                     "Theme toggled: %s", app.dark_theme ? "dark" : "light");
        }
        if (flange_layout_is_clicked(&layout, ID_BTN_MODAL)) {
            app.modal_open = !app.modal_open;
        }
        if (flange_layout_is_clicked(&layout, ID_BTN_TEX)) {
            if (!app.tex_loaded) {
                probe_tex_module(&app, ctx);
                snprintf(app.status_note, sizeof(app.status_note), "%s", app.tex_status);
            } else {
                app.formula_idx = (app.formula_idx + 1u) %
                                  (uint32_t)(sizeof(k_formulas) / sizeof(k_formulas[0]));
                snprintf(app.status_note, sizeof(app.status_note),
                         "TeX formula %u: %s", app.formula_idx + 1u, k_formulas[app.formula_idx]);
            }
        }

        /* Query boxes */
        FlangeLayoutBox b_header = {0}, b_sidebar = {0}, b_scroll = {0}, b_status = {0};
        FlangeLayoutBox b_btn_file = {0}, b_btn_clip = {0}, b_btn_theme = {0};
        FlangeLayoutBox b_btn_modal = {0}, b_btn_tex = {0};
        FlangeLayoutBox b_card_grad = {0}, b_card_math = {0}, b_card_tex = {0}, b_card_borders = {0}, b_card_input = {0};
        flange_layout_get_box(&layout, ID_HEADER, &b_header);
        flange_layout_get_box(&layout, ID_SIDEBAR, &b_sidebar);
        flange_layout_get_box(&layout, ID_SCROLL_PANEL, &b_scroll);
        flange_layout_get_box(&layout, ID_STATUS_BAR, &b_status);
        flange_layout_get_box(&layout, ID_BTN_FILE, &b_btn_file);
        flange_layout_get_box(&layout, ID_BTN_CLIP, &b_btn_clip);
        flange_layout_get_box(&layout, ID_BTN_THEME, &b_btn_theme);
        flange_layout_get_box(&layout, ID_BTN_MODAL, &b_btn_modal);
        flange_layout_get_box(&layout, ID_BTN_TEX, &b_btn_tex);
        flange_layout_get_box(&layout, ID_CARD_GRADIENT, &b_card_grad);
        flange_layout_get_box(&layout, ID_CARD_MATH, &b_card_math);
        flange_layout_get_box(&layout, ID_CARD_TEX, &b_card_tex);
        flange_layout_get_box(&layout, ID_CARD_BORDERS, &b_card_borders);
        flange_layout_get_box(&layout, ID_CARD_INPUT, &b_card_input);

        /* Compute vertical scrollbar geometry for ID_SCROLL_PANEL */
        const float scroll_pad_v = 20.0f + 24.0f; /* top + bottom padding of ID_SCROLL_PANEL */
        float content_h = b_scroll.content_h + scroll_pad_v;
        float max_scroll = b_scroll.found ? fmaxf(0.0f, content_h - b_scroll.rect.h) : 0.0f;
        FlangeRect sb_track = {0}, sb_thumb = {0};
        float sb_travel = 0.0f;
        if (b_scroll.found && max_scroll > 0.5f && content_h > 0.0f) {
            float sb_w = 8.0f;
            float margin = 4.0f;
            float track_h = fmaxf(16.0f, b_scroll.rect.h - margin * 2.0f);
            float thumb_h = fmaxf(28.0f, track_h * (b_scroll.rect.h / content_h));
            if (thumb_h > track_h) thumb_h = track_h;
            sb_travel = fmaxf(0.0f, track_h - thumb_h);
            float ratio = b_scroll.scroll_y / max_scroll;
            if (ratio < 0.0f) ratio = 0.0f;
            if (ratio > 1.0f) ratio = 1.0f;
            sb_track = (FlangeRect){
                b_scroll.rect.x + b_scroll.rect.w - sb_w - margin,
                b_scroll.rect.y + margin,
                sb_w,
                track_h,
            };
            sb_thumb = (FlangeRect){
                sb_track.x,
                sb_track.y + ratio * sb_travel,
                sb_w,
                thumb_h,
            };
        }
        app.last_track_rect = sb_track;
        app.last_thumb_rect = sb_thumb;
        app.last_max_scroll = max_scroll;
        app.last_thumb_travel = sb_travel;

        bool sb_hover = (max_scroll > 0.5f) &&
                        (point_in_rect(app.mouse_x, app.mouse_y, sb_thumb) ||
                         point_in_rect(app.mouse_x, app.mouse_y, sb_track));

        /* Native cursor feedback */
        bool over_btn = b_btn_file.hovered || b_btn_clip.hovered ||
                        b_btn_theme.hovered || b_btn_modal.hovered || b_btn_tex.hovered ||
                        sb_hover || app.scrollbar_dragging;
        if (over_btn) {
            flange_set_cursor(FLANGE_CURSOR_POINTER);
        } else if (b_card_input.hovered) {
            flange_set_cursor(FLANGE_CURSOR_TEXT);
        } else {
            flange_set_cursor(FLANGE_CURSOR_DEFAULT);
        }

        if (b_card_input.found) {
            flange_set_text_input_area(ctx,
                                       (int)b_card_input.rect.x, (int)b_card_input.rect.y,
                                       (int)b_card_input.rect.w, (int)b_card_input.rect.h,
                                       (int)app.typed_len);
        }

        /* Modal close hit-test (when open) */
        FlangeRect modal_rect = {
            .x = (float)app.win_w * 0.5f - 210.0f,
            .y = (float)app.win_h * 0.5f - 105.0f,
            .w = 420.0f,
            .h = 210.0f,
        };
        FlangeRect modal_btn = {
            .x = modal_rect.x + modal_rect.w - 116.0f,
            .y = modal_rect.y + modal_rect.h - 52.0f,
            .w = 96.0f,
            .h = 34.0f,
        };
        bool modal_btn_hover = app.modal_open &&
                               app.mouse_x >= modal_btn.x && app.mouse_x <= modal_btn.x + modal_btn.w &&
                               app.mouse_y >= modal_btn.y && app.mouse_y <= modal_btn.y + modal_btn.h;
        if (modal_btn_hover && app.mouse_released) {
            app.modal_open = false;
        }

        /* Build Z-ordered draw commands */
        memset(fb, 0, sizeof(*fb));
        Palette pal = make_palette(app.dark_theme);

        uint32_t q_base_start = fb->quad_count;
        /* Background */
        push_quad(fb, (FlangeQuad){
            .bounds   = { 0.0f, 0.0f, (float)app.win_w, (float)app.win_h },
            .bg_color = pal.bg,
        });
        /* Header */
        if (b_header.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_header.rect,
                .border_widths = { 0.0f, 0.0f, 1.0f, 0.0f },
                .bg_color      = pal.surface,
                .border_color  = pal.border,
            });
        }
        /* Sidebar */
        if (b_sidebar.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_sidebar.rect,
                .border_widths = { 0.0f, 1.0f, 0.0f, 0.0f },
                .bg_color      = pal.sidebar,
                .border_color  = pal.border,
            });
        }
        /* Status bar */
        if (b_status.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_status.rect,
                .border_widths = { 1.0f, 0.0f, 0.0f, 0.0f },
                .bg_color      = pal.surface,
                .border_color  = pal.border,
            });
        }

        /* Sidebar buttons */
        draw_button(fb, ctx, primary_font, &b_btn_file,  "Open File Dialog", &pal);
        draw_button(fb, ctx, primary_font, &b_btn_clip,  "Copy Clipboard",   &pal);
        draw_button(fb, ctx, primary_font, &b_btn_theme, app.dark_theme ? "Switch to Light" : "Switch to Dark", &pal);
        draw_button(fb, ctx, primary_font, &b_btn_modal, app.modal_open ? "Hide Modal" : "Show Modal", &pal);
        draw_button(fb, ctx, primary_font, &b_btn_tex,   app.tex_loaded ? "Cycle TeX Formula" : "Probe TeX Module", &pal);

        /* Card 1: Shadow + linear gradient */
        if (b_card_grad.found) {
            push_quad(fb, (FlangeQuad){
                .bounds       = { b_card_grad.rect.x, b_card_grad.rect.y + 4.0f, b_card_grad.rect.w, b_card_grad.rect.h },
                .corner_radii = { 14.0f, 14.0f, 14.0f, 14.0f },
                .bg_color     = pal.shadow,
                .clip_id      = b_card_grad.clip_id,
                .flags        = FLANGE_QUAD_FLAG_SHADOW,
                ._pad         = { float_bits(14.0f), float_bits(1.0f) },
            });
            push_quad(fb, (FlangeQuad){
                .bounds       = b_card_grad.rect,
                .corner_radii = { 14.0f, 14.0f, 14.0f, 14.0f },
                .bg_color     = pal.accent,
                .border_color = pal.accent_2,
                .clip_id      = b_card_grad.clip_id,
                .flags        = FLANGE_QUAD_FLAG_GRADIENT,
                ._pad         = { float_bits(0.45f), 0u },
            });
        }

        /* Card 1b: Live TeX Formula (libflange_tex.so) background */
        if (b_card_math.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_card_math.rect,
                .corner_radii  = { 14.0f, 14.0f, 14.0f, 14.0f },
                .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
                .bg_color      = pal.surface,
                .border_color  = app.tex_loaded ? pal.accent_2 : pal.border,
                .clip_id       = b_card_math.clip_id,
            });
        }

        /* Card 2: Procedural RGBA8 texture with rounded SDF corners */
        FlangeRect img_rect = { 0.0f, 0.0f, 0.0f, 0.0f };
        uint32_t img_clip = 0;
        if (b_card_tex.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_card_tex.rect,
                .corner_radii  = { 14.0f, 14.0f, 14.0f, 14.0f },
                .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
                .bg_color      = pal.surface,
                .border_color  = pal.border,
                .clip_id       = b_card_tex.clip_id,
            });
            float draw_tex_w = (float)TEX_W;
            if (b_card_tex.rect.w - 36.0f < draw_tex_w) {
                draw_tex_w = fmaxf(64.0f, b_card_tex.rect.w - 36.0f);
            }
            img_rect = (FlangeRect){
                b_card_tex.rect.x + 18.0f,
                b_card_tex.rect.y + 22.0f,
                draw_tex_w,
                (float)TEX_H,
            };
            img_clip = b_card_tex.clip_id;
        }

        /* Card 3: Individual border widths (T,R,B,L) */
        if (b_card_borders.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_card_borders.rect,
                .corner_radii  = { 12.0f, 12.0f, 12.0f, 12.0f },
                .border_widths = { 4.0f, 1.0f, 2.0f, 8.0f },
                .bg_color      = pal.surface_alt,
                .border_color  = pal.accent,
                .clip_id       = b_card_borders.clip_id,
            });
        }

        /* Card 4: UTF-8 TEXT_INPUT echo box */
        if (b_card_input.found) {
            push_quad(fb, (FlangeQuad){
                .bounds        = b_card_input.rect,
                .corner_radii  = { 12.0f, 12.0f, 12.0f, 12.0f },
                .border_widths = { 1.5f, 1.5f, 1.5f, 1.5f },
                .bg_color      = pal.surface,
                .border_color  = b_card_input.hovered ? pal.accent : pal.border,
                .clip_id       = b_card_input.clip_id,
            });
        }
        /* Scrollbar track + thumb (when content overflows) */
        if (max_scroll > 0.5f) {
            FlangeColor track_col = app.dark_theme
                ? (FlangeColor){ 1.0f, 1.0f, 1.0f, 0.06f }
                : (FlangeColor){ 0.0f, 0.0f, 0.0f, 0.07f };
            FlangeColor thumb_col = app.scrollbar_dragging
                ? pal.accent
                : (sb_hover ? pal.text_muted
                            : (app.dark_theme ? (FlangeColor){ 1.0f, 1.0f, 1.0f, 0.24f }
                                              : (FlangeColor){ 0.0f, 0.0f, 0.0f, 0.24f }));
            push_quad(fb, (FlangeQuad){
                .bounds       = sb_track,
                .corner_radii = { 4.0f, 4.0f, 4.0f, 4.0f },
                .bg_color     = track_col,
            });
            push_quad(fb, (FlangeQuad){
                .bounds       = sb_thumb,
                .corner_radii = { 4.0f, 4.0f, 4.0f, 4.0f },
                .bg_color     = thumb_col,
            });
        }

        push_cmd_quads(fb, q_base_start, fb->quad_count - q_base_start);

        /* Layer 2: Procedural image over Card 2 */
        if (tex_handle.generation != 0 && b_card_tex.found) {
            static const float img_radii[4] = { 12.0f, 12.0f, 12.0f, 12.0f };
            push_cmd_image(fb, tex_handle, img_rect, img_radii, img_clip);
        }

        /* Layer 3a: Unclipped chrome text (sidebar buttons + header + status bar) */
        uint32_t g_chrome = 0;
        if (b_header.found) {
            float tag_w = 0.0f, tag_h = 0.0f;
            flange_measure_text(ctx, mono_font, app.tex_status, &tag_w, &tag_h);
            bool show_tag = (b_header.rect.w > tag_w + 140.0f);
            float title_max_w = show_tag ? (b_header.rect.w - tag_w - 52.0f) : (b_header.rect.w - 36.0f);
            push_text_ellipsized(fb, ctx, primary_font,
                                 "libflange Showcase — Weeks 7-14 & Phase 3",
                                 b_header.rect.x + 18.0f, b_header.rect.y + 34.0f,
                                 title_max_w, pal.text);
            if (show_tag) {
                push_text(fb, ctx, mono_font, app.tex_status,
                          b_header.rect.x + b_header.rect.w - tag_w - 18.0f,
                          b_header.rect.y + 33.0f, pal.text_muted);
            }
        }
        if (b_status.found) {
            FlangeGpuTimestamps ts = {0};
            char status_line[256];
            if (flange_get_gpu_timestamps(ctx, &ts) == FLANGE_OK && ts.valid) {
                snprintf(status_line, sizeof(status_line),
                         "GPU total: %.1f us (quads %.1f | text %.1f | img %.1f)  |  %s",
                         ts.total_us, ts.quads_us, ts.text_us, ts.images_us, app.status_note);
            } else {
                snprintf(status_line, sizeof(status_line),
                         "GPU timestamps warming up...  |  %s", app.status_note);
            }
            push_text_ellipsized(fb, ctx, mono_font, status_line,
                                 b_status.rect.x + 14.0f, b_status.rect.y + 21.0f,
                                 b_status.rect.w - 28.0f, pal.text_muted);
        }
        push_cmd_glyphs(fb, g_chrome, fb->glyph_count - g_chrome, 0);

        /* Layer 3b: Scrollable clipped card text */
        uint32_t g_cards = fb->glyph_count;
        FlangeColor white = { 1.0f, 1.0f, 1.0f, 1.0f };
        if (b_card_grad.found) {
            float cw = b_card_grad.rect.w - 44.0f;
            push_text_ellipsized(fb, ctx, primary_font, "Uber-Quad v2: Analytical Shadow + Gradient",
                                 b_card_grad.rect.x + 22.0f, b_card_grad.rect.y + 44.0f, cw, white);
            push_text_ellipsized(fb, ctx, mono_font, "FLANGE_QUAD_FLAG_SHADOW | FLANGE_QUAD_FLAG_GRADIENT | sRGB->Linear",
                                 b_card_grad.rect.x + 22.0f, b_card_grad.rect.y + 80.0f, cw, white);
        }
        if (b_card_math.found) {
            const char *formula = k_formulas[app.formula_idx];
            float cw = b_card_math.rect.w - 44.0f;
            push_text_ellipsized(fb, ctx, primary_font, "TeX Formula (libflange_tex.so)",
                                 b_card_math.rect.x + 22.0f, b_card_math.rect.y + 34.0f, cw, pal.text);
            if (app.tex_loaded && app.tex_iface && app.tex_iface->layout_math) {
                FlangeTexLayoutParams tp = {
                    .x            = b_card_math.rect.x + 28.0f,
                    .y            = b_card_math.rect.y + 92.0f,
                    .font_size_px = 22.0f,
                    .color        = pal.accent,
                    .clip_id      = b_card_math.clip_id,
                };
                FlangeTexMetrics tm = {0};
                uint32_t q_math_start = fb->quad_count;
                uint32_t q_avail = MAX_QUADS_CAP - fb->quad_count;
                uint32_t g_avail = MAX_GLYPHS_CAP - fb->glyph_count;
                if (app.tex_iface->layout_math(
                        app.tex_state,
                        formula, &tp,
                        fb->quads + fb->quad_count, q_avail,
                        fb->glyphs + fb->glyph_count, g_avail,
                        &tm) == FLANGE_OK) {
                    fb->quad_count += tm.quads_written;
                    fb->glyph_count += tm.glyphs_written;
                    push_cmd_quads(fb, q_math_start, tm.quads_written);
                }
            } else {
                push_text_ellipsized(fb, ctx, mono_font,
                                     "libflange_tex.so not loaded (build with -DFLANGE_BUILD_TEX=ON)",
                                     b_card_math.rect.x + 28.0f, b_card_math.rect.y + 88.0f, cw, pal.text_muted);
            }
            push_text_ellipsized(fb, ctx, mono_font, formula,
                                 b_card_math.rect.x + 28.0f, b_card_math.rect.y + 132.0f, cw, pal.text_muted);
        }
        if (b_card_tex.found) {
            float tx = img_rect.x + img_rect.w + 22.0f;
            float avail_w = (b_card_tex.rect.x + b_card_tex.rect.w - 18.0f) - tx;
            if (avail_w > 48.0f) {
                push_text_ellipsized(fb, ctx, primary_font, "Procedural RGBA8 Texture",
                                     tx, b_card_tex.rect.y + 52.0f, avail_w, pal.text);
                push_text_ellipsized(fb, ctx, mono_font, "flange_image_create + rounded SDF",
                                     tx, b_card_tex.rect.y + 86.0f, avail_w, pal.text_muted);
                push_text_ellipsized(fb, ctx, mono_font, "Clipped automatically by scroll panel",
                                     tx, b_card_tex.rect.y + 114.0f, avail_w, pal.text_muted);
            }
        }
        if (b_card_borders.found) {
            float cw = b_card_borders.rect.w - 48.0f;
            push_text_ellipsized(fb, ctx, primary_font, "Individual Border Widths (4, 1, 2, 8 px)",
                                 b_card_borders.rect.x + 24.0f, b_card_borders.rect.y + 48.0f, cw, pal.text);
            push_text_ellipsized(fb, ctx, mono_font,
                                 b_scroll.scrolled ? "scroll_y active (clip_id applied)" : "Scroll wheel here to test clipping",
                                 b_card_borders.rect.x + 24.0f, b_card_borders.rect.y + 86.0f, cw, pal.text_muted);
        }
        if (b_card_input.found) {
            float cw = b_card_input.rect.w - 44.0f;
            push_text_ellipsized(fb, ctx, primary_font, "Live UTF-8 TEXT_INPUT (Backspace supported)",
                                 b_card_input.rect.x + 22.0f, b_card_input.rect.y + 44.0f, cw, pal.text);
            push_text_ellipsized(fb, ctx, mono_font, app.typed_text,
                                 b_card_input.rect.x + 22.0f, b_card_input.rect.y + 84.0f, cw, pal.accent);
        }
        push_cmd_glyphs(fb, g_cards, fb->glyph_count - g_cards, b_scroll.clip_id);

        /* Layer 4: Toggleable Z-order Modal drawn OVER text & images */
        if (app.modal_open) {
            uint32_t q_modal = fb->quad_count;
            push_quad(fb, (FlangeQuad){
                .bounds   = { 0.0f, 0.0f, (float)app.win_w, (float)app.win_h },
                .bg_color = pal.backdrop,
            });
            push_quad(fb, (FlangeQuad){
                .bounds       = { modal_rect.x, modal_rect.y + 6.0f, modal_rect.w, modal_rect.h },
                .corner_radii = { 16.0f, 16.0f, 16.0f, 16.0f },
                .bg_color     = pal.shadow,
                .flags        = FLANGE_QUAD_FLAG_SHADOW,
                ._pad         = { float_bits(22.0f), float_bits(4.0f) },
            });
            push_quad(fb, (FlangeQuad){
                .bounds        = modal_rect,
                .corner_radii  = { 16.0f, 16.0f, 16.0f, 16.0f },
                .border_widths = { 1.5f, 1.5f, 1.5f, 1.5f },
                .bg_color      = pal.surface,
                .border_color  = pal.accent,
            });
            push_quad(fb, (FlangeQuad){
                .bounds        = modal_btn,
                .corner_radii  = { 8.0f, 8.0f, 8.0f, 8.0f },
                .border_widths = { 1.0f, 1.0f, 1.0f, 1.0f },
                .bg_color      = modal_btn_hover ? pal.accent_2 : pal.accent,
                .border_color  = pal.accent,
            });
            push_cmd_quads(fb, q_modal, fb->quad_count - q_modal);

            uint32_t g_modal = fb->glyph_count;
            push_text(fb, ctx, primary_font, "Z-Order Modal Overlay",
                      modal_rect.x + 24.0f, modal_rect.y + 44.0f, pal.text);
            push_text(fb, ctx, mono_font, "Submitted via flange_submit_frame_ordered()",
                      modal_rect.x + 24.0f, modal_rect.y + 84.0f, pal.text_muted);
            push_text(fb, ctx, mono_font, "Drawn AFTER base quads, image & text.",
                      modal_rect.x + 24.0f, modal_rect.y + 112.0f, pal.text_muted);
            push_text(fb, ctx, primary_font, "Close",
                      modal_btn.x + 24.0f, modal_btn.y + 23.0f, white);
            push_cmd_glyphs(fb, g_modal, fb->glyph_count - g_modal, 0);
        }

        /* Pack arena */
        uint32_t cursor = 0;
        uint32_t clip_count = 0;
        const FlangeRect *clips = flange_layout_clip_rects(&layout, &clip_count);
        uint32_t clip_offset = cursor;
        if (clip_count > 0 && clips) {
            size_t bytes = (size_t)clip_count * sizeof(FlangeRect);
            memcpy(frame_arena + cursor, clips, bytes);
            cursor += (uint32_t)bytes;
            cursor = (cursor + 15u) & ~15u;
        }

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
            .clip_offset  = clip_offset,
            .clip_count   = clip_count,
        };
        flange_submit_frame_ordered(ctx, &frame, fb->cmds, fb->cmd_count, 0.0f);
    }

    free(fb);
    free(frame_arena);
    free(layout_arena);
    if (tex_handle.generation != 0) {
        flange_image_destroy(ctx, tex_handle);
    }
    unload_tex_module(&app);
    flange_destroy(ctx);
    return 0;
}
