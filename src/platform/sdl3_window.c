#include "flange_events.h"
#include "flange_internal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef FLANGE_HAS_WAYLAND
#include <wayland-client.h>
#endif
#ifdef FLANGE_HAS_X11
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#endif

#define FLANGE_EVENT_QUEUE_CAP 256u

typedef struct {
    FlangeEvent     ring[FLANGE_EVENT_QUEUE_CAP];
    uint32_t        head;
    uint32_t        tail;
    uint32_t        count;
    SDL_Cursor     *cursors[FLANGE_CURSOR_COUNT];
    bool            cursors_ready;
    bool            metadata_set;
    SDL_AtomicInt   redraw_pending;
    SDL_AtomicInt   in_wait;
    Uint64          last_redraw_ns;
    FlangeHitTestFn hit_test_fn;
    void           *hit_test_userdata;
    int32_t         csd_titlebar_h;
    int32_t         csd_resize_border;
    int32_t         csd_exclude_left;
    int32_t         csd_exclude_right;
    bool            blur_enabled;
    float           blur_corner_radius;
    int             blur_last_w;
    int             blur_last_h;
#ifdef FLANGE_HAS_WAYLAND
    struct wl_compositor *wl_compositor;
#endif
} FlangePlatformState;

static FlangePlatformState g_platform = {0};

static void copy_utf8_trunc(char *dst, size_t dst_size, const char *src) {
    if (!dst || dst_size == 0) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t len = strlen(src);
    if (len >= dst_size) {
        len = dst_size - 1u;
        /* Avoid splitting a multi-byte UTF-8 sequence. */
        while (len > 0 && ((unsigned char)src[len] & 0xC0u) == 0x80u) {
            len--;
        }
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static uint32_t translate_mods(SDL_Keymod mod) {
    uint32_t out = FLANGE_MOD_NONE;
    if (mod & SDL_KMOD_SHIFT) out |= FLANGE_MOD_SHIFT;
    if (mod & SDL_KMOD_CTRL)  out |= FLANGE_MOD_CTRL;
    if (mod & SDL_KMOD_ALT)   out |= FLANGE_MOD_ALT;
    if (mod & SDL_KMOD_GUI)   out |= FLANGE_MOD_SUPER;
    if (mod & SDL_KMOD_CAPS)  out |= FLANGE_MOD_CAPS;
    if (mod & SDL_KMOD_NUM)   out |= FLANGE_MOD_NUM;
    return out;
}

static FlangeTheme translate_theme(SDL_SystemTheme theme) {
    switch (theme) {
        case SDL_SYSTEM_THEME_LIGHT: return FLANGE_THEME_LIGHT;
        case SDL_SYSTEM_THEME_DARK:  return FLANGE_THEME_DARK;
        default:                     return FLANGE_THEME_UNKNOWN;
    }
}

static SDL_SystemCursor translate_cursor(FlangeCursor cursor) {
    switch (cursor) {
        case FLANGE_CURSOR_TEXT:        return SDL_SYSTEM_CURSOR_TEXT;
        case FLANGE_CURSOR_WAIT:        return SDL_SYSTEM_CURSOR_WAIT;
        case FLANGE_CURSOR_CROSSHAIR:   return SDL_SYSTEM_CURSOR_CROSSHAIR;
        case FLANGE_CURSOR_PROGRESS:    return SDL_SYSTEM_CURSOR_PROGRESS;
        case FLANGE_CURSOR_NWSE_RESIZE: return SDL_SYSTEM_CURSOR_NWSE_RESIZE;
        case FLANGE_CURSOR_NESW_RESIZE: return SDL_SYSTEM_CURSOR_NESW_RESIZE;
        case FLANGE_CURSOR_EW_RESIZE:   return SDL_SYSTEM_CURSOR_EW_RESIZE;
        case FLANGE_CURSOR_NS_RESIZE:   return SDL_SYSTEM_CURSOR_NS_RESIZE;
        case FLANGE_CURSOR_MOVE:        return SDL_SYSTEM_CURSOR_MOVE;
        case FLANGE_CURSOR_NOT_ALLOWED: return SDL_SYSTEM_CURSOR_NOT_ALLOWED;
        case FLANGE_CURSOR_POINTER:     return SDL_SYSTEM_CURSOR_POINTER;
        case FLANGE_CURSOR_DEFAULT:
        default:                        return SDL_SYSTEM_CURSOR_DEFAULT;
    }
}

static void queue_reset(void) {
    g_platform.head = 0;
    g_platform.tail = 0;
    g_platform.count = 0;
}

static void queue_push(const FlangeEvent *ev) {
    if (!ev || ev->type == FLANGE_EVENT_NONE) {
        return;
    }
    if (ev->type == FLANGE_EVENT_RESIZED) {
        for (uint32_t i = 0; i < g_platform.count; i++) {
            uint32_t idx = (g_platform.head + i) % FLANGE_EVENT_QUEUE_CAP;
            if (g_platform.ring[idx].type == FLANGE_EVENT_RESIZED &&
                g_platform.ring[idx].window_id == ev->window_id) {
                g_platform.ring[idx] = *ev;
                return;
            }
        }
    }
    if (g_platform.count == FLANGE_EVENT_QUEUE_CAP) {
        /* Drop oldest event to keep queue bounded and fresh. */
        g_platform.head = (g_platform.head + 1u) % FLANGE_EVENT_QUEUE_CAP;
        g_platform.count--;
    }
    g_platform.ring[g_platform.tail] = *ev;
    g_platform.tail = (g_platform.tail + 1u) % FLANGE_EVENT_QUEUE_CAP;
    g_platform.count++;
}

static bool queue_pop(FlangeEvent *out_ev) {
    if (!out_ev || g_platform.count == 0) {
        return false;
    }
    *out_ev = g_platform.ring[g_platform.head];
    g_platform.head = (g_platform.head + 1u) % FLANGE_EVENT_QUEUE_CAP;
    g_platform.count--;
    return true;
}

static bool translate_sdl_event(FlangeContext *ctx, const SDL_Event *sdl_ev, FlangeEvent *out) {
    if (!sdl_ev || !out) {
        return false;
    }

    memset(out, 0, sizeof(*out));
    out->timestamp_ns = sdl_ev->common.timestamp;

    if (sdl_ev->type == ctx->wake_event_type) {
        out->type = FLANGE_EVENT_WAKE;
        return true;
    }

    switch (sdl_ev->type) {
        case SDL_EVENT_QUIT:
            ctx->running = false;
            out->type = FLANGE_EVENT_QUIT;
            return true;

        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            out->type = FLANGE_EVENT_QUIT;
            out->window_id = sdl_ev->window.windowID;
            if (!ctx->window || sdl_ev->window.windowID == SDL_GetWindowID(ctx->window)) {
                ctx->running = false;
            }
            return true;

        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED: {
            int lw = 0;
            int lh = 0;
            float display_scale = 1.0f;
            if (ctx->window) {
                (void)SDL_GetWindowSize(ctx->window, &lw, &lh);
                float s = SDL_GetWindowDisplayScale(ctx->window);
                if (s > 0.0f) {
                    display_scale = s;
                }
            }
            if (lw <= 0 && sdl_ev->type == SDL_EVENT_WINDOW_RESIZED) {
                lw = sdl_ev->window.data1;
                lh = sdl_ev->window.data2;
            }
            out->type = FLANGE_EVENT_RESIZED;
            out->window_id = sdl_ev->window.windowID;
            out->x = (float)lw;
            out->y = (float)lh;
            out->scale = display_scale;
            if (g_platform.blur_enabled && g_platform.blur_corner_radius > 0.0f &&
                ctx->window && sdl_ev->window.windowID == SDL_GetWindowID(ctx->window) &&
                (lw != g_platform.blur_last_w || lh != g_platform.blur_last_h)) {
                (void)flange_platform_set_backdrop_blur_ex(ctx, true, g_platform.blur_corner_radius);
            }
            flange_platform_request_redraw(ctx);
            return true;
        }

        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            out->type = FLANGE_EVENT_FOCUS_GAINED;
            out->window_id = sdl_ev->window.windowID;
            return true;

        case SDL_EVENT_WINDOW_FOCUS_LOST:
            out->type = FLANGE_EVENT_FOCUS_LOST;
            out->window_id = sdl_ev->window.windowID;
            return true;

        case SDL_EVENT_SYSTEM_THEME_CHANGED:
            out->type = FLANGE_EVENT_SYSTEM_THEME_CHANGED;
            out->theme = translate_theme(SDL_GetSystemTheme());
            return true;

        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            out->type = (sdl_ev->type == SDL_EVENT_KEY_DOWN)
                            ? FLANGE_EVENT_KEY_DOWN
                            : FLANGE_EVENT_KEY_UP;
            out->window_id = sdl_ev->key.windowID;
            out->scancode  = (uint32_t)sdl_ev->key.scancode;
            out->keysym    = (uint32_t)sdl_ev->key.key;
            out->modifiers = translate_mods(sdl_ev->key.mod);
            out->repeat    = sdl_ev->key.repeat ? 1u : 0u;
            return true;

        case SDL_EVENT_TEXT_INPUT:
            out->type = FLANGE_EVENT_TEXT_INPUT;
            out->window_id = sdl_ev->text.windowID;
            copy_utf8_trunc(out->text, sizeof(out->text), sdl_ev->text.text);
            return true;

        case SDL_EVENT_TEXT_EDITING:
            out->type = FLANGE_EVENT_TEXT_EDITING;
            out->window_id   = sdl_ev->edit.windowID;
            out->edit_start  = sdl_ev->edit.start;
            out->edit_length = sdl_ev->edit.length;
            copy_utf8_trunc(out->text, sizeof(out->text), sdl_ev->edit.text);
            return true;

        case SDL_EVENT_MOUSE_MOTION:
            out->type = FLANGE_EVENT_MOUSE_MOTION;
            out->window_id = sdl_ev->motion.windowID;
            out->device_id = (uint32_t)sdl_ev->motion.which;
            out->x  = sdl_ev->motion.x;
            out->y  = sdl_ev->motion.y;
            out->dx = sdl_ev->motion.xrel;
            out->dy = sdl_ev->motion.yrel;
            return true;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            out->type = (sdl_ev->type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                            ? FLANGE_EVENT_MOUSE_DOWN
                            : FLANGE_EVENT_MOUSE_UP;
            out->window_id = sdl_ev->button.windowID;
            out->device_id = (uint32_t)sdl_ev->button.which;
            out->button    = sdl_ev->button.button;
            out->clicks    = sdl_ev->button.clicks;
            out->x         = sdl_ev->button.x;
            out->y         = sdl_ev->button.y;
            return true;

        case SDL_EVENT_MOUSE_WHEEL:
            out->type = FLANGE_EVENT_MOUSE_WHEEL;
            out->window_id = sdl_ev->wheel.windowID;
            out->device_id = (uint32_t)sdl_ev->wheel.which;
            out->x  = sdl_ev->wheel.mouse_x;
            out->y  = sdl_ev->wheel.mouse_y;
            out->dx = sdl_ev->wheel.x;
            out->dy = sdl_ev->wheel.y;
            if (sdl_ev->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                out->dx = -out->dx;
                out->dy = -out->dy;
            }
            return true;

        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_MOTION:
            if (sdl_ev->type == SDL_EVENT_FINGER_DOWN) {
                out->type = FLANGE_EVENT_FINGER_DOWN;
            } else if (sdl_ev->type == SDL_EVENT_FINGER_UP) {
                out->type = FLANGE_EVENT_FINGER_UP;
            } else {
                out->type = FLANGE_EVENT_FINGER_MOTION;
            }
            out->window_id = sdl_ev->tfinger.windowID;
            out->device_id = (uint32_t)sdl_ev->tfinger.fingerID;
            out->x         = sdl_ev->tfinger.x;
            out->y         = sdl_ev->tfinger.y;
            out->dx        = sdl_ev->tfinger.dx;
            out->dy        = sdl_ev->tfinger.dy;
            out->pressure  = sdl_ev->tfinger.pressure;
            return true;

        case SDL_EVENT_PINCH_BEGIN:
        case SDL_EVENT_PINCH_UPDATE:
        case SDL_EVENT_PINCH_END:
            if (sdl_ev->type == SDL_EVENT_PINCH_BEGIN) {
                out->type = FLANGE_EVENT_PINCH_BEGIN;
            } else if (sdl_ev->type == SDL_EVENT_PINCH_UPDATE) {
                out->type = FLANGE_EVENT_PINCH_UPDATE;
            } else {
                out->type = FLANGE_EVENT_PINCH_END;
            }
            out->window_id = sdl_ev->pinch.windowID;
            out->scale     = sdl_ev->pinch.scale;
            return true;

        case SDL_EVENT_PEN_PROXIMITY_IN:
        case SDL_EVENT_PEN_PROXIMITY_OUT:
            out->type = (sdl_ev->type == SDL_EVENT_PEN_PROXIMITY_IN)
                            ? FLANGE_EVENT_PEN_PROXIMITY_IN
                            : FLANGE_EVENT_PEN_PROXIMITY_OUT;
            out->window_id = sdl_ev->pproximity.windowID;
            out->device_id = (uint32_t)sdl_ev->pproximity.which;
            return true;

        case SDL_EVENT_PEN_DOWN:
        case SDL_EVENT_PEN_UP:
            out->type = (sdl_ev->type == SDL_EVENT_PEN_DOWN)
                            ? FLANGE_EVENT_PEN_DOWN
                            : FLANGE_EVENT_PEN_UP;
            out->window_id = sdl_ev->ptouch.windowID;
            out->device_id = (uint32_t)sdl_ev->ptouch.which;
            out->x         = sdl_ev->ptouch.x;
            out->y         = sdl_ev->ptouch.y;
            return true;

        case SDL_EVENT_PEN_MOTION:
            out->type = FLANGE_EVENT_PEN_MOTION;
            out->window_id = sdl_ev->pmotion.windowID;
            out->device_id = (uint32_t)sdl_ev->pmotion.which;
            out->x         = sdl_ev->pmotion.x;
            out->y         = sdl_ev->pmotion.y;
            return true;

        case SDL_EVENT_PEN_AXIS:
            out->type = FLANGE_EVENT_PEN_AXIS;
            out->window_id  = sdl_ev->paxis.windowID;
            out->device_id  = (uint32_t)sdl_ev->paxis.which;
            out->x          = sdl_ev->paxis.x;
            out->y          = sdl_ev->paxis.y;
            out->axis       = (int32_t)sdl_ev->paxis.axis;
            out->axis_value = sdl_ev->paxis.value;
            if (sdl_ev->paxis.axis == SDL_PEN_AXIS_PRESSURE) {
                out->pressure = sdl_ev->paxis.value;
            }
            return true;

        case SDL_EVENT_DROP_BEGIN:
            out->type = FLANGE_EVENT_DROP_BEGIN;
            out->window_id = sdl_ev->drop.windowID;
            return true;

        case SDL_EVENT_DROP_FILE:
            out->type = FLANGE_EVENT_DROP_FILE;
            out->window_id = sdl_ev->drop.windowID;
            out->x = sdl_ev->drop.x;
            out->y = sdl_ev->drop.y;
            copy_utf8_trunc(out->text, sizeof(out->text), sdl_ev->drop.data);
            return true;

        case SDL_EVENT_DROP_TEXT:
            out->type = FLANGE_EVENT_DROP_TEXT;
            out->window_id = sdl_ev->drop.windowID;
            out->x = sdl_ev->drop.x;
            out->y = sdl_ev->drop.y;
            copy_utf8_trunc(out->text, sizeof(out->text), sdl_ev->drop.data);
            return true;

        case SDL_EVENT_DROP_POSITION:
            out->type = FLANGE_EVENT_DROP_POSITION;
            out->window_id = sdl_ev->drop.windowID;
            out->x = sdl_ev->drop.x;
            out->y = sdl_ev->drop.y;
            return true;

        case SDL_EVENT_DROP_COMPLETE:
            out->type = FLANGE_EVENT_DROP_COMPLETE;
            out->window_id = sdl_ev->drop.windowID;
            return true;

        default:
            return false;
    }
}

static void process_sdl_event(FlangeContext *ctx, const SDL_Event *sdl_ev) {
    FlangeEvent mapped;
    if (translate_sdl_event(ctx, sdl_ev, &mapped)) {
        queue_push(&mapped);
    }
}

bool flange_platform_set_app_metadata(const char *app_name,
                                      const char *app_version,
                                      const char *app_id) {
    const char *name = (app_name && app_name[0]) ? app_name : "flange";
    const char *ver  = (app_version && app_version[0]) ? app_version : "0.1.0";
    const char *id   = (app_id && app_id[0]) ? app_id : "org.flange.app";
    g_platform.metadata_set = SDL_SetAppMetadata(name, ver, id);
    return g_platform.metadata_set;
}

FlangeResult flange_platform_init(FlangeContext *ctx) {
    queue_reset();

    if (!g_platform.metadata_set) {
        const char *title = ctx->config.title ? ctx->config.title : "flange";
        (void)flange_platform_set_app_metadata(title, "0.1.0", "org.flange.app");
    }

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "flange: SDL_Init falhou: %s\n", SDL_GetError());
        return FLANGE_ERR_PLATFORM_INIT;
    }

    ctx->wake_event_type = SDL_RegisterEvents(1);
    if (ctx->wake_event_type == (uint32_t)-1) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    SDL_WindowFlags flags = SDL_WINDOW_VULKAN
                          | SDL_WINDOW_RESIZABLE
                          | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (ctx->config.transparent) {
        flags |= SDL_WINDOW_TRANSPARENT;
    }
    if (ctx->config.borderless) {
        flags |= SDL_WINDOW_BORDERLESS;
    }

    const char *title = ctx->config.title ? ctx->config.title : "flange";
    ctx->window = SDL_CreateWindow(title,
                                   (int)ctx->config.width,
                                   (int)ctx->config.height,
                                   flags);
    if (!ctx->window) {
        fprintf(stderr, "flange: SDL_CreateWindow falhou: %s\n", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    (void)SDL_StartTextInput(ctx->window);
    g_platform.cursors_ready = false;

    return FLANGE_OK;
}

static SDL_HitTestResult translate_hit_test(FlangeHitTestResult res) {
    switch (res) {
        case FLANGE_HIT_DRAGGABLE:          return SDL_HITTEST_DRAGGABLE;
        case FLANGE_HIT_RESIZE_TOPLEFT:     return SDL_HITTEST_RESIZE_TOPLEFT;
        case FLANGE_HIT_RESIZE_TOP:         return SDL_HITTEST_RESIZE_TOP;
        case FLANGE_HIT_RESIZE_TOPRIGHT:    return SDL_HITTEST_RESIZE_TOPRIGHT;
        case FLANGE_HIT_RESIZE_RIGHT:       return SDL_HITTEST_RESIZE_RIGHT;
        case FLANGE_HIT_RESIZE_BOTTOMRIGHT: return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        case FLANGE_HIT_RESIZE_BOTTOM:      return SDL_HITTEST_RESIZE_BOTTOM;
        case FLANGE_HIT_RESIZE_BOTTOMLEFT:  return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        case FLANGE_HIT_RESIZE_LEFT:        return SDL_HITTEST_RESIZE_LEFT;
        case FLANGE_HIT_NORMAL:
        default:                            return SDL_HITTEST_NORMAL;
    }
}

static SDL_HitTestResult SDLCALL sdl_hit_test_trampoline(SDL_Window *win,
                                                         const SDL_Point *area,
                                                         void *data) {
    (void)win;
    (void)data;
    if (!g_platform.hit_test_fn || !area) {
        return SDL_HITTEST_NORMAL;
    }
    return translate_hit_test(
        g_platform.hit_test_fn(area->x, area->y, g_platform.hit_test_userdata));
}

void flange_platform_shutdown(FlangeContext *ctx) {
    for (int i = 0; i < FLANGE_CURSOR_COUNT; i++) {
        if (g_platform.cursors[i]) {
            SDL_DestroyCursor(g_platform.cursors[i]);
            g_platform.cursors[i] = NULL;
        }
    }
    g_platform.cursors_ready = false;
    g_platform.hit_test_fn = NULL;
    g_platform.hit_test_userdata = NULL;
    g_platform.last_redraw_ns = 0;
    SDL_SetAtomicInt(&g_platform.redraw_pending, 0);
    SDL_SetAtomicInt(&g_platform.in_wait, 0);
    queue_reset();

    if (ctx->window) {
#ifdef FLANGE_HAS_WAYLAND
        if (ctx->wl_bg_effect) {
            wl_proxy_marshal_flags((struct wl_proxy *)ctx->wl_bg_effect,
                                   0, NULL, 1, WL_MARSHAL_FLAG_DESTROY);
            ctx->wl_bg_effect = NULL;
        }
        if (g_platform.wl_compositor) {
            wl_compositor_destroy(g_platform.wl_compositor);
            g_platform.wl_compositor = NULL;
        }
#endif
        g_platform.blur_enabled = false;
        g_platform.blur_corner_radius = 0.0f;
        g_platform.blur_last_w = 0;
        g_platform.blur_last_h = 0;
        (void)SDL_StopTextInput(ctx->window);
        SDL_DestroyWindow(ctx->window);
        ctx->window = NULL;
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void flange_platform_wake(FlangeContext *ctx) {
    SDL_Event ev = {0};
    ev.type = ctx->wake_event_type;
    SDL_PushEvent(&ev); /* thread-safe no SDL3! */
}

void flange_platform_request_redraw(FlangeContext *ctx) {
    int prev = SDL_SetAtomicInt(&g_platform.redraw_pending, 1);
    if (ctx && prev == 0 && SDL_GetAtomicInt(&g_platform.in_wait) != 0) {
        flange_platform_wake(ctx);
    }
}

static SDL_HitTestResult SDLCALL sdl_csd_hit_test_trampoline(SDL_Window *win,
                                                             const SDL_Point *area,
                                                             void *data) {
    (void)data;
    if (!win || !area) {
        return SDL_HITTEST_NORMAL;
    }
    if (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) {
        return SDL_HITTEST_NORMAL;
    }

    int w = 0, h = 0;
    SDL_GetWindowSize(win, &w, &h);
    int x = area->x;
    int y = area->y;
    int b = g_platform.csd_resize_border;

    if (b > 0) {
        bool left   = (x >= 0 && x < b);
        bool right  = (x >= w - b && x < w);
        bool top    = (y >= 0 && y < b);
        bool bottom = (y >= h - b && y < h);

        if (top && left)     return SDL_HITTEST_RESIZE_TOPLEFT;
        if (top && right)    return SDL_HITTEST_RESIZE_TOPRIGHT;
        if (bottom && left)  return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        if (bottom && right) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        if (top)             return SDL_HITTEST_RESIZE_TOP;
        if (bottom)          return SDL_HITTEST_RESIZE_BOTTOM;
        if (left)            return SDL_HITTEST_RESIZE_LEFT;
        if (right)           return SDL_HITTEST_RESIZE_RIGHT;
    }

    if (g_platform.csd_titlebar_h > 0 &&
        y >= 0 && y < g_platform.csd_titlebar_h &&
        x >= g_platform.csd_exclude_left &&
        x < w - g_platform.csd_exclude_right) {
        return SDL_HITTEST_DRAGGABLE;
    }

    return SDL_HITTEST_NORMAL;
}

bool flange_platform_set_window_hit_test(FlangeContext *ctx,
                                         FlangeHitTestFn fn,
                                         void *userdata) {
    if (!ctx || !ctx->window) {
        return false;
    }
    if (!fn) {
        g_platform.hit_test_fn = NULL;
        g_platform.hit_test_userdata = NULL;
        return SDL_SetWindowHitTest(ctx->window, NULL, NULL);
    }
    g_platform.hit_test_fn = fn;
    g_platform.hit_test_userdata = userdata;
    return SDL_SetWindowHitTest(ctx->window, sdl_hit_test_trampoline, NULL);
}

bool flange_platform_set_csd_hit_test(FlangeContext *ctx,
                                      int32_t titlebar_h,
                                      int32_t resize_border,
                                      int32_t exclude_left,
                                      int32_t exclude_right) {
    if (!ctx || !ctx->window) {
        return false;
    }
    if (titlebar_h <= 0 && resize_border <= 0) {
        g_platform.csd_titlebar_h = 0;
        g_platform.csd_resize_border = 0;
        g_platform.csd_exclude_left = 0;
        g_platform.csd_exclude_right = 0;
        return SDL_SetWindowHitTest(ctx->window, NULL, NULL);
    }
    g_platform.csd_titlebar_h = titlebar_h;
    g_platform.csd_resize_border = resize_border;
    g_platform.csd_exclude_left = exclude_left > 0 ? exclude_left : 0;
    g_platform.csd_exclude_right = exclude_right > 0 ? exclude_right : 0;
    return SDL_SetWindowHitTest(ctx->window, sdl_csd_hit_test_trampoline, NULL);
}

static uint32_t get_monitor_refresh_hz(SDL_Window *window) {
    if (window) {
        SDL_DisplayID disp = SDL_GetDisplayForWindow(window);
        if (disp != 0) {
            const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(disp);
            if (mode && mode->refresh_rate > 0.0f) {
                float hz = mode->refresh_rate + 0.5f;
                if (hz >= 24.0f && hz <= 1000.0f) {
                    return (uint32_t)hz;
                }
            }
        }
    }
    return 60u;
}

bool flange_platform_wait_events(FlangeContext *ctx) {
    SDL_Event ev;

    if (SDL_GetAtomicInt(&g_platform.redraw_pending) != 0) {
        SDL_SetAtomicInt(&g_platform.redraw_pending, 0);

        uint32_t fps = (ctx->config.max_fps > 0)
                           ? ctx->config.max_fps
                           : get_monitor_refresh_hz(ctx->window);
        Uint64 frame_ns = 1000000000ull / (Uint64)fps;
        Uint64 now_ns = SDL_GetTicksNS();
        Sint32 timeout_ms = 0;

        if (g_platform.last_redraw_ns == 0 ||
            now_ns >= g_platform.last_redraw_ns + frame_ns) {
            timeout_ms = 0;
        } else {
            Uint64 rem_ns = (g_platform.last_redraw_ns + frame_ns) - now_ns;
            timeout_ms = (Sint32)(rem_ns / 1000000ull);
            if (timeout_ms < 1) {
                timeout_ms = 1;
            } else if (timeout_ms > 1000) {
                timeout_ms = 1000;
            }
        }

        if (SDL_WaitEventTimeout(&ev, timeout_ms)) {
            do {
                process_sdl_event(ctx, &ev);
            } while (SDL_PollEvent(&ev));
        }

        g_platform.last_redraw_ns = SDL_GetTicksNS();
        return ctx->running;
    }

    SDL_SetAtomicInt(&g_platform.in_wait, 1);
    if (SDL_GetAtomicInt(&g_platform.redraw_pending) != 0) {
        SDL_SetAtomicInt(&g_platform.in_wait, 0);
        SDL_SetAtomicInt(&g_platform.redraw_pending, 0);
        while (SDL_PollEvent(&ev)) {
            process_sdl_event(ctx, &ev);
        }
        g_platform.last_redraw_ns = SDL_GetTicksNS();
        return ctx->running;
    }
    bool got_event = SDL_WaitEvent(&ev);
    SDL_SetAtomicInt(&g_platform.in_wait, 0);

    if (!got_event) {
        ctx->running = false;
        return false;
    }

    do {
        process_sdl_event(ctx, &ev);
    } while (SDL_PollEvent(&ev));

    return ctx->running;
}

bool flange_platform_poll_event(FlangeContext *ctx, FlangeEvent *out_event) {
    if (!ctx || !out_event) {
        return false;
    }

    SDL_Event sdl_ev;
    while (SDL_PollEvent(&sdl_ev)) {
        process_sdl_event(ctx, &sdl_ev);
    }

    return queue_pop(out_event);
}

FlangeTheme flange_platform_get_system_theme(void) {
    return translate_theme(SDL_GetSystemTheme());
}

bool flange_platform_set_clipboard(const char *utf8) {
    if (!utf8) {
        return false;
    }
    return SDL_SetClipboardText(utf8);
}

size_t flange_platform_get_clipboard(char *out_buf, size_t buf_size) {
    if (!SDL_HasClipboardText()) {
        if (out_buf && buf_size > 0) {
            out_buf[0] = '\0';
        }
        return 0;
    }

    char *text = SDL_GetClipboardText();
    if (!text) {
        if (out_buf && buf_size > 0) {
            out_buf[0] = '\0';
        }
        return 0;
    }

    size_t full_len = strlen(text);
    if (out_buf && buf_size > 0) {
        copy_utf8_trunc(out_buf, buf_size, text);
    }
    SDL_free(text);
    return full_len;
}

bool flange_platform_set_cursor(FlangeCursor cursor) {
    if ((int)cursor < 0 || cursor >= FLANGE_CURSOR_COUNT) {
        return false;
    }
    if (!g_platform.cursors_ready) {
        for (int i = 0; i < FLANGE_CURSOR_COUNT; i++) {
            g_platform.cursors[i] = SDL_CreateSystemCursor(translate_cursor((FlangeCursor)i));
        }
        g_platform.cursors_ready = true;
    }
    if (!g_platform.cursors[cursor]) {
        return false;
    }
    return SDL_SetCursor(g_platform.cursors[cursor]);
}

bool flange_platform_set_text_input_area(FlangeContext *ctx,
                                         int x, int y, int w, int h,
                                         int cursor_offset) {
    if (!ctx || !ctx->window) {
        return false;
    }
    SDL_Rect rect = { x, y, w, h };
    return SDL_SetTextInputArea(ctx->window, &rect, cursor_offset);
}

bool flange_platform_show_file_dialog(FlangeContext *ctx,
                                      FlangeFileDialogKind kind,
                                      const FlangeFileFilter *filters,
                                      int num_filters,
                                      const char *default_location,
                                      bool allow_many,
                                      FlangeFileDialogCallback callback,
                                      void *userdata) {
    if (!callback) {
        return false;
    }

    SDL_Window *win = ctx ? ctx->window : NULL;
    const SDL_DialogFileFilter *sdl_filters = NULL;
    SDL_DialogFileFilter stack_filters[16];

    if (filters && num_filters > 0) {
        int count = num_filters > 16 ? 16 : num_filters;
        for (int i = 0; i < count; i++) {
            stack_filters[i].name = filters[i].name;
            stack_filters[i].pattern = filters[i].pattern;
        }
        sdl_filters = stack_filters;
        num_filters = count;
    }

    switch (kind) {
        case FLANGE_DIALOG_OPEN_FILE:
            SDL_ShowOpenFileDialog((SDL_DialogFileCallback)callback, userdata,
                                   win, sdl_filters, num_filters,
                                   default_location, allow_many);
            return true;

        case FLANGE_DIALOG_SAVE_FILE:
            SDL_ShowSaveFileDialog((SDL_DialogFileCallback)callback, userdata,
                                   win, sdl_filters, num_filters,
                                   default_location);
            return true;

        case FLANGE_DIALOG_OPEN_FOLDER:
            SDL_ShowOpenFolderDialog((SDL_DialogFileCallback)callback, userdata,
                                     win, default_location, allow_many);
            return true;

        default:
            return false;
    }
}

void flange_platform_set_title(FlangeContext *ctx, const char *title) {
    if (!ctx || !ctx->window || !title) {
        return;
    }
    (void)SDL_SetWindowTitle(ctx->window, title);
}

void flange_platform_set_min_size(FlangeContext *ctx, uint32_t min_w, uint32_t min_h) {
    if (!ctx || !ctx->window) {
        return;
    }
    (void)SDL_SetWindowMinimumSize(ctx->window, (int)min_w, (int)min_h);
}

void flange_platform_minimize(FlangeContext *ctx) {
    if (!ctx || !ctx->window) {
        return;
    }
    (void)SDL_MinimizeWindow(ctx->window);
}

void flange_platform_toggle_maximize(FlangeContext *ctx) {
    if (!ctx || !ctx->window) {
        return;
    }
    if (SDL_GetWindowFlags(ctx->window) & SDL_WINDOW_MAXIMIZED) {
        (void)SDL_RestoreWindow(ctx->window);
    } else {
        (void)SDL_MaximizeWindow(ctx->window);
    }
}

void flange_platform_set_fullscreen(FlangeContext *ctx, bool fullscreen) {
    if (!ctx || !ctx->window) {
        return;
    }
    (void)SDL_SetWindowFullscreen(ctx->window, fullscreen);
}

#ifdef FLANGE_HAS_WAYLAND
typedef struct {
    struct wl_compositor *compositor;
    struct wl_proxy      *ext_blur_manager;
    struct wl_proxy      *blur_manager;
} FlangeWaylandBlurState;

static const struct wl_interface *flange_wl_empty_types[] = { NULL };
static const struct wl_interface *flange_wl_region_opt_types[] = {
    &wl_region_interface,
};

/* ext-background-effect-v1 (Wayland staging standard, KDE Plasma 6.5+ / KWin) */
static const struct wl_message flange_ext_bg_surface_requests[] = {
    { "destroy", "", flange_wl_empty_types },
    { "set_blur_region", "?o", flange_wl_region_opt_types },
};
static const struct wl_interface flange_ext_bg_surface_interface = {
    "ext_background_effect_surface_v1", 1,
    2, flange_ext_bg_surface_requests,
    0, NULL,
};

static const struct wl_interface *flange_ext_bg_mgr_get_types[] = {
    &flange_ext_bg_surface_interface,
    &wl_surface_interface,
};
static const struct wl_message flange_ext_bg_manager_requests[] = {
    { "destroy", "", flange_wl_empty_types },
    { "get_background_effect", "no", flange_ext_bg_mgr_get_types },
};
static const struct wl_message flange_ext_bg_manager_events[] = {
    { "capabilities", "u", flange_wl_empty_types },
};
static const struct wl_interface flange_ext_bg_manager_interface = {
    "ext_background_effect_manager_v1", 1,
    2, flange_ext_bg_manager_requests,
    1, flange_ext_bg_manager_events,
};

/* Legacy org_kde_kwin_blur_manager fallback (older Plasma / KWin) */
static const struct wl_message flange_kde_blur_requests[] = {
    { "commit", "", flange_wl_empty_types },
    { "set_region", "?o", flange_wl_region_opt_types },
    { "release", "", flange_wl_empty_types },
};
static const struct wl_interface flange_kde_blur_interface = {
    "org_kde_kwin_blur", 1,
    3, flange_kde_blur_requests,
    0, NULL,
};

static const struct wl_interface *flange_kde_blur_mgr_create_types[] = {
    &flange_kde_blur_interface,
    &wl_surface_interface,
};
static const struct wl_interface *flange_kde_blur_mgr_unset_types[] = {
    &wl_surface_interface,
};
static const struct wl_message flange_kde_blur_manager_requests[] = {
    { "create", "no", flange_kde_blur_mgr_create_types },
    { "unset", "o", flange_kde_blur_mgr_unset_types },
};
static const struct wl_interface flange_kde_blur_manager_interface = {
    "org_kde_kwin_blur_manager", 1,
    2, flange_kde_blur_manager_requests,
    0, NULL,
};

static void blur_registry_global(void *data, struct wl_registry *registry,
                                 uint32_t name, const char *interface,
                                 uint32_t version) {
    FlangeWaylandBlurState *state = (FlangeWaylandBlurState *)data;
    if (strcmp(interface, "wl_compositor") == 0 && !state->compositor) {
        uint32_t bind_ver = (version >= 1u) ? 1u : version;
        state->compositor = (struct wl_compositor *)wl_registry_bind(
            registry, name, &wl_compositor_interface, bind_ver);
    } else if (strcmp(interface, "ext_background_effect_manager_v1") == 0 && !state->ext_blur_manager) {
        uint32_t bind_ver = (version >= 1u) ? 1u : version;
        state->ext_blur_manager = (struct wl_proxy *)wl_registry_bind(
            registry, name, &flange_ext_bg_manager_interface, bind_ver);
    } else if (strcmp(interface, "org_kde_kwin_blur_manager") == 0 && !state->blur_manager) {
        uint32_t bind_ver = (version >= 1u) ? 1u : version;
        state->blur_manager = (struct wl_proxy *)wl_registry_bind(
            registry, name, &flange_kde_blur_manager_interface, bind_ver);
    }
}

static void blur_registry_global_remove(void *data, struct wl_registry *registry,
                                        uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener flange_blur_registry_listener = {
    .global = blur_registry_global,
    .global_remove = blur_registry_global_remove,
};
#endif

#ifdef FLANGE_HAS_WAYLAND
static void fill_rounded_wl_region(struct wl_region *reg, int w, int h, float corner_radius) {
    if (!reg) {
        return;
    }
    if (corner_radius <= 0.0f || w <= 0 || h <= 0) {
        wl_region_add(reg, 0, 0, 0x3fffffff, 0x3fffffff);
        return;
    }
    int r = (int)(corner_radius + 0.5f);
    int max_r = (w < h ? w : h) / 2;
    if (r > max_r) {
        r = max_r;
    }
    if (r <= 0) {
        wl_region_add(reg, 0, 0, w, h);
        return;
    }

    if (h > 2 * r) {
        wl_region_add(reg, 0, r, w, h - 2 * r);
    }
    float rf = (float)r;
    float r2 = rf * rf;
    for (int row = 0; row < r; row++) {
        float dy = rf - ((float)row + 0.5f);
        float dx = sqrtf(fmaxf(0.0f, r2 - dy * dy));
        int inset = (int)ceilf(rf - dx);
        int span_w = w - 2 * inset;
        if (span_w > 0) {
            wl_region_add(reg, inset, row, span_w, 1);
            wl_region_add(reg, inset, h - 1 - row, span_w, 1);
        }
    }
}
#endif

bool flange_platform_set_backdrop_blur(FlangeContext *ctx, bool enabled) {
    return flange_platform_set_backdrop_blur_ex(ctx, enabled, 0.0f);
}

bool flange_platform_set_backdrop_blur_ex(FlangeContext *ctx, bool enabled, float corner_radius) {
    if (!ctx || !ctx->window) {
        return false;
    }

    if (corner_radius < 0.0f) {
        corner_radius = 0.0f;
    }

    int lw = 0, lh = 0;
    (void)SDL_GetWindowSize(ctx->window, &lw, &lh);
    float eff_radius = (SDL_GetWindowFlags(ctx->window) & SDL_WINDOW_FULLSCREEN)
                           ? 0.0f
                           : corner_radius;

    g_platform.blur_enabled = enabled;
    g_platform.blur_corner_radius = corner_radius;
    g_platform.blur_last_w = lw;
    g_platform.blur_last_h = lh;

    SDL_PropertiesID props = SDL_GetWindowProperties(ctx->window);

#ifdef FLANGE_HAS_WAYLAND
    struct wl_display *wl_dpy = (struct wl_display *)SDL_GetPointerProperty(
        props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, NULL);
    struct wl_surface *wl_surf = (struct wl_surface *)SDL_GetPointerProperty(
        props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);
    if (wl_dpy && wl_surf) {
        /* Fast path: reuse cached wl_bg_effect + wl_compositor without roundtrip */
        if (ctx->wl_bg_effect && g_platform.wl_compositor) {
            struct wl_proxy *bg_surf = (struct wl_proxy *)ctx->wl_bg_effect;
            bool ok = false;
            if (enabled) {
                struct wl_region *blur_reg = wl_compositor_create_region(g_platform.wl_compositor);
                if (blur_reg) {
                    fill_rounded_wl_region(blur_reg, lw, lh, eff_radius);
                    wl_proxy_marshal_flags(bg_surf, 1, NULL, 1, 0, blur_reg);
                    wl_region_destroy(blur_reg);
                    wl_surface_commit(wl_surf);
                    ok = true;
                }
            } else {
                wl_proxy_marshal_flags(bg_surf, 1, NULL, 1, 0, NULL);
                wl_surface_commit(wl_surf);
                ok = true;
            }
            if (ok) {
                wl_display_flush(wl_dpy);
            }
            return ok;
        }

        struct wl_registry *reg = wl_display_get_registry(wl_dpy);
        if (!reg) {
            return false;
        }
        FlangeWaylandBlurState state = {
            .compositor = NULL,
            .ext_blur_manager = NULL,
            .blur_manager = NULL,
        };
        wl_registry_add_listener(reg, &flange_blur_registry_listener, &state);
        wl_display_roundtrip(wl_dpy);

        if (state.compositor && !g_platform.wl_compositor) {
            g_platform.wl_compositor = state.compositor;
            state.compositor = NULL;
        }
        struct wl_compositor *comp = g_platform.wl_compositor ? g_platform.wl_compositor : state.compositor;

        bool ok = false;
        if (state.ext_blur_manager || ctx->wl_bg_effect) {
            if (!ctx->wl_bg_effect && state.ext_blur_manager) {
                ctx->wl_bg_effect = wl_proxy_marshal_flags(
                    state.ext_blur_manager, 1, &flange_ext_bg_surface_interface,
                    1, 0, NULL, wl_surf);
            }
            struct wl_proxy *bg_surf = (struct wl_proxy *)ctx->wl_bg_effect;
            if (bg_surf) {
                if (enabled) {
                    if (comp) {
                        struct wl_region *blur_reg = wl_compositor_create_region(comp);
                        if (blur_reg) {
                            fill_rounded_wl_region(blur_reg, lw, lh, eff_radius);
                            wl_proxy_marshal_flags(bg_surf, 1, NULL, 1, 0, blur_reg);
                            wl_region_destroy(blur_reg);
                            wl_surface_commit(wl_surf);
                            ok = true;
                        }
                    }
                } else {
                    wl_proxy_marshal_flags(bg_surf, 1, NULL, 1, 0, NULL);
                    wl_surface_commit(wl_surf);
                    ok = true;
                }
            }
        } else if (state.blur_manager) {
            if (enabled) {
                struct wl_proxy *blur = wl_proxy_marshal_flags(
                    state.blur_manager, 0, &flange_kde_blur_interface,
                    1, 0, NULL, wl_surf);
                if (blur) {
                    if (eff_radius > 0.0f && comp && lw > 0 && lh > 0) {
                        struct wl_region *blur_reg = wl_compositor_create_region(comp);
                        if (blur_reg) {
                            fill_rounded_wl_region(blur_reg, lw, lh, eff_radius);
                            wl_proxy_marshal_flags(blur, 1, NULL, 1, 0, blur_reg);
                            wl_region_destroy(blur_reg);
                        } else {
                            wl_proxy_marshal_flags(blur, 1, NULL, 1, 0, NULL);
                        }
                    } else {
                        /* set_region(NULL) = blur entire window surface */
                        wl_proxy_marshal_flags(blur, 1, NULL, 1, 0, NULL);
                    }
                    /* commit */
                    wl_proxy_marshal_flags(blur, 0, NULL, 1, 0);
                    /* release */
                    wl_proxy_marshal_flags(blur, 2, NULL, 1, WL_MARSHAL_FLAG_DESTROY);
                    ok = true;
                }
            } else {
                /* unset(surface) */
                wl_proxy_marshal_flags(state.blur_manager, 1, NULL, 1, 0, wl_surf);
                ok = true;
            }
        }

        if (state.ext_blur_manager) {
            wl_proxy_marshal_flags(state.ext_blur_manager, 0, NULL, 1, WL_MARSHAL_FLAG_DESTROY);
        }
        if (state.blur_manager) {
            wl_proxy_destroy(state.blur_manager);
        }
        if (state.compositor) {
            wl_compositor_destroy(state.compositor);
        }
        wl_registry_destroy(reg);
        if (ok) {
            wl_display_flush(wl_dpy);
        }
        return ok;
    }
#endif

#ifdef FLANGE_HAS_X11
    Display *x_dpy = (Display *)SDL_GetPointerProperty(
        props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, NULL);
    Window x_win = (Window)SDL_GetNumberProperty(
        props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    if (x_dpy && x_win != 0) {
        Atom atom = XInternAtom(x_dpy, "_KDE_NET_WM_BLUR_BEHIND_REGION", False);
        if (enabled) {
            if (eff_radius > 0.0f && lw > 0 && lh > 0) {
                int r = (int)(eff_radius + 0.5f);
                int max_r = (lw < lh ? lw : lh) / 2;
                if (r > max_r) r = max_r;
                if (r > 0) {
                    size_t max_rects = (size_t)(2 * r + 1);
                    unsigned long *rects = malloc(max_rects * 4u * sizeof(unsigned long));
                    if (rects) {
                        size_t n = 0;
                        if (lh > 2 * r) {
                            rects[n * 4u + 0u] = 0ul;
                            rects[n * 4u + 1u] = (unsigned long)r;
                            rects[n * 4u + 2u] = (unsigned long)lw;
                            rects[n * 4u + 3u] = (unsigned long)(lh - 2 * r);
                            n++;
                        }
                        float rf = (float)r;
                        float r2 = rf * rf;
                        for (int row = 0; row < r; row++) {
                            float dy = rf - ((float)row + 0.5f);
                            float dx = sqrtf(fmaxf(0.0f, r2 - dy * dy));
                            int inset = (int)ceilf(rf - dx);
                            int span_w = lw - 2 * inset;
                            if (span_w > 0) {
                                rects[n * 4u + 0u] = (unsigned long)inset;
                                rects[n * 4u + 1u] = (unsigned long)row;
                                rects[n * 4u + 2u] = (unsigned long)span_w;
                                rects[n * 4u + 3u] = 1ul;
                                n++;
                                rects[n * 4u + 0u] = (unsigned long)inset;
                                rects[n * 4u + 1u] = (unsigned long)(lh - 1 - row);
                                rects[n * 4u + 2u] = (unsigned long)span_w;
                                rects[n * 4u + 3u] = 1ul;
                                n++;
                            }
                        }
                        XChangeProperty(x_dpy, x_win, atom, XA_CARDINAL, 32,
                                        PropModeReplace, (const unsigned char *)rects, (int)(n * 4u));
                        free(rects);
                    }
                } else {
                    XChangeProperty(x_dpy, x_win, atom, XA_CARDINAL, 32, PropModeReplace, NULL, 0);
                }
            } else {
                XChangeProperty(x_dpy, x_win, atom, XA_CARDINAL, 32, PropModeReplace, NULL, 0);
            }
        } else {
            XDeleteProperty(x_dpy, x_win, atom);
        }
        XFlush(x_dpy);
        return true;
    }
#endif

    (void)props;
    return false;
}

FlangeResult flange_platform_set_icon(FlangeContext *ctx,
                                      uint32_t width, uint32_t height,
                                      const void *rgba8_pixels) {
    if (!ctx || !ctx->window || width == 0 || height == 0 || !rgba8_pixels) {
        return FLANGE_ERR_INVALID_ARG;
    }
    SDL_Surface *surf = SDL_CreateSurfaceFrom((int)width, (int)height,
                                              SDL_PIXELFORMAT_RGBA32,
                                              (void *)rgba8_pixels,
                                              (int)(width * 4u));
    if (!surf) {
        return FLANGE_ERR_PLATFORM_INIT;
    }
    bool ok = SDL_SetWindowIcon(ctx->window, surf);
    SDL_DestroySurface(surf);
    return ok ? FLANGE_OK : FLANGE_ERR_PLATFORM_INIT;
}
