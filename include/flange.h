#ifndef FLANGE_H
#define FLANGE_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "flange_events.h"

#ifdef __cplusplus
extern "C" {
#define FLANGE_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#define FLANGE_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

#include "flange_version.h"

typedef enum {
    FLANGE_LOG_LEVEL_DEBUG = 0,
    FLANGE_LOG_LEVEL_INFO  = 1,
    FLANGE_LOG_LEVEL_WARN  = 2,
    FLANGE_LOG_LEVEL_ERROR = 3,
} FlangeLogLevel;

typedef void (*FlangeLogFn)(FlangeLogLevel level, const char *msg, void *userdata);

typedef enum {
    FLANGE_OK = 0,
    FLANGE_ERR_INVALID_ARG = -1,
    FLANGE_ERR_OUT_OF_MEMORY = -2,
    FLANGE_ERR_PLATFORM_INIT = -3,
    FLANGE_ERR_VULKAN_INIT = -4,
} FlangeResult;

typedef struct FlangeContext FlangeContext;
typedef struct FlangeWindow FlangeWindow ;

typedef struct {
    const char *title;       /* título da janela (UTF-8, null-terminated) */
    uint32_t    width;       /* largura inicial em pixels lógicos */
    uint32_t    height;      /* altura inicial em pixels lógicos */
    uint32_t    max_fps;     /* 0 = usa o refresh rate do monitor */
    bool        transparent; /* solicita swapchain com alpha se o compositor suportar */
    bool        borderless;
    bool        prefer_discrete_gpu; /* false = prefere GPU integrada (menor RAM/bateria) */
} FlangeConfig;

typedef struct {
    uint32_t index;
    uint32_t generation;
} FlangeHandle;

typedef struct{
    float x;
    float y;
    float w;
    float h;
} FlangeRect;

typedef struct{
    float r;
    float g;
    float b;
    float a;
}FlangeColor;

typedef struct {
    FlangeRect rect;            /* 16 bytes: x, y, w, h em pixels lógicos */
    float      corner_radii[4]; /* 16 bytes: TL, TR, BR, BL (mesma ordem de FlangeQuad) */
} FlangeClip;

typedef struct {
    const void *data;      /* ponteiro para o início da arena (gerenciada pelo caller) */
    uint32_t    size;      /* tamanho total em bytes usados neste frame */
    uint32_t    quad_offset;
    uint32_t    quad_count;
    uint32_t    glyph_offset;
    uint32_t    glyph_count;
    uint32_t    clip_offset;
    uint32_t    clip_count;
    uint32_t    clip_radii_offset; /* offset na arena para array de float[4] (16 bytes por clip) */
    uint32_t    clip_radii_count;  /* 0 = sem raios (todos 0.0f, compatível com FlangeRect[]) */
} FlangeFrameDesc;

typedef struct {
    FlangeRect  bounds; /* 16 bytes: x, y, w, h em pixels */
    FlangeRect  uv;     /* 16 bytes: u0, v0, u1, v1 no atlas */
    FlangeColor color;  /* 16 bytes: straight alpha */
} FlangeGlyph;

typedef struct {
    FlangeRect  bounds;           /* 16 bytes: x, y, w, h */
    float       corner_radii[4];  /* 16 bytes: top-left, top-right, bottom-right, bottom-left */
    float       border_widths[4]; /* 16 bytes: top, right, bottom, left */
    FlangeColor bg_color;         /* 16 bytes: cor de preenchimento (straight alpha) */
    FlangeColor border_color;     /* 16 bytes: cor da borda (straight alpha) */
    uint32_t    clip_id;          /*  4 bytes: índice no array de clips da arena (0 = sem clip) */
    uint32_t    flags;            /*  4 bytes: bitmask para opções futuras (ex.: sombra, gradiente) */
    uint32_t    _pad[2];          /*  8 bytes: preenchimento explícito para fechar múltiplo de 16 */
} FlangeQuad;

#define FLANGE_QUAD_FLAG_SHADOW    (1u << 0)
#define FLANGE_QUAD_FLAG_GRADIENT  (1u << 1)
#define FLANGE_QUAD_FLAG_UNDERCURL (1u << 2)
#define FLANGE_QUAD_FLAG_ARC       (1u << 3)

typedef enum {
    FLANGE_DRAW_CMD_QUADS             = 0,
    FLANGE_DRAW_CMD_GLYPHS            = 1,
    FLANGE_DRAW_CMD_IMAGES            = 2,
    FLANGE_DRAW_CMD_POST_REGION_BEGIN = 3, /* bounds = regiao logica; image_handle = efeito ({0,0} = global) */
    FLANGE_DRAW_CMD_POST_REGION_END   = 4,
} FlangeDrawCmdKind;

typedef struct {
    FlangeDrawCmdKind kind;
    uint32_t          first;
    uint32_t          count;
    uint32_t          clip_id;
    FlangeHandle      image_handle;
    FlangeRect        bounds;
    FlangeRect        uv;
    float             corner_radii[4];
    FlangeColor       tint;
} FlangeDrawCmd;

typedef struct {
    double quads_us;
    double text_us;
    double images_us;
    double post_us;
    double total_us;
    bool   valid;
} FlangeGpuTimestamps;

FLANGE_STATIC_ASSERT(sizeof(FlangeQuad) == 96, "FlangeQuad deve ter 96 bytes");
FLANGE_STATIC_ASSERT(sizeof(FlangeGlyph) == 48, "FlangeGlyph deve ter 48 bytes");
FLANGE_STATIC_ASSERT(sizeof(FlangeRect) == 16, "FlangeRect deve ter 16 bytes");
FLANGE_STATIC_ASSERT(sizeof(FlangeColor) == 16, "FlangeColor deve ter 16 bytes");
FLANGE_STATIC_ASSERT(sizeof(FlangeClip) == 32, "FlangeClip deve ter 32 bytes");

uint32_t flange_abi_version(void);
const char *flange_version_string(void);
void flange_version_numbers(uint32_t *major, uint32_t *minor, uint32_t *patch);
void flange_set_log_callback(FlangeLogFn fn, void *userdata);
FlangeResult flange_create(const FlangeConfig *cfg, FlangeContext **out_ctx);
void flange_destroy(FlangeContext *ctx);
FlangeResult flange_submit_frame(FlangeContext *ctx, const FlangeFrameDesc *frame);
FlangeResult flange_submit_frame_ordered(FlangeContext *ctx,
                                         const FlangeFrameDesc *frame,
                                         const FlangeDrawCmd *cmds,
                                         uint32_t cmd_count,
                                         float time_sec);
void flange_wake(FlangeContext *ctx);
void flange_request_redraw(FlangeContext *ctx);
bool flange_wait_events(FlangeContext *ctx);
bool flange_set_window_hit_test(FlangeContext *ctx, FlangeHitTestFn fn, void *userdata);
bool flange_window_set_csd_hit_test(FlangeContext *ctx,
                                    int32_t titlebar_h,
                                    int32_t resize_border,
                                    int32_t exclude_left,
                                    int32_t exclude_right);
void flange_window_set_title(FlangeContext *ctx, const char *title);
void flange_window_set_min_size(FlangeContext *ctx, uint32_t min_w, uint32_t min_h);
void flange_window_minimize(FlangeContext *ctx);
void flange_window_toggle_maximize(FlangeContext *ctx);
void flange_window_set_fullscreen(FlangeContext *ctx, bool fullscreen);
bool flange_window_set_backdrop_blur(FlangeContext *ctx, bool enabled);
bool flange_window_set_backdrop_blur_ex(FlangeContext *ctx, bool enabled, float corner_radius);

/* Multi-window sharing one FlangeContext / VkDevice / Glyph Atlas */
FlangeResult flange_window_create(FlangeContext *ctx, const FlangeConfig *cfg,
                                  FlangeWindow **out_win);
void         flange_window_destroy(FlangeWindow *win);
uint32_t     flange_window_id(const FlangeWindow *win);
FlangeResult flange_window_submit_frame(FlangeWindow *win, const FlangeFrameDesc *frame);
FlangeResult flange_window_submit_frame_ordered(FlangeWindow *win,
                                                const FlangeFrameDesc *frame,
                                                const FlangeDrawCmd *cmds,
                                                uint32_t cmd_count,
                                                float time_sec);
void         flange_window_set_title_ex(FlangeWindow *win, const char *title);
FlangeResult flange_window_set_icon(FlangeContext *ctx,
                                    uint32_t width, uint32_t height,
                                    const void *rgba8_pixels);
uint32_t flange_shape_text(FlangeContext *ctx, const char *utf8,
                           float x, float baseline_y, FlangeColor color,
                           FlangeGlyph *out_glyphs, uint32_t max_glyphs);

bool flange_poll_event(FlangeContext *ctx, FlangeEvent *out_event);
bool flange_set_app_metadata(const char *app_name,
                             const char *app_version,
                             const char *app_id);
FlangeTheme flange_get_system_theme(void);
bool flange_set_clipboard(const char *utf8);
size_t flange_get_clipboard(char *out_buf, size_t buf_size);
bool flange_set_cursor(FlangeCursor cursor);
bool flange_set_text_input_area(FlangeContext *ctx,
                                int x, int y, int w, int h,
                                int cursor_offset);
bool flange_show_file_dialog(FlangeContext *ctx,
                             FlangeFileDialogKind kind,
                             const FlangeFileFilter *filters,
                             int num_filters,
                             const char *default_location,
                             bool allow_many,
                             FlangeFileDialogCallback callback,
                             void *userdata);

FlangeResult flange_image_create(FlangeContext *ctx,
                                 uint32_t width, uint32_t height,
                                 const void *rgba8_pixels,
                                 FlangeHandle *out_handle);
FlangeResult flange_image_update(FlangeContext *ctx,
                                 FlangeHandle handle,
                                 uint32_t width, uint32_t height,
                                 const void *rgba8_pixels);
void flange_image_destroy(FlangeContext *ctx, FlangeHandle handle);

FlangeResult flange_svg_rasterize(const uint8_t *svg_data,
                                  size_t svg_size,
                                  uint32_t width,
                                  uint32_t height,
                                  uint8_t *out_rgba,
                                  size_t out_cap_bytes);
FlangeResult flange_image_create_svg(FlangeContext *ctx,
                                     const uint8_t *svg_data,
                                     size_t svg_size,
                                     uint32_t logical_w,
                                     uint32_t logical_h,
                                     float display_scale,
                                     FlangeHandle *out_handle);
FlangeResult flange_image_create_svg_file(FlangeContext *ctx,
                                          const char *path,
                                          uint32_t logical_w,
                                          uint32_t logical_h,
                                          float display_scale,
                                          FlangeHandle *out_handle);
FlangeResult flange_post_set_shader_spv(FlangeContext *ctx,
                                        const uint32_t *spv_code,
                                        size_t spv_bytes);
FlangeResult flange_post_add_shader_spv(FlangeContext *ctx,
                                        const uint32_t *spv_code,
                                        size_t spv_bytes);
uint32_t     flange_post_pass_count(const FlangeContext *ctx);
FlangeResult flange_post_set_shader_file(FlangeContext *ctx, const char *spv_path);
void flange_post_clear_shader(FlangeContext *ctx);
FlangeResult flange_post_effect_create_spv(FlangeContext *ctx,
                                           const uint32_t *spv_code,
                                           size_t spv_bytes,
                                           FlangeHandle *out_handle);
FlangeResult flange_post_effect_add_pass_spv(FlangeContext *ctx,
                                             FlangeHandle handle,
                                             const uint32_t *spv_code,
                                             size_t spv_bytes);
FlangeResult flange_post_effect_create_file(FlangeContext *ctx,
                                            const char *spv_path,
                                            FlangeHandle *out_handle);
void flange_post_effect_destroy(FlangeContext *ctx, FlangeHandle handle);
FlangeResult flange_post_set_blur(FlangeContext *ctx, bool enabled, float offset);

typedef struct {
    float      opacity;        /* default 1.0 */
    float      password_mode;  /* 0.0 or 1.0 */
    float      cursor_time;    /* seconds since last cursor move */
    float      cursor[4];      /* x, y, w, h */
    float      prev_cursor[4]; /* x, y, w, h */
    float      mouse[4];       /* x, y, z, w */
    FlangeRect area_bounds;    /* optional terminal area bounds (w > 0 && h > 0 enables) */
} FlangePostUniforms;

FlangeResult flange_post_set_uniforms(FlangeContext *ctx,
                                      const FlangePostUniforms *uniforms);
FlangeResult flange_get_gpu_timestamps(const FlangeContext *ctx,
                                       FlangeGpuTimestamps *out_ts);
FlangeResult flange_capture_rgba(FlangeContext *ctx,
                                 uint8_t *out_rgba,
                                 uint32_t *out_width,
                                 uint32_t *out_height,
                                 size_t out_cap_bytes);

typedef struct {
    uint32_t weight; /* peso CSS 100..900 (0 = padrão da fonte / 400) */
    bool     italic; /* true = solicita estilo itálico no fontconfig */
} FlangeFontStyle;

typedef struct {
    float letter_spacing; /* tracking adicional em pixels lógicos por cluster (pode ser negativo) */
    float line_height;    /* altura de linha em pixels lógicos (0.0 = usa line_height nativo da fonte) */
} FlangeTextStyle;

typedef struct {
    uint32_t byte_offset;
    uint32_t byte_len;
    float    width;
} FlangeTextLine;

FlangeHandle flange_font_primary(const FlangeContext *ctx);
FlangeResult flange_font_load_family(FlangeContext *ctx,
                                     const char *family,
                                     uint32_t px_size,
                                     float display_scale,
                                     FlangeHandle *out_handle);
FlangeResult flange_font_load_family_ex(FlangeContext *ctx,
                                        const char *family,
                                        uint32_t px_size,
                                        float display_scale,
                                        const FlangeFontStyle *style,
                                        FlangeHandle *out_handle);
FlangeResult flange_font_load_file(FlangeContext *ctx,
                                   const char *path,
                                   uint32_t px_size,
                                   float display_scale,
                                   FlangeHandle *out_handle);
FlangeResult flange_font_load_file_ex(FlangeContext *ctx,
                                      const char *path,
                                      uint32_t px_size,
                                      float display_scale,
                                      const FlangeFontStyle *style,
                                      FlangeHandle *out_handle);
FlangeResult flange_font_load_memory(FlangeContext *ctx,
                                     const uint8_t *data,
                                     size_t data_size,
                                     uint32_t px_size,
                                     float display_scale,
                                     FlangeHandle *out_handle);
FlangeResult flange_font_load_memory_ex(FlangeContext *ctx,
                                        const uint8_t *data,
                                        size_t data_size,
                                        uint32_t px_size,
                                        float display_scale,
                                        const FlangeFontStyle *style,
                                        FlangeHandle *out_handle);
bool flange_font_has_glyph(const FlangeContext *ctx,
                           FlangeHandle handle,
                           uint32_t codepoint);
FlangeResult flange_font_unload_handle(FlangeContext *ctx, FlangeHandle handle);
FlangeResult flange_font_set_display_scale(FlangeContext *ctx,
                                           FlangeHandle handle,
                                           float display_scale);
bool flange_font_metrics(const FlangeContext *ctx,
                         FlangeHandle handle,
                         float *out_ascent,
                         float *out_descent,
                         float *out_line_height);
uint32_t flange_shape_text_font(FlangeContext *ctx,
                                FlangeHandle handle,
                                const char *utf8,
                                float x, float baseline_y,
                                FlangeColor color,
                                FlangeGlyph *out_glyphs,
                                uint32_t max_glyphs);
uint32_t flange_shape_text_font_ex(FlangeContext *ctx,
                                   FlangeHandle handle,
                                   const char *utf8,
                                   float x, float baseline_y,
                                   FlangeColor color,
                                   const FlangeTextStyle *style,
                                   FlangeGlyph *out_glyphs,
                                   uint32_t max_glyphs);
bool flange_measure_text(FlangeContext *ctx,
                         FlangeHandle handle,
                         const char *utf8,
                         float *out_width,
                         float *out_height);
bool flange_measure_text_ex(FlangeContext *ctx,
                            FlangeHandle handle,
                            const char *utf8,
                            const FlangeTextStyle *style,
                            float *out_width,
                            float *out_height);
uint32_t flange_ellipsize_text(FlangeContext *ctx,
                               FlangeHandle handle,
                               const char *utf8,
                               float max_width,
                               char *out_buf,
                               uint32_t out_cap);
uint32_t flange_ellipsize_text_ex(FlangeContext *ctx,
                                  FlangeHandle handle,
                                  const char *utf8,
                                  float max_width,
                                  const FlangeTextStyle *style,
                                  char *out_buf,
                                  uint32_t out_cap);
uint32_t flange_text_hit_test(FlangeContext *ctx,
                              FlangeHandle handle,
                              const char *utf8,
                              float target_x);
uint32_t flange_text_hit_test_ex(FlangeContext *ctx,
                                 FlangeHandle handle,
                                 const char *utf8,
                                 float target_x,
                                 const FlangeTextStyle *style);
float flange_text_cursor_x(FlangeContext *ctx,
                           FlangeHandle handle,
                           const char *utf8,
                           uint32_t byte_offset);
float flange_text_cursor_x_ex(FlangeContext *ctx,
                              FlangeHandle handle,
                              const char *utf8,
                              uint32_t byte_offset,
                              const FlangeTextStyle *style);
uint32_t flange_wrap_text(FlangeContext *ctx,
                          FlangeHandle handle,
                          const char *utf8,
                          float max_width,
                          FlangeTextLine *out_lines,
                          uint32_t max_lines);
uint32_t flange_wrap_text_ex(FlangeContext *ctx,
                             FlangeHandle handle,
                             const char *utf8,
                             float max_width,
                             const FlangeTextStyle *style,
                             FlangeTextLine *out_lines,
                             uint32_t max_lines);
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
                                     float *out_total_height);

#ifdef __cplusplus
}
#endif

#endif /* FLANGE_H */
