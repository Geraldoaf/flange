#ifndef FLANGE_TEXT_INTERNAL_H
#define FLANGE_TEXT_INTERNAL_H

#include "flange.h"
#include <stdbool.h>
#include <stdint.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <hb.h>

#define FLANGE_ATLAS_SIZE          2048
#define FLANGE_COLOR_ATLAS_SIZE    512
#define FLANGE_ATLAS_CAP           8192
#define FLANGE_MAX_FONTS           32
#define FLANGE_MAX_FALLBACK_FACES  8
#define FLANGE_MAX_FALLBACK_PATHS  32
#define FLANGE_DEFAULT_EVICT_AGE   120
#define FLANGE_SUBPIXEL_BINS       4

typedef struct {
    uint32_t glyph_id;
    uint32_t face_id;        /* 0 = primary/direct, >0 = slot/fallback identifier */
    uint8_t  subpixel_bin;   /* 0..3 -> 0.00, 0.25, 0.50, 0.75 px horizontal shift */
    bool     occupied;
    bool     tombstone;      /* mantém probing linear válido após eviction */
    uint16_t x, y, w, h;
    int16_t  bearing_x, bearing_y;
    uint64_t last_used_frame;
} FlangeAtlasGlyph;

typedef struct {
    uint32_t          width;
    uint32_t          height;
    uint32_t          bpp;       /* 1 = R8_UNORM, 4 = RGBA8 premultiplied */
    uint8_t          *pixels;    /* width * height * bpp */
    bool              dirty;     /* true quando um glifo novo entrou ou houve reset/eviction */
    uint32_t          dirty_x0;  /* inclusive */
    uint32_t          dirty_y0;  /* inclusive */
    uint32_t          dirty_x1;  /* exclusive */
    uint32_t          dirty_y1;  /* exclusive */
    uint32_t          cursor_x;
    uint32_t          cursor_y;
    uint32_t          row_h;
    uint64_t          evict_age; /* frames sem uso antes de eviction (0 = desativado) */
    FlangeAtlasGlyph  entries[FLANGE_ATLAS_CAP];
} FlangeGlyphAtlas;

typedef struct {
    float x, y, w, h;
    float u0, v0, u1, v1;
    bool  is_color;
} FlangeShapedGlyph;

typedef struct {
    FT_Face    ft_face;
    hb_font_t *hb_font;
    uint32_t   px_size;
    float      display_scale;
    uint32_t   face_id;
    char       path[512];
} FlangeFallbackFace;

typedef struct {
    bool       occupied;
    uint32_t   generation;
    uint32_t   face_id;
    FT_Face    ft_face;
    hb_font_t *hb_font;
    uint8_t   *mem_data;       /* owned copy for FT_New_Memory_Face, NULL for file fonts */
    uint32_t   px_size;
    float      display_scale;
    float      ascent;         /* em pixels lógicos */
    float      descent;        /* em pixels lógicos */
    float      line_height;    /* em pixels lógicos */
} FlangeFontSlot;

typedef struct {
    FT_Library          ft_lib;
    FT_Face             ft_face;       /* primary face (slot 0) - compat */
    hb_font_t          *hb_font;       /* primary hb_font (slot 0) - compat */
    hb_buffer_t        *hb_buf;
    FlangeGlyphAtlas    atlas;         /* R8_UNORM text glyph atlas */
    FlangeGlyphAtlas    color_atlas;   /* RGBA8 color emoji atlas (lazy init) */
    float               ascent;        /* primary metrics em pixels lógicos */
    float               descent;
    float               line_height;
    uint32_t            px_size;
    float               display_scale;
    uint32_t            next_face_id;
    FlangeFontSlot      fonts[FLANGE_MAX_FONTS];
    FlangeFallbackFace  fallbacks[FLANGE_MAX_FALLBACK_FACES];
    uint32_t            fallback_count;
    char               *fallback_paths[FLANGE_MAX_FALLBACK_PATHS];
    uint32_t            fallback_path_count;
} FlangeFontMgr;

/* Atlas (src/text/glyph_atlas.c) */
FlangeResult flange_atlas_init(FlangeGlyphAtlas *atlas, uint32_t w, uint32_t h);
FlangeResult flange_atlas_init_rgba(FlangeGlyphAtlas *atlas, uint32_t w, uint32_t h);
void         flange_atlas_destroy(FlangeGlyphAtlas *atlas);
void         flange_atlas_reset(FlangeGlyphAtlas *atlas);
void         flange_atlas_mark_dirty_rect(FlangeGlyphAtlas *atlas,
                                          uint32_t x, uint32_t y, uint32_t w, uint32_t h);
void         flange_atlas_clear_dirty(FlangeGlyphAtlas *atlas);
bool         flange_atlas_get_dirty_rect(const FlangeGlyphAtlas *atlas,
                                         uint32_t *out_x, uint32_t *out_y,
                                         uint32_t *out_w, uint32_t *out_h);
uint32_t     flange_atlas_evict_stale(FlangeGlyphAtlas *atlas,
                                      uint64_t current_frame, uint64_t max_age);
uint32_t     flange_atlas_invalidate_face(FlangeGlyphAtlas *atlas, uint32_t face_id);

const FlangeAtlasGlyph *flange_atlas_find(FlangeGlyphAtlas *atlas,
                                          uint32_t glyph_id, uint64_t frame);
const FlangeAtlasGlyph *flange_atlas_find_ex(FlangeGlyphAtlas *atlas,
                                             uint32_t face_id, uint32_t glyph_id,
                                             uint64_t frame);
const FlangeAtlasGlyph *flange_atlas_find_subpixel(FlangeGlyphAtlas *atlas,
                                                   uint32_t face_id, uint32_t glyph_id,
                                                   uint8_t subpixel_bin, uint64_t frame);

const FlangeAtlasGlyph *flange_atlas_insert(FlangeGlyphAtlas *atlas, uint32_t glyph_id,
                                            const uint8_t *bitmap, uint32_t w, uint32_t h,
                                            int32_t pitch, int16_t bx, int16_t by,
                                            uint64_t frame);
const FlangeAtlasGlyph *flange_atlas_insert_ex(FlangeGlyphAtlas *atlas,
                                               uint32_t face_id, uint32_t glyph_id,
                                               const uint8_t *bitmap, uint32_t w, uint32_t h,
                                               int32_t pitch, int16_t bx, int16_t by,
                                               uint64_t frame);
const FlangeAtlasGlyph *flange_atlas_insert_subpixel(FlangeGlyphAtlas *atlas,
                                                     uint32_t face_id, uint32_t glyph_id,
                                                     uint8_t subpixel_bin,
                                                     const uint8_t *bitmap, uint32_t w, uint32_t h,
                                                     int32_t pitch, int16_t bx, int16_t by,
                                                     uint64_t frame);

/* Font manager (src/text/font_mgr.c) */
FlangeResult flange_font_init(FlangeFontMgr *mgr, const char *family, uint32_t px_size);
void         flange_font_destroy(FlangeFontMgr *mgr);

FlangeHandle flange_font_primary_handle(const FlangeFontMgr *mgr);
FlangeResult flange_font_load(FlangeFontMgr *mgr, const char *family, uint32_t px_size,
                              float display_scale, FlangeHandle *out_handle);
FlangeResult flange_font_load_ex(FlangeFontMgr *mgr, const char *family, uint32_t px_size,
                                 float display_scale, const FlangeFontStyle *style,
                                 FlangeHandle *out_handle);
FlangeResult flange_font_load_from_file(FlangeFontMgr *mgr, const char *path, uint32_t px_size,
                                        float display_scale, FlangeHandle *out_handle);
FlangeResult flange_font_load_from_file_ex(FlangeFontMgr *mgr, const char *path, uint32_t px_size,
                                           float display_scale, const FlangeFontStyle *style,
                                           FlangeHandle *out_handle);
FlangeResult flange_font_load_from_memory(FlangeFontMgr *mgr, const uint8_t *data, size_t data_size,
                                          uint32_t px_size, float display_scale,
                                          FlangeHandle *out_handle);
FlangeResult flange_font_load_from_memory_ex(FlangeFontMgr *mgr, const uint8_t *data, size_t data_size,
                                             uint32_t px_size, float display_scale,
                                             const FlangeFontStyle *style,
                                             FlangeHandle *out_handle);
bool         flange_font_slot_has_glyph(const FlangeFontMgr *mgr, FlangeHandle handle,
                                        uint32_t codepoint);
FlangeResult flange_font_unload(FlangeFontMgr *mgr, FlangeHandle handle);
FlangeResult flange_font_set_scale(FlangeFontMgr *mgr, FlangeHandle handle,
                                   float display_scale);
bool         flange_font_get_metrics(const FlangeFontMgr *mgr, FlangeHandle handle,
                                     float *out_ascent, float *out_descent,
                                     float *out_line_height);

uint32_t     flange_font_shape_utf8(FlangeFontMgr *mgr, const char *utf8,
                                    float start_x, float baseline_y, uint64_t frame,
                                    FlangeShapedGlyph *out_glyphs, uint32_t max_glyphs);
uint32_t     flange_font_shape_utf8_handle(FlangeFontMgr *mgr, FlangeHandle handle,
                                           const char *utf8, float start_x, float baseline_y,
                                           uint64_t frame, FlangeShapedGlyph *out_glyphs,
                                           uint32_t max_glyphs);
uint32_t     flange_font_shape_utf8_handle_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                              const char *utf8, float start_x, float baseline_y,
                                              float letter_spacing, uint64_t frame,
                                              FlangeShapedGlyph *out_glyphs, uint32_t max_glyphs);

bool         flange_font_measure_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                      const char *utf8,
                                      float *out_width, float *out_height);
bool         flange_font_measure_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                         const char *utf8, float letter_spacing,
                                         float *out_width, float *out_height);
uint32_t     flange_font_hit_test_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                       const char *utf8, float target_x);
uint32_t     flange_font_hit_test_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                          const char *utf8, float target_x,
                                          float letter_spacing);
float        flange_font_cursor_x_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                       const char *utf8, uint32_t byte_offset);
float        flange_font_cursor_x_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                          const char *utf8, uint32_t byte_offset,
                                          float letter_spacing);
uint32_t     flange_font_wrap_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                   const char *utf8, float max_width,
                                   FlangeTextLine *out_lines, uint32_t max_lines);
uint32_t     flange_font_wrap_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                      const char *utf8, float max_width,
                                      float letter_spacing,
                                      FlangeTextLine *out_lines, uint32_t max_lines);
uint32_t     flange_font_shape_multiline_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                              const char *utf8, float start_x,
                                              float first_baseline_y, float max_width,
                                              float letter_spacing, float line_height,
                                              uint64_t frame,
                                              FlangeShapedGlyph *out_glyphs,
                                              uint32_t max_glyphs,
                                              float *out_total_height);
uint32_t     flange_font_ellipsize_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                        const char *utf8, float max_width,
                                        char *out_buf, uint32_t out_cap);
uint32_t     flange_font_ellipsize_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                           const char *utf8, float max_width,
                                           float letter_spacing,
                                           char *out_buf, uint32_t out_cap);

#endif /* FLANGE_TEXT_INTERNAL_H */
