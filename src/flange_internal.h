#ifndef FLANGE_INTERNAL_H
#define FLANGE_INTERNAL_H

#include "flange.h"
#include "text/text_internal.h"
#include "vk/vk_internal.h"
#include <SDL3/SDL.h>

struct FlangeContext {
    FlangeConfig  config;
    bool          running;
    SDL_Window   *window;
    FlangeVk      vk;
    FlangeFontMgr font;
    uint64_t      frame_counter;
    uint32_t      wake_event_type;
    void         *wl_bg_effect;
};

struct FlangeWindow {
    FlangeContext *ctx;
    SDL_Window    *sdl_window;
    uint32_t       window_id;
    bool           open;
    FlangeVkWindow vk_win;
};

FlangeResult flange_platform_init(FlangeContext *ctx);
void         flange_platform_shutdown(FlangeContext *ctx);
void         flange_platform_wake(FlangeContext *ctx);
void         flange_platform_request_redraw(FlangeContext *ctx);
bool         flange_platform_wait_events(FlangeContext *ctx);
bool         flange_platform_set_window_hit_test(FlangeContext *ctx,
                                                 FlangeHitTestFn fn,
                                                 void *userdata);
bool         flange_platform_set_csd_hit_test(FlangeContext *ctx,
                                              int32_t titlebar_h,
                                              int32_t resize_border,
                                              int32_t exclude_left,
                                              int32_t exclude_right);
void         flange_platform_set_title(FlangeContext *ctx, const char *title);
void         flange_platform_set_min_size(FlangeContext *ctx, uint32_t min_w, uint32_t min_h);
void         flange_platform_minimize(FlangeContext *ctx);
void         flange_platform_toggle_maximize(FlangeContext *ctx);
void         flange_platform_set_fullscreen(FlangeContext *ctx, bool fullscreen);
bool         flange_platform_set_backdrop_blur(FlangeContext *ctx, bool enabled);
bool         flange_platform_set_backdrop_blur_ex(FlangeContext *ctx, bool enabled, float corner_radius);
FlangeResult flange_platform_set_icon(FlangeContext *ctx,
                                      uint32_t width, uint32_t height,
                                      const void *rgba8_pixels);
void         flange_log_emit(FlangeLogLevel level, const char *msg);
bool         flange_platform_poll_event(FlangeContext *ctx, FlangeEvent *out_event);
bool         flange_platform_set_app_metadata(const char *app_name,
                                              const char *app_version,
                                              const char *app_id);
FlangeTheme  flange_platform_get_system_theme(void);
bool         flange_platform_set_clipboard(const char *utf8);
size_t       flange_platform_get_clipboard(char *out_buf, size_t buf_size);
bool         flange_platform_set_cursor(FlangeCursor cursor);
bool         flange_platform_set_text_input_area(FlangeContext *ctx,
                                                 int x, int y, int w, int h,
                                                 int cursor_offset);
bool         flange_platform_show_file_dialog(FlangeContext *ctx,
                                              FlangeFileDialogKind kind,
                                              const FlangeFileFilter *filters,
                                              int num_filters,
                                              const char *default_location,
                                              bool allow_many,
                                              FlangeFileDialogCallback callback,
                                              void *userdata);

#endif /* FLANGE_INTERNAL_H */
