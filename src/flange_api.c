#include "flange_internal.h"
#include "stdlib.h"
#include "vk/vk_internal.h"
#include <stdbool.h>

static FlangeLogFn g_log_fn = NULL;
static void       *g_log_userdata = NULL;

uint32_t flange_abi_version(void) {
    return FLANGE_ABI_VERSION;
}

const char *flange_version_string(void) {
    return FLANGE_VERSION_STRING;
}

void flange_version_numbers(uint32_t *major, uint32_t *minor, uint32_t *patch) {
    if (major) *major = (uint32_t)FLANGE_VERSION_MAJOR;
    if (minor) *minor = (uint32_t)FLANGE_VERSION_MINOR;
    if (patch) *patch = (uint32_t)FLANGE_VERSION_PATCH;
}

void flange_set_log_callback(FlangeLogFn fn, void *userdata) {
    g_log_fn = fn;
    g_log_userdata = userdata;
}

void flange_log_emit(FlangeLogLevel level, const char *msg) {
    if (!msg) {
        return;
    }
    if (g_log_fn) {
        g_log_fn(level, msg, g_log_userdata);
    }
}

FlangeResult flange_create(const FlangeConfig *cfg, FlangeContext **out_ctx){
    if(!cfg || !out_ctx){
        return FLANGE_ERR_INVALID_ARG;
    }

    *out_ctx = NULL;

    FlangeContext *ctx = calloc(1, sizeof(FlangeContext));
    if (!ctx) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    ctx->config = *cfg;
    ctx->running = true;

    FlangeResult res = flange_platform_init(ctx);
    if(res != FLANGE_OK){
        free(ctx);
        return res;
    }
    res = flange_vk_init(&ctx->vk, ctx->window, ctx->config.transparent,
                         ctx->config.prefer_discrete_gpu);
    if(res != FLANGE_OK){
        flange_platform_shutdown(ctx);
        free(ctx);
        return res;
    }

    res = flange_font_init(&ctx->font, "sans-serif", 22);
    if (res != FLANGE_OK) {
        flange_vk_shutdown(&ctx->vk);
        flange_platform_shutdown(ctx);
        free(ctx);
        return res;
    }

    *out_ctx = ctx;
    return FLANGE_OK;
}

void flange_destroy(FlangeContext *ctx) {
    if (!ctx) {
        return;
    }

    flange_vk_shutdown(&ctx->vk);
    flange_font_destroy(&ctx->font);
    flange_platform_shutdown(ctx);
    free(ctx);
}

FlangeResult flange_submit_frame(FlangeContext *ctx, const FlangeFrameDesc *frame) {
    if (!ctx || !frame) {
        return FLANGE_ERR_INVALID_ARG;
    }

    ctx->frame_counter++;
    return flange_vk_draw_frame(&ctx->vk, frame, &ctx->font.atlas, &ctx->font.color_atlas);
}

void flange_wake(FlangeContext *ctx) {
    if (!ctx) {
        return;
    }

    flange_platform_wake(ctx);
}

void flange_request_redraw(FlangeContext *ctx) {
    if (!ctx) {
        return;
    }

    flange_platform_request_redraw(ctx);
}

bool flange_set_window_hit_test(FlangeContext *ctx, FlangeHitTestFn fn, void *userdata) {
    if (!ctx) {
        return false;
    }

    return flange_platform_set_window_hit_test(ctx, fn, userdata);
}

bool flange_window_set_csd_hit_test(FlangeContext *ctx,
                                    int32_t titlebar_h,
                                    int32_t resize_border,
                                    int32_t exclude_left,
                                    int32_t exclude_right) {
    if (!ctx) {
        return false;
    }

    return flange_platform_set_csd_hit_test(ctx, titlebar_h, resize_border,
                                            exclude_left, exclude_right);
}

void flange_window_set_title(FlangeContext *ctx, const char *title) {
    if (!ctx) {
        return;
    }
    flange_platform_set_title(ctx, title);
}

void flange_window_set_min_size(FlangeContext *ctx, uint32_t min_w, uint32_t min_h) {
    if (!ctx) {
        return;
    }
    flange_platform_set_min_size(ctx, min_w, min_h);
}

void flange_window_minimize(FlangeContext *ctx) {
    if (!ctx) {
        return;
    }
    flange_platform_minimize(ctx);
}

void flange_window_toggle_maximize(FlangeContext *ctx) {
    if (!ctx) {
        return;
    }
    flange_platform_toggle_maximize(ctx);
}

void flange_window_set_fullscreen(FlangeContext *ctx, bool fullscreen) {
    if (!ctx) {
        return;
    }
    flange_platform_set_fullscreen(ctx, fullscreen);
}

bool flange_window_set_backdrop_blur(FlangeContext *ctx, bool enabled) {
    return flange_window_set_backdrop_blur_ex(ctx, enabled, 0.0f);
}

bool flange_window_set_backdrop_blur_ex(FlangeContext *ctx, bool enabled, float corner_radius) {
    if (!ctx) {
        return false;
    }
    return flange_platform_set_backdrop_blur_ex(ctx, enabled, corner_radius);
}

FlangeResult flange_window_create(FlangeContext *ctx, const FlangeConfig *cfg,
                                  FlangeWindow **out_win) {
    if (!ctx || !cfg || !out_win) {
        return FLANGE_ERR_INVALID_ARG;
    }
    *out_win = NULL;

    FlangeWindow *win = calloc(1, sizeof(FlangeWindow));
    if (!win) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    SDL_WindowFlags flags = SDL_WINDOW_VULKAN
                          | SDL_WINDOW_RESIZABLE
                          | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (cfg->transparent) {
        flags |= SDL_WINDOW_TRANSPARENT;
    }
    if (cfg->borderless) {
        flags |= SDL_WINDOW_BORDERLESS;
    }

    const char *title = cfg->title ? cfg->title : "flange window";
    int w = cfg->width > 0 ? (int)cfg->width : 640;
    int h = cfg->height > 0 ? (int)cfg->height : 480;
    win->sdl_window = SDL_CreateWindow(title, w, h, flags);
    if (!win->sdl_window) {
        free(win);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    FlangeResult res = flange_vk_window_create(&ctx->vk, win->sdl_window,
                                               cfg->transparent, &win->vk_win);
    if (res != FLANGE_OK) {
        SDL_DestroyWindow(win->sdl_window);
        free(win);
        return res;
    }

    win->ctx = ctx;
    win->window_id = SDL_GetWindowID(win->sdl_window);
    win->open = true;
    *out_win = win;
    return FLANGE_OK;
}

void flange_window_destroy(FlangeWindow *win) {
    if (!win) {
        return;
    }
    if (win->ctx) {
        flange_vk_window_destroy(&win->ctx->vk, &win->vk_win);
    }
    if (win->sdl_window) {
        SDL_DestroyWindow(win->sdl_window);
        win->sdl_window = NULL;
    }
    win->open = false;
    win->window_id = 0;
    free(win);
}

uint32_t flange_window_id(const FlangeWindow *win) {
    return win ? win->window_id : 0;
}

FlangeResult flange_window_submit_frame_ordered(FlangeWindow *win,
                                                const FlangeFrameDesc *frame,
                                                const FlangeDrawCmd *cmds,
                                                uint32_t cmd_count,
                                                float time_sec) {
    if (!win || !win->ctx || !win->open || !frame || (cmd_count > 0 && !cmds)) {
        return FLANGE_ERR_INVALID_ARG;
    }

    win->ctx->frame_counter++;
    if (cmd_count == 0) {
        return flange_vk_window_draw_frame_ordered(&win->ctx->vk, &win->vk_win,
                                                   frame, NULL, 0,
                                                   &win->ctx->font.atlas,
                                                   &win->ctx->font.color_atlas,
                                                   time_sec);
    }

    FlangeVkDrawCmd stack_cmds[64];
    FlangeVkDrawCmd *vk_cmds = stack_cmds;
    bool heap_alloc = false;
    if (cmd_count > 64) {
        vk_cmds = calloc(cmd_count, sizeof(FlangeVkDrawCmd));
        if (!vk_cmds) {
            return FLANGE_ERR_OUT_OF_MEMORY;
        }
        heap_alloc = true;
    }

    for (uint32_t i = 0; i < cmd_count; i++) {
        vk_cmds[i].kind = (FlangeVkDrawCmdKind)cmds[i].kind;
        vk_cmds[i].first = cmds[i].first;
        vk_cmds[i].count = cmds[i].count;
        vk_cmds[i].clip_id = cmds[i].clip_id;
        vk_cmds[i].image_handle = cmds[i].image_handle;
        vk_cmds[i].bounds = cmds[i].bounds;
        vk_cmds[i].uv = cmds[i].uv;
        vk_cmds[i].corner_radii[0] = cmds[i].corner_radii[0];
        vk_cmds[i].corner_radii[1] = cmds[i].corner_radii[1];
        vk_cmds[i].corner_radii[2] = cmds[i].corner_radii[2];
        vk_cmds[i].corner_radii[3] = cmds[i].corner_radii[3];
        vk_cmds[i].tint = cmds[i].tint;
    }

    FlangeResult res = flange_vk_window_draw_frame_ordered(&win->ctx->vk, &win->vk_win,
                                                           frame, vk_cmds, cmd_count,
                                                           &win->ctx->font.atlas,
                                                           &win->ctx->font.color_atlas,
                                                           time_sec);
    if (heap_alloc) {
        free(vk_cmds);
    }
    return res;
}

FlangeResult flange_window_submit_frame(FlangeWindow *win, const FlangeFrameDesc *frame) {
    if (!win || !frame) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_window_submit_frame_ordered(win, frame, NULL, 0, 0.0f);
}

void flange_window_set_title_ex(FlangeWindow *win, const char *title) {
    if (!win || !win->sdl_window || !title) {
        return;
    }
    (void)SDL_SetWindowTitle(win->sdl_window, title);
}

FlangeResult flange_window_set_icon(FlangeContext *ctx,
                                    uint32_t width, uint32_t height,
                                    const void *rgba8_pixels) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_platform_set_icon(ctx, width, height, rgba8_pixels);
}

bool flange_wait_events(FlangeContext *ctx){
    if(!ctx || !ctx->running){
        return false;
    }
    return flange_platform_wait_events(ctx);
}

uint32_t flange_shape_text(FlangeContext *ctx, const char *utf8,
                           float x, float baseline_y, FlangeColor color,
                           FlangeGlyph *out_glyphs, uint32_t max_glyphs) {
    if (!ctx || !utf8 || !out_glyphs || max_glyphs == 0) {
        return 0;
    }

    FlangeShapedGlyph stack_tmp[512];
    FlangeShapedGlyph *tmp = stack_tmp;
    bool heap_alloc = false;
    if (max_glyphs > 512) {
        tmp = malloc((size_t)max_glyphs * sizeof(*tmp));
        if (!tmp) {
            return 0;
        }
        heap_alloc = true;
    }

    uint32_t count = flange_font_shape_utf8(&ctx->font, utf8, x, baseline_y,
                                            ctx->frame_counter, tmp, max_glyphs);
    for (uint32_t i = 0; i < count; i++) {
        float u_bias = tmp[i].is_color ? 2.0f : 0.0f;
        out_glyphs[i] = (FlangeGlyph){
            .bounds = { tmp[i].x, tmp[i].y, tmp[i].w, tmp[i].h },
            .uv     = { tmp[i].u0 + u_bias, tmp[i].v0, tmp[i].u1 + u_bias, tmp[i].v1 },
            .color  = color,
        };
    }
    if (heap_alloc) {
        free(tmp);
    }
    return count;
}

bool flange_poll_event(FlangeContext *ctx, FlangeEvent *out_event) {
    if (!ctx || !out_event) {
        return false;
    }
    return flange_platform_poll_event(ctx, out_event);
}

bool flange_set_app_metadata(const char *app_name,
                             const char *app_version,
                             const char *app_id) {
    return flange_platform_set_app_metadata(app_name, app_version, app_id);
}

FlangeTheme flange_get_system_theme(void) {
    return flange_platform_get_system_theme();
}

bool flange_set_clipboard(const char *utf8) {
    return flange_platform_set_clipboard(utf8);
}

size_t flange_get_clipboard(char *out_buf, size_t buf_size) {
    return flange_platform_get_clipboard(out_buf, buf_size);
}

bool flange_set_cursor(FlangeCursor cursor) {
    return flange_platform_set_cursor(cursor);
}

bool flange_set_text_input_area(FlangeContext *ctx,
                                int x, int y, int w, int h,
                                int cursor_offset) {
    if (!ctx) {
        return false;
    }
    return flange_platform_set_text_input_area(ctx, x, y, w, h, cursor_offset);
}

bool flange_show_file_dialog(FlangeContext *ctx,
                             FlangeFileDialogKind kind,
                             const FlangeFileFilter *filters,
                             int num_filters,
                             const char *default_location,
                             bool allow_many,
                             FlangeFileDialogCallback callback,
                             void *userdata) {
    if (!ctx) {
        return false;
    }
    return flange_platform_show_file_dialog(ctx, kind, filters, num_filters,
                                            default_location, allow_many,
                                            callback, userdata);
}

FlangeResult flange_submit_frame_ordered(FlangeContext *ctx,
                                         const FlangeFrameDesc *frame,
                                         const FlangeDrawCmd *cmds,
                                         uint32_t cmd_count,
                                         float time_sec) {
    if (!ctx || !frame || (cmd_count > 0 && !cmds)) {
        return FLANGE_ERR_INVALID_ARG;
    }

    ctx->frame_counter++;
    if (cmd_count == 0) {
        return flange_vk_draw_frame_ordered(&ctx->vk, frame, NULL, 0,
                                            &ctx->font.atlas, &ctx->font.color_atlas,
                                            time_sec);
    }

    FlangeVkDrawCmd stack_cmds[64];
    FlangeVkDrawCmd *vk_cmds = stack_cmds;
    bool heap_alloc = false;
    if (cmd_count > 64) {
        vk_cmds = calloc(cmd_count, sizeof(FlangeVkDrawCmd));
        if (!vk_cmds) {
            return FLANGE_ERR_OUT_OF_MEMORY;
        }
        heap_alloc = true;
    }

    for (uint32_t i = 0; i < cmd_count; i++) {
        vk_cmds[i].kind = (FlangeVkDrawCmdKind)cmds[i].kind;
        vk_cmds[i].first = cmds[i].first;
        vk_cmds[i].count = cmds[i].count;
        vk_cmds[i].clip_id = cmds[i].clip_id;
        vk_cmds[i].image_handle = cmds[i].image_handle;
        vk_cmds[i].bounds = cmds[i].bounds;
        vk_cmds[i].uv = cmds[i].uv;
        vk_cmds[i].corner_radii[0] = cmds[i].corner_radii[0];
        vk_cmds[i].corner_radii[1] = cmds[i].corner_radii[1];
        vk_cmds[i].corner_radii[2] = cmds[i].corner_radii[2];
        vk_cmds[i].corner_radii[3] = cmds[i].corner_radii[3];
        vk_cmds[i].tint = cmds[i].tint;
    }

    FlangeResult res = flange_vk_draw_frame_ordered(&ctx->vk, frame, vk_cmds, cmd_count,
                                                    &ctx->font.atlas, &ctx->font.color_atlas,
                                                    time_sec);
    if (heap_alloc) {
        free(vk_cmds);
    }
    return res;
}

FlangeResult flange_image_create(FlangeContext *ctx,
                                 uint32_t width, uint32_t height,
                                 const void *rgba8_pixels,
                                 FlangeHandle *out_handle) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_image_create(&ctx->vk, width, height, rgba8_pixels, out_handle);
}

FlangeResult flange_image_update(FlangeContext *ctx,
                                 FlangeHandle handle,
                                 uint32_t width, uint32_t height,
                                 const void *rgba8_pixels) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_image_update(&ctx->vk, handle, width, height, rgba8_pixels);
}

void flange_image_destroy(FlangeContext *ctx, FlangeHandle handle) {
    if (!ctx) {
        return;
    }
    flange_vk_image_destroy(&ctx->vk, handle);
}

FlangeResult flange_post_set_shader_spv(FlangeContext *ctx,
                                        const uint32_t *spv_code,
                                        size_t spv_bytes) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_post_set_shader_spv(&ctx->vk, spv_code, spv_bytes);
}

FlangeResult flange_post_add_shader_spv(FlangeContext *ctx,
                                        const uint32_t *spv_code,
                                        size_t spv_bytes) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_post_add_shader_spv(&ctx->vk, spv_code, spv_bytes);
}

uint32_t flange_post_pass_count(const FlangeContext *ctx) {
    if (!ctx) {
        return 0;
    }
    return flange_vk_post_pass_count(&ctx->vk);
}

FlangeResult flange_post_set_shader_file(FlangeContext *ctx, const char *spv_path) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_post_set_shader_file(&ctx->vk, spv_path);
}

void flange_post_clear_shader(FlangeContext *ctx) {
    if (!ctx) {
        return;
    }
    flange_vk_post_clear_shader(&ctx->vk);
}

FlangeResult flange_post_set_blur(FlangeContext *ctx, bool enabled, float offset) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_post_set_blur(&ctx->vk, enabled, offset);
}

FlangeResult flange_post_effect_create_spv(FlangeContext *ctx,
                                           const uint32_t *spv_code,
                                           size_t spv_bytes,
                                           FlangeHandle *out_handle) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_post_effect_create_spv(&ctx->vk, spv_code, spv_bytes, out_handle);
}

FlangeResult flange_post_effect_add_pass_spv(FlangeContext *ctx,
                                             FlangeHandle handle,
                                             const uint32_t *spv_code,
                                             size_t spv_bytes) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_post_effect_add_pass_spv(&ctx->vk, handle, spv_code, spv_bytes);
}

FlangeResult flange_post_effect_create_file(FlangeContext *ctx,
                                            const char *spv_path,
                                            FlangeHandle *out_handle) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_post_effect_create_file(&ctx->vk, spv_path, out_handle);
}

void flange_post_effect_destroy(FlangeContext *ctx, FlangeHandle handle) {
    if (!ctx) {
        return;
    }
    flange_vk_post_effect_destroy(&ctx->vk, handle);
}

FlangeResult flange_post_set_uniforms(FlangeContext *ctx,
                                      const FlangePostUniforms *uniforms) {
    if (!ctx || !uniforms) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_post_set_uniforms(&ctx->vk, uniforms);
}

FlangeResult flange_get_gpu_timestamps(const FlangeContext *ctx,
                                       FlangeGpuTimestamps *out_ts) {
    if (!ctx || !out_ts) {
        return FLANGE_ERR_INVALID_ARG;
    }
    FlangeVkTimestamps vk_ts;
    FlangeResult res = flange_vk_get_gpu_timestamps(&ctx->vk, &vk_ts);
    if (res != FLANGE_OK) {
        return res;
    }
    out_ts->quads_us = vk_ts.quads_us;
    out_ts->text_us = vk_ts.text_us;
    out_ts->images_us = vk_ts.images_us;
    out_ts->post_us = vk_ts.post_us;
    out_ts->total_us = vk_ts.total_us;
    out_ts->valid = vk_ts.valid;
    return FLANGE_OK;
}

FlangeResult flange_capture_rgba(FlangeContext *ctx,
                                 uint8_t *out_rgba,
                                 uint32_t *out_width,
                                 uint32_t *out_height,
                                 size_t out_cap_bytes) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_vk_capture_rgba(&ctx->vk, out_rgba, out_width, out_height, out_cap_bytes);
}

FlangeHandle flange_font_primary(const FlangeContext *ctx) {
    if (!ctx) {
        return (FlangeHandle){ 0, 0 };
    }
    return flange_font_primary_handle(&ctx->font);
}

FlangeResult flange_font_load_family_ex(FlangeContext *ctx,
                                        const char *family,
                                        uint32_t px_size,
                                        float display_scale,
                                        const FlangeFontStyle *style,
                                        FlangeHandle *out_handle) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_font_load_ex(&ctx->font, family, px_size, display_scale, style, out_handle);
}

FlangeResult flange_font_load_family(FlangeContext *ctx,
                                     const char *family,
                                     uint32_t px_size,
                                     float display_scale,
                                     FlangeHandle *out_handle) {
    return flange_font_load_family_ex(ctx, family, px_size, display_scale, NULL, out_handle);
}

FlangeResult flange_font_load_file_ex(FlangeContext *ctx,
                                      const char *path,
                                      uint32_t px_size,
                                      float display_scale,
                                      const FlangeFontStyle *style,
                                      FlangeHandle *out_handle) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_font_load_from_file_ex(&ctx->font, path, px_size, display_scale, style, out_handle);
}

FlangeResult flange_font_load_file(FlangeContext *ctx,
                                   const char *path,
                                   uint32_t px_size,
                                   float display_scale,
                                   FlangeHandle *out_handle) {
    return flange_font_load_file_ex(ctx, path, px_size, display_scale, NULL, out_handle);
}

FlangeResult flange_font_load_memory_ex(FlangeContext *ctx,
                                        const uint8_t *data,
                                        size_t data_size,
                                        uint32_t px_size,
                                        float display_scale,
                                        const FlangeFontStyle *style,
                                        FlangeHandle *out_handle) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_font_load_from_memory_ex(&ctx->font, data, data_size, px_size, display_scale, style, out_handle);
}

FlangeResult flange_font_load_memory(FlangeContext *ctx,
                                     const uint8_t *data,
                                     size_t data_size,
                                     uint32_t px_size,
                                     float display_scale,
                                     FlangeHandle *out_handle) {
    return flange_font_load_memory_ex(ctx, data, data_size, px_size, display_scale, NULL, out_handle);
}

bool flange_font_has_glyph(const FlangeContext *ctx,
                           FlangeHandle handle,
                           uint32_t codepoint) {
    if (!ctx) {
        return false;
    }
    return flange_font_slot_has_glyph(&ctx->font, handle, codepoint);
}

FlangeResult flange_font_unload_handle(FlangeContext *ctx, FlangeHandle handle) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_font_unload(&ctx->font, handle);
}

FlangeResult flange_font_set_display_scale(FlangeContext *ctx,
                                           FlangeHandle handle,
                                           float display_scale) {
    if (!ctx) {
        return FLANGE_ERR_INVALID_ARG;
    }
    return flange_font_set_scale(&ctx->font, handle, display_scale);
}

bool flange_font_metrics(const FlangeContext *ctx,
                         FlangeHandle handle,
                         float *out_ascent,
                         float *out_descent,
                         float *out_line_height) {
    if (!ctx) {
        return false;
    }
    return flange_font_get_metrics(&ctx->font, handle, out_ascent, out_descent, out_line_height);
}

uint32_t flange_shape_text_font_ex(FlangeContext *ctx,
                                   FlangeHandle handle,
                                   const char *utf8,
                                   float x, float baseline_y,
                                   FlangeColor color,
                                   const FlangeTextStyle *style,
                                   FlangeGlyph *out_glyphs,
                                   uint32_t max_glyphs) {
    if (!ctx || !utf8 || !out_glyphs || max_glyphs == 0) {
        return 0;
    }

    float ls = style ? style->letter_spacing : 0.0f;

    FlangeShapedGlyph stack_tmp[512];
    FlangeShapedGlyph *tmp = stack_tmp;
    bool heap_alloc = false;
    if (max_glyphs > 512) {
        tmp = malloc((size_t)max_glyphs * sizeof(*tmp));
        if (!tmp) {
            return 0;
        }
        heap_alloc = true;
    }

    uint32_t count = flange_font_shape_utf8_handle_ex(&ctx->font, handle, utf8, x, baseline_y,
                                                      ls, ctx->frame_counter, tmp, max_glyphs);
    for (uint32_t i = 0; i < count; i++) {
        float u_bias = tmp[i].is_color ? 2.0f : 0.0f;
        out_glyphs[i] = (FlangeGlyph){
            .bounds = { tmp[i].x, tmp[i].y, tmp[i].w, tmp[i].h },
            .uv     = { tmp[i].u0 + u_bias, tmp[i].v0, tmp[i].u1 + u_bias, tmp[i].v1 },
            .color  = color,
        };
    }
    if (heap_alloc) {
        free(tmp);
    }
    return count;
}

uint32_t flange_shape_text_font(FlangeContext *ctx,
                                FlangeHandle handle,
                                const char *utf8,
                                float x, float baseline_y,
                                FlangeColor color,
                                FlangeGlyph *out_glyphs,
                                uint32_t max_glyphs) {
    return flange_shape_text_font_ex(ctx, handle, utf8, x, baseline_y, color, NULL,
                                     out_glyphs, max_glyphs);
}

bool flange_measure_text_ex(FlangeContext *ctx,
                            FlangeHandle handle,
                            const char *utf8,
                            const FlangeTextStyle *style,
                            float *out_width,
                            float *out_height) {
    if (!ctx) {
        return false;
    }
    float ls = style ? style->letter_spacing : 0.0f;
    return flange_font_measure_utf8_ex(&ctx->font, handle, utf8, ls, out_width, out_height);
}

bool flange_measure_text(FlangeContext *ctx,
                         FlangeHandle handle,
                         const char *utf8,
                         float *out_width,
                         float *out_height) {
    return flange_measure_text_ex(ctx, handle, utf8, NULL, out_width, out_height);
}

uint32_t flange_ellipsize_text_ex(FlangeContext *ctx,
                                  FlangeHandle handle,
                                  const char *utf8,
                                  float max_width,
                                  const FlangeTextStyle *style,
                                  char *out_buf,
                                  uint32_t out_cap) {
    if (!ctx) {
        return 0;
    }
    float ls = style ? style->letter_spacing : 0.0f;
    return flange_font_ellipsize_utf8_ex(&ctx->font, handle, utf8, max_width, ls, out_buf, out_cap);
}

uint32_t flange_ellipsize_text(FlangeContext *ctx,
                               FlangeHandle handle,
                               const char *utf8,
                               float max_width,
                               char *out_buf,
                               uint32_t out_cap) {
    return flange_ellipsize_text_ex(ctx, handle, utf8, max_width, NULL, out_buf, out_cap);
}

uint32_t flange_text_hit_test_ex(FlangeContext *ctx,
                                 FlangeHandle handle,
                                 const char *utf8,
                                 float target_x,
                                 const FlangeTextStyle *style) {
    if (!ctx || !utf8) {
        return 0;
    }
    float ls = style ? style->letter_spacing : 0.0f;
    return flange_font_hit_test_utf8_ex(&ctx->font, handle, utf8, target_x, ls);
}

uint32_t flange_text_hit_test(FlangeContext *ctx,
                              FlangeHandle handle,
                              const char *utf8,
                              float target_x) {
    return flange_text_hit_test_ex(ctx, handle, utf8, target_x, NULL);
}

float flange_text_cursor_x_ex(FlangeContext *ctx,
                              FlangeHandle handle,
                              const char *utf8,
                              uint32_t byte_offset,
                              const FlangeTextStyle *style) {
    if (!ctx || !utf8) {
        return 0.0f;
    }
    float ls = style ? style->letter_spacing : 0.0f;
    return flange_font_cursor_x_utf8_ex(&ctx->font, handle, utf8, byte_offset, ls);
}

float flange_text_cursor_x(FlangeContext *ctx,
                           FlangeHandle handle,
                           const char *utf8,
                           uint32_t byte_offset) {
    return flange_text_cursor_x_ex(ctx, handle, utf8, byte_offset, NULL);
}

uint32_t flange_wrap_text_ex(FlangeContext *ctx,
                             FlangeHandle handle,
                             const char *utf8,
                             float max_width,
                             const FlangeTextStyle *style,
                             FlangeTextLine *out_lines,
                             uint32_t max_lines) {
    if (!ctx || !utf8 || !out_lines || max_lines == 0) {
        return 0;
    }
    float ls = style ? style->letter_spacing : 0.0f;
    return flange_font_wrap_utf8_ex(&ctx->font, handle, utf8, max_width, ls, out_lines, max_lines);
}

uint32_t flange_wrap_text(FlangeContext *ctx,
                          FlangeHandle handle,
                          const char *utf8,
                          float max_width,
                          FlangeTextLine *out_lines,
                          uint32_t max_lines) {
    return flange_wrap_text_ex(ctx, handle, utf8, max_width, NULL, out_lines, max_lines);
}

uint32_t flange_shape_text_multiline(FlangeContext *ctx,
                                     FlangeHandle handle,
                                     const char *utf8,
                                     float x,
                                     float first_baseline_y,
                                     float max_width,
                                     FlangeColor color,
                                     const FlangeTextStyle *style,
                                     FlangeGlyph *out_glyphs,
                                     uint32_t max_glyphs,
                                     float *out_total_height) {
    if (out_total_height) {
        *out_total_height = 0.0f;
    }
    if (!ctx || !utf8 || !out_glyphs || max_glyphs == 0) {
        return 0;
    }

    float ls = style ? style->letter_spacing : 0.0f;
    float lh = style ? style->line_height : 0.0f;

    FlangeShapedGlyph stack_tmp[512];
    FlangeShapedGlyph *tmp = stack_tmp;
    bool heap_alloc = false;
    if (max_glyphs > 512) {
        tmp = malloc((size_t)max_glyphs * sizeof(*tmp));
        if (!tmp) {
            return 0;
        }
        heap_alloc = true;
    }

    uint32_t count = flange_font_shape_multiline_utf8(&ctx->font, handle, utf8,
                                                      x, first_baseline_y, max_width,
                                                      ls, lh, ctx->frame_counter,
                                                      tmp, max_glyphs, out_total_height);
    for (uint32_t i = 0; i < count; i++) {
        float u_bias = tmp[i].is_color ? 2.0f : 0.0f;
        out_glyphs[i] = (FlangeGlyph){
            .bounds = { tmp[i].x, tmp[i].y, tmp[i].w, tmp[i].h },
            .uv     = { tmp[i].u0 + u_bias, tmp[i].v0, tmp[i].u1 + u_bias, tmp[i].v1 },
            .color  = color,
        };
    }
    if (heap_alloc) {
        free(tmp);
    }
    return count;
}
