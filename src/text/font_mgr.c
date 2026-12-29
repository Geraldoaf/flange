#include "text_internal.h"
#include <fontconfig/fontconfig.h>
#include <hb-ft.h>
#include FT_OUTLINE_H
#include FT_MULTIPLE_MASTERS_H
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t compute_scaled_px(uint32_t px_size, float display_scale) {
    if (display_scale < 0.25f) {
        display_scale = 1.0f;
    }
    float scaled = (float)px_size * display_scale + 0.5f;
    return (scaled < 1.0f) ? 1u : (uint32_t)scaled;
}

static bool select_face_pixel_size(FT_Face face, uint32_t target_px) {
    if (FT_Set_Pixel_Sizes(face, 0, target_px) == 0) {
        return true;
    }
    if (face->num_fixed_sizes <= 0 || !face->available_sizes) {
        return false;
    }
    int best_idx = 0;
    int best_diff = abs((int)face->available_sizes[0].height - (int)target_px);
    for (int i = 1; i < face->num_fixed_sizes; i++) {
        int diff = abs((int)face->available_sizes[i].height - (int)target_px);
        if (diff < best_diff) {
            best_diff = diff;
            best_idx = i;
        }
    }
    return FT_Select_Size(face, best_idx) == 0;
}

static bool duplicate_cstr(const char *src, char **out) {
    size_t len = strlen(src);
    char *copy = malloc(len + 1);
    if (!copy) {
        return false;
    }
    memcpy(copy, src, len + 1);
    *out = copy;
    return true;
}

static bool resolve_font_path_ex(const char *family, const FlangeFontStyle *style,
                                 char *out_path, size_t cap) {
    FcConfig *cfg = FcInitLoadConfigAndFonts();
    if (!cfg) {
        return false;
    }

    FcPattern *pat = FcNameParse((const FcChar8 *)(family ? family : "monospace"));
    if (!pat) {
        FcConfigDestroy(cfg);
        return false;
    }

    if (style) {
        if (style->weight > 0) {
            FcPatternDel(pat, FC_WEIGHT);
            FcPatternAddInteger(pat, FC_WEIGHT, FcWeightFromOpenType((int)style->weight));
        }
        if (style->italic) {
            FcPatternDel(pat, FC_SLANT);
            FcPatternAddInteger(pat, FC_SLANT, FC_SLANT_ITALIC);
        }
    }

    FcConfigSubstitute(cfg, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);

    FcResult fc_res;
    FcPattern *match = FcFontMatch(cfg, pat, &fc_res);
    bool ok = false;
    if (match) {
        FcChar8 *file = NULL;
        if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch && file) {
            snprintf(out_path, cap, "%s", (const char *)file);
            ok = true;
        }
        FcPatternDestroy(match);
    }

    FcPatternDestroy(pat);
    FcConfigDestroy(cfg);
    return ok;
}

static bool resolve_font_path(const char *family, char *out_path, size_t cap) {
    return resolve_font_path_ex(family, NULL, out_path, cap);
}

static void apply_var_weight(FT_Library ft_lib, FT_Face face, const FlangeFontStyle *style) {
    if (!style || style->weight == 0 || !face || !FT_HAS_MULTIPLE_MASTERS(face)) {
        return;
    }
    FT_MM_Var *mm = NULL;
    if (FT_Get_MM_Var(face, &mm) != 0 || !mm) {
        return;
    }
    if (mm->num_axis == 0 || !mm->axis) {
        FT_Done_MM_Var(ft_lib, mm);
        return;
    }

    FT_Fixed stack_coords[16];
    FT_Fixed *coords = stack_coords;
    bool heap_alloc = false;
    if (mm->num_axis > 16) {
        coords = malloc((size_t)mm->num_axis * sizeof(FT_Fixed));
        if (!coords) {
            FT_Done_MM_Var(ft_lib, mm);
            return;
        }
        heap_alloc = true;
    }

    bool has_wght = false;
    for (FT_UInt i = 0; i < mm->num_axis; i++) {
        coords[i] = mm->axis[i].def;
        if (mm->axis[i].tag == FT_MAKE_TAG('w', 'g', 'h', 't')) {
            FT_Fixed target = (FT_Fixed)((FT_Long)style->weight << 16);
            if (target < mm->axis[i].minimum) {
                target = mm->axis[i].minimum;
            }
            if (target > mm->axis[i].maximum) {
                target = mm->axis[i].maximum;
            }
            coords[i] = target;
            has_wght = true;
        }
    }

    if (has_wght) {
        (void)FT_Set_Var_Design_Coordinates(face, mm->num_axis, coords);
    }

    if (heap_alloc) {
        free(coords);
    }
    FT_Done_MM_Var(ft_lib, mm);
}

static void populate_fallback_paths(FlangeFontMgr *mgr, const char *family) {
    /* Garante que a fonte de emojis coloridos do sistema entre cedo na cadeia
       (no Fontconfig Linux ela pode ficar além da posição 150 em FcFontSort). */
    char emoji_path[512];
    if (resolve_font_path("emoji", emoji_path, sizeof(emoji_path)) &&
        mgr->fallback_path_count < FLANGE_MAX_FALLBACK_PATHS) {
        char *copy = NULL;
        if (duplicate_cstr(emoji_path, &copy)) {
            mgr->fallback_paths[mgr->fallback_path_count++] = copy;
        }
    }

    FcConfig *cfg = FcInitLoadConfigAndFonts();
    if (!cfg) {
        return;
    }

    FcPattern *pat = FcNameParse((const FcChar8 *)(family ? family : "sans-serif"));
    if (!pat) {
        FcConfigDestroy(cfg);
        return;
    }

    FcConfigSubstitute(cfg, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);

    FcResult fc_res;
    FcFontSet *fs = FcFontSort(cfg, pat, FcTrue, NULL, &fc_res);
    if (fs) {
        for (int i = 0; i < fs->nfont && mgr->fallback_path_count < FLANGE_MAX_FALLBACK_PATHS; i++) {
            FcChar8 *file = NULL;
            if (FcPatternGetString(fs->fonts[i], FC_FILE, 0, &file) != FcResultMatch || !file) {
                continue;
            }
            const char *path = (const char *)file;
            bool dup = false;
            for (uint32_t j = 0; j < mgr->fallback_path_count; j++) {
                if (strcmp(mgr->fallback_paths[j], path) == 0) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                char *copy = NULL;
                if (duplicate_cstr(path, &copy)) {
                    mgr->fallback_paths[mgr->fallback_path_count++] = copy;
                }
            }
        }
        FcFontSetDestroy(fs);
    }

    FcPatternDestroy(pat);
    FcConfigDestroy(cfg);
}

static FlangeFontSlot *get_valid_slot(FlangeFontMgr *mgr, FlangeHandle handle) {
    if (!mgr || handle.generation == 0 || handle.index >= FLANGE_MAX_FONTS) {
        return NULL;
    }
    FlangeFontSlot *slot = &mgr->fonts[handle.index];
    if (!slot->occupied || slot->generation != handle.generation) {
        return NULL;
    }
    return slot;
}

static const FlangeFontSlot *get_valid_slot_const(const FlangeFontMgr *mgr, FlangeHandle handle) {
    if (!mgr || handle.generation == 0 || handle.index >= FLANGE_MAX_FONTS) {
        return NULL;
    }
    const FlangeFontSlot *slot = &mgr->fonts[handle.index];
    if (!slot->occupied || slot->generation != handle.generation) {
        return NULL;
    }
    return slot;
}

static void update_slot_metrics(FlangeFontSlot *slot) {
    float inv_scale = (slot->display_scale > 0.0f) ? (1.0f / slot->display_scale) : 1.0f;
    slot->ascent      = ((float)slot->ft_face->size->metrics.ascender  / 64.0f) * inv_scale;
    slot->descent     = ((float)slot->ft_face->size->metrics.descender / 64.0f) * inv_scale;
    slot->line_height = ((float)slot->ft_face->size->metrics.height    / 64.0f) * inv_scale;
}

static void sync_primary_compat(FlangeFontMgr *mgr) {
    FlangeFontSlot *p = &mgr->fonts[0];
    if (p->occupied) {
        mgr->ft_face       = p->ft_face;
        mgr->hb_font       = p->hb_font;
        mgr->ascent        = p->ascent;
        mgr->descent       = p->descent;
        mgr->line_height   = p->line_height;
        mgr->px_size       = p->px_size;
        mgr->display_scale = p->display_scale;
    } else {
        mgr->ft_face       = NULL;
        mgr->hb_font       = NULL;
        mgr->ascent        = 0.0f;
        mgr->descent       = 0.0f;
        mgr->line_height   = 0.0f;
        mgr->px_size       = 0;
        mgr->display_scale = 1.0f;
    }
}

static FlangeResult open_font_into_slot(FlangeFontMgr *mgr, uint32_t idx,
                                        const char *path, uint32_t px_size,
                                        float display_scale,
                                        const FlangeFontStyle *style,
                                        FlangeHandle *out_handle) {
    FlangeFontSlot *slot = &mgr->fonts[idx];
    uint32_t gen = slot->generation + 1u;
    if (gen == 0) {
        gen = 1u;
    }

    FT_Face face = NULL;
    if (FT_New_Face(mgr->ft_lib, path, 0, &face) != 0) {
        return FLANGE_ERR_PLATFORM_INIT;
    }

    apply_var_weight(mgr->ft_lib, face, style);

    float scale = (display_scale >= 0.25f) ? display_scale : 1.0f;
    uint32_t scaled_px = compute_scaled_px(px_size, scale);
    /* OBRIGATÓRIO: definir tamanho no FreeType ANTES de criar o hb_font_t! */
    if (!select_face_pixel_size(face, scaled_px)) {
        FT_Done_Face(face);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    hb_font_t *hb_font = hb_ft_font_create_referenced(face);
    if (!hb_font) {
        FT_Done_Face(face);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    slot->occupied      = true;
    slot->generation    = gen;
    slot->face_id       = mgr->next_face_id++;
    if (slot->face_id == 0) {
        slot->face_id = mgr->next_face_id++;
    }
    slot->ft_face       = face;
    slot->hb_font       = hb_font;
    slot->mem_data      = NULL;
    slot->px_size       = px_size;
    slot->display_scale = scale;
    update_slot_metrics(slot);

    if (out_handle) {
        out_handle->index = idx;
        out_handle->generation = gen;
    }
    return FLANGE_OK;
}

FlangeResult flange_font_init(FlangeFontMgr *mgr, const char *family, uint32_t px_size) {
    if (!mgr || px_size == 0) {
        return FLANGE_ERR_INVALID_ARG;
    }
    memset(mgr, 0, sizeof(*mgr));
    mgr->display_scale = 1.0f;
    mgr->next_face_id = 0; /* slot 0 receives face_id = 0 for direct atlas compatibility */

    FlangeResult res = flange_atlas_init(&mgr->atlas, FLANGE_ATLAS_SIZE, FLANGE_ATLAS_SIZE);
    if (res != FLANGE_OK) {
        return res;
    }

    char path[512];
    if (!resolve_font_path(family, path, sizeof(path))) {
        fprintf(stderr, "flange: Fontconfig nao encontrou fonte para '%s'\n",
                family ? family : "monospace");
        flange_font_destroy(mgr);
        return FLANGE_ERR_PLATFORM_INIT;
    }
    {
        extern void flange_log_emit(FlangeLogLevel level, const char *msg);
        char msg[576];
        snprintf(msg, sizeof(msg), "flange: Fonte carregada: %s (%upx)", path, px_size);
        flange_log_emit(FLANGE_LOG_LEVEL_INFO, msg);
    }

    if (FT_Init_FreeType(&mgr->ft_lib) != 0) {
        flange_font_destroy(mgr);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    mgr->hb_buf = hb_buffer_create();
    if (!mgr->hb_buf) {
        flange_font_destroy(mgr);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    FlangeHandle primary = {0, 0};
    res = open_font_into_slot(mgr, 0, path, px_size, 1.0f, NULL, &primary);
    if (res != FLANGE_OK) {
        flange_font_destroy(mgr);
        return res;
    }
    /* Slot 0 uses face_id = 0 so legacy flange_atlas_find(glyph_id) hits cleanly */
    mgr->fonts[0].face_id = 0;
    if (mgr->next_face_id < 1) {
        mgr->next_face_id = 1;
    }

    populate_fallback_paths(mgr, family);
    sync_primary_compat(mgr);
    return FLANGE_OK;
}

void flange_font_destroy(FlangeFontMgr *mgr) {
    if (!mgr) {
        return;
    }

    for (uint32_t i = 0; i < FLANGE_MAX_FONTS; i++) {
        FlangeFontSlot *slot = &mgr->fonts[i];
        if (slot->hb_font) {
            hb_font_destroy(slot->hb_font);
            slot->hb_font = NULL;
        }
        if (slot->ft_face) {
            FT_Done_Face(slot->ft_face);
            slot->ft_face = NULL;
        }
        if (slot->mem_data) {
            free(slot->mem_data);
            slot->mem_data = NULL;
        }
        slot->occupied = false;
    }

    for (uint32_t i = 0; i < mgr->fallback_count; i++) {
        FlangeFallbackFace *fb = &mgr->fallbacks[i];
        if (fb->hb_font) {
            hb_font_destroy(fb->hb_font);
            fb->hb_font = NULL;
        }
        if (fb->ft_face) {
            FT_Done_Face(fb->ft_face);
            fb->ft_face = NULL;
        }
    }
    mgr->fallback_count = 0;

    for (uint32_t i = 0; i < mgr->fallback_path_count; i++) {
        free(mgr->fallback_paths[i]);
        mgr->fallback_paths[i] = NULL;
    }
    mgr->fallback_path_count = 0;

    if (mgr->hb_buf) {
        hb_buffer_destroy(mgr->hb_buf);
        mgr->hb_buf = NULL;
    }
    if (mgr->ft_lib) {
        FT_Done_FreeType(mgr->ft_lib);
        mgr->ft_lib = NULL;
    }

    flange_atlas_destroy(&mgr->color_atlas);
    flange_atlas_destroy(&mgr->atlas);
    sync_primary_compat(mgr);
}

FlangeHandle flange_font_primary_handle(const FlangeFontMgr *mgr) {
    FlangeHandle h = {0, 0};
    if (!mgr || !mgr->fonts[0].occupied) {
        return h;
    }
    h.index = 0;
    h.generation = mgr->fonts[0].generation;
    return h;
}

FlangeResult flange_font_load_ex(FlangeFontMgr *mgr, const char *family, uint32_t px_size,
                                 float display_scale, const FlangeFontStyle *style,
                                 FlangeHandle *out_handle) {
    if (!mgr || !mgr->ft_lib || px_size == 0 || !out_handle) {
        return FLANGE_ERR_INVALID_ARG;
    }
    out_handle->index = 0;
    out_handle->generation = 0;

    uint32_t free_idx = FLANGE_MAX_FONTS;
    for (uint32_t i = 0; i < FLANGE_MAX_FONTS; i++) {
        if (!mgr->fonts[i].occupied) {
            free_idx = i;
            break;
        }
    }
    if (free_idx >= FLANGE_MAX_FONTS) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    char path[512];
    if (!resolve_font_path_ex(family, style, path, sizeof(path))) {
        return FLANGE_ERR_PLATFORM_INIT;
    }

    FlangeResult res = open_font_into_slot(mgr, free_idx, path, px_size, display_scale, style, out_handle);
    if (res == FLANGE_OK && free_idx == 0) {
        sync_primary_compat(mgr);
    }
    return res;
}

FlangeResult flange_font_load(FlangeFontMgr *mgr, const char *family, uint32_t px_size,
                              float display_scale, FlangeHandle *out_handle) {
    return flange_font_load_ex(mgr, family, px_size, display_scale, NULL, out_handle);
}

FlangeResult flange_font_load_from_file_ex(FlangeFontMgr *mgr, const char *path, uint32_t px_size,
                                           float display_scale, const FlangeFontStyle *style,
                                           FlangeHandle *out_handle) {
    if (!mgr || !mgr->ft_lib || !path || !path[0] || px_size == 0 || !out_handle) {
        return FLANGE_ERR_INVALID_ARG;
    }
    out_handle->index = 0;
    out_handle->generation = 0;

    uint32_t free_idx = FLANGE_MAX_FONTS;
    for (uint32_t i = 0; i < FLANGE_MAX_FONTS; i++) {
        if (!mgr->fonts[i].occupied) {
            free_idx = i;
            break;
        }
    }
    if (free_idx >= FLANGE_MAX_FONTS) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    FlangeResult res = open_font_into_slot(mgr, free_idx, path, px_size, display_scale, style, out_handle);
    if (res == FLANGE_OK && free_idx == 0) {
        sync_primary_compat(mgr);
    }
    return res;
}

FlangeResult flange_font_load_from_file(FlangeFontMgr *mgr, const char *path, uint32_t px_size,
                                        float display_scale, FlangeHandle *out_handle) {
    return flange_font_load_from_file_ex(mgr, path, px_size, display_scale, NULL, out_handle);
}

FlangeResult flange_font_load_from_memory_ex(FlangeFontMgr *mgr, const uint8_t *data, size_t data_size,
                                             uint32_t px_size, float display_scale,
                                             const FlangeFontStyle *style,
                                             FlangeHandle *out_handle) {
    if (!mgr || !mgr->ft_lib || !data || data_size == 0 || px_size == 0 || !out_handle) {
        return FLANGE_ERR_INVALID_ARG;
    }
    out_handle->index = 0;
    out_handle->generation = 0;

    uint32_t free_idx = FLANGE_MAX_FONTS;
    for (uint32_t i = 0; i < FLANGE_MAX_FONTS; i++) {
        if (!mgr->fonts[i].occupied) {
            free_idx = i;
            break;
        }
    }
    if (free_idx >= FLANGE_MAX_FONTS) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    uint8_t *copy = malloc(data_size);
    if (!copy) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    memcpy(copy, data, data_size);

    FT_Face face = NULL;
    if (FT_New_Memory_Face(mgr->ft_lib, (const FT_Byte *)copy, (FT_Long)data_size, 0, &face) != 0) {
        free(copy);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    apply_var_weight(mgr->ft_lib, face, style);

    float scale = (display_scale >= 0.25f) ? display_scale : 1.0f;
    uint32_t scaled_px = compute_scaled_px(px_size, scale);
    if (!select_face_pixel_size(face, scaled_px)) {
        FT_Done_Face(face);
        free(copy);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    hb_font_t *hb_font = hb_ft_font_create_referenced(face);
    if (!hb_font) {
        FT_Done_Face(face);
        free(copy);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    FlangeFontSlot *slot = &mgr->fonts[free_idx];
    uint32_t gen = slot->generation + 1u;
    if (gen == 0) {
        gen = 1u;
    }

    slot->occupied      = true;
    slot->generation    = gen;
    slot->face_id       = mgr->next_face_id++;
    if (slot->face_id == 0) {
        slot->face_id = mgr->next_face_id++;
    }
    slot->ft_face       = face;
    slot->hb_font       = hb_font;
    slot->mem_data      = copy;
    slot->px_size       = px_size;
    slot->display_scale = scale;
    update_slot_metrics(slot);

    out_handle->index = free_idx;
    out_handle->generation = gen;

    if (free_idx == 0) {
        sync_primary_compat(mgr);
    }
    return FLANGE_OK;
}

FlangeResult flange_font_load_from_memory(FlangeFontMgr *mgr, const uint8_t *data, size_t data_size,
                                          uint32_t px_size, float display_scale,
                                          FlangeHandle *out_handle) {
    return flange_font_load_from_memory_ex(mgr, data, data_size, px_size, display_scale, NULL, out_handle);
}

bool flange_font_slot_has_glyph(const FlangeFontMgr *mgr, FlangeHandle handle,
                                uint32_t codepoint) {
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot || !slot->ft_face) {
        return false;
    }
    return FT_Get_Char_Index(slot->ft_face, (FT_ULong)codepoint) != 0;
}

FlangeResult flange_font_unload(FlangeFontMgr *mgr, FlangeHandle handle) {
    FlangeFontSlot *slot = get_valid_slot(mgr, handle);
    if (!slot) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (slot->hb_font) {
        hb_font_destroy(slot->hb_font);
        slot->hb_font = NULL;
    }
    if (slot->ft_face) {
        FT_Done_Face(slot->ft_face);
        slot->ft_face = NULL;
    }
    if (slot->mem_data) {
        free(slot->mem_data);
        slot->mem_data = NULL;
    }
    slot->occupied = false;
    slot->generation++;
    if (slot->generation == 0) {
        slot->generation = 1;
    }
    if (handle.index == 0) {
        sync_primary_compat(mgr);
    }
    return FLANGE_OK;
}

FlangeResult flange_font_set_scale(FlangeFontMgr *mgr, FlangeHandle handle,
                                   float display_scale) {
    FlangeFontSlot *slot = get_valid_slot(mgr, handle);
    if (!slot || display_scale < 0.25f) {
        return FLANGE_ERR_INVALID_ARG;
    }
    uint32_t scaled_px = compute_scaled_px(slot->px_size, display_scale);
    if (FT_Set_Pixel_Sizes(slot->ft_face, 0, scaled_px) != 0) {
        return FLANGE_ERR_PLATFORM_INIT;
    }
    hb_ft_font_changed(slot->hb_font);
    if (slot->display_scale != display_scale) {
        flange_atlas_invalidate_face(&mgr->atlas, slot->face_id);
        if (mgr->color_atlas.pixels) {
            flange_atlas_invalidate_face(&mgr->color_atlas, slot->face_id);
        }
    }
    slot->display_scale = display_scale;
    update_slot_metrics(slot);
    if (handle.index == 0) {
        sync_primary_compat(mgr);
    }
    return FLANGE_OK;
}

bool flange_font_get_metrics(const FlangeFontMgr *mgr, FlangeHandle handle,
                             float *out_ascent, float *out_descent,
                             float *out_line_height) {
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot) {
        return false;
    }
    if (out_ascent)      *out_ascent      = slot->ascent;
    if (out_descent)     *out_descent     = slot->descent;
    if (out_line_height) *out_line_height = slot->line_height;
    return true;
}

static uint32_t decode_utf8(const char *s, size_t len, uint32_t *out_cp) {
    const uint8_t *p = (const uint8_t *)s;
    if (len == 0) {
        *out_cp = 0;
        return 0;
    }
    if (p[0] < 0x80u) {
        *out_cp = p[0];
        return 1;
    }
    if ((p[0] & 0xE0u) == 0xC0u && len >= 2 && (p[1] & 0xC0u) == 0x80u) {
        *out_cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu);
        return 2;
    }
    if ((p[0] & 0xF0u) == 0xE0u && len >= 3 &&
        (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u) {
        *out_cp = ((uint32_t)(p[0] & 0x0Fu) << 12) |
                  ((uint32_t)(p[1] & 0x3Fu) << 6)  |
                  (uint32_t)(p[2] & 0x3Fu);
        return 3;
    }
    if ((p[0] & 0xF8u) == 0xF0u && len >= 4 &&
        (p[1] & 0xC0u) == 0x80u && (p[2] & 0xC0u) == 0x80u && (p[3] & 0xC0u) == 0x80u) {
        *out_cp = ((uint32_t)(p[0] & 0x07u) << 18) |
                  ((uint32_t)(p[1] & 0x3Fu) << 12) |
                  ((uint32_t)(p[2] & 0x3Fu) << 6)  |
                  (uint32_t)(p[3] & 0x3Fu);
        return 4;
    }
    *out_cp = 0xFFFDu;
    return 1;
}

static bool get_or_open_fallback(FlangeFontMgr *mgr, const char *path,
                                 uint32_t px_size, float display_scale,
                                 FT_Face *out_face, hb_font_t **out_hb,
                                 uint32_t *out_face_id) {
    uint32_t scaled_px = compute_scaled_px(px_size, display_scale);

    FlangeFallbackFace *same_path = NULL;
    for (uint32_t i = 0; i < mgr->fallback_count; i++) {
        FlangeFallbackFace *fb = &mgr->fallbacks[i];
        if (strcmp(fb->path, path) == 0) {
            if (fb->px_size == px_size && fb->display_scale == display_scale) {
                *out_face = fb->ft_face;
                *out_hb = fb->hb_font;
                *out_face_id = fb->face_id;
                return true;
            }
            if (!same_path) {
                same_path = fb;
            }
        }
    }

    if (mgr->fallback_count >= FLANGE_MAX_FALLBACK_FACES) {
        if (same_path && select_face_pixel_size(same_path->ft_face, scaled_px)) {
            hb_ft_font_changed(same_path->hb_font);
            flange_atlas_invalidate_face(&mgr->atlas, same_path->face_id);
            if (mgr->color_atlas.pixels) {
                flange_atlas_invalidate_face(&mgr->color_atlas, same_path->face_id);
            }
            same_path->px_size = px_size;
            same_path->display_scale = display_scale;
            *out_face = same_path->ft_face;
            *out_hb = same_path->hb_font;
            *out_face_id = same_path->face_id;
            return true;
        }
        return false;
    }

    FT_Face face = NULL;
    if (FT_New_Face(mgr->ft_lib, path, 0, &face) != 0) {
        return false;
    }
    if (!select_face_pixel_size(face, scaled_px)) {
        FT_Done_Face(face);
        return false;
    }
    hb_font_t *hb = hb_ft_font_create_referenced(face);
    if (!hb) {
        FT_Done_Face(face);
        return false;
    }

    FlangeFallbackFace *fb = &mgr->fallbacks[mgr->fallback_count++];
    fb->ft_face = face;
    fb->hb_font = hb;
    fb->px_size = px_size;
    fb->display_scale = display_scale;
    fb->face_id = mgr->next_face_id++;
    if (fb->face_id == 0) {
        fb->face_id = mgr->next_face_id++;
    }
    snprintf(fb->path, sizeof(fb->path), "%s", path);

    *out_face = fb->ft_face;
    *out_hb = fb->hb_font;
    *out_face_id = fb->face_id;
    return true;
}

static void resolve_face_for_cp(FlangeFontMgr *mgr, const FlangeFontSlot *primary,
                                uint32_t cp,
                                FT_Face *out_face, hb_font_t **out_hb,
                                uint32_t *out_face_id) {
    if (FT_Get_Char_Index(primary->ft_face, cp) != 0) {
        *out_face = primary->ft_face;
        *out_hb = primary->hb_font;
        *out_face_id = primary->face_id;
        return;
    }

    for (uint32_t i = 0; i < mgr->fallback_path_count; i++) {
        FT_Face fb_face = NULL;
        hb_font_t *fb_hb = NULL;
        uint32_t fb_id = 0;
        if (!get_or_open_fallback(mgr, mgr->fallback_paths[i],
                                  primary->px_size, primary->display_scale,
                                  &fb_face, &fb_hb, &fb_id)) {
            continue;
        }
        if (FT_Get_Char_Index(fb_face, cp) != 0) {
            *out_face = fb_face;
            *out_hb = fb_hb;
            *out_face_id = fb_id;
            return;
        }
    }

    *out_face = primary->ft_face;
    *out_hb = primary->hb_font;
    *out_face_id = primary->face_id;
}

static bool ensure_color_atlas(FlangeFontMgr *mgr) {
    if (mgr->color_atlas.pixels) {
        return true;
    }
    return flange_atlas_init_rgba(&mgr->color_atlas,
                                  FLANGE_COLOR_ATLAS_SIZE,
                                  FLANGE_COLOR_ATLAS_SIZE) == FLANGE_OK;
}

static const FlangeAtlasGlyph *rasterize_and_insert_color(FlangeFontMgr *mgr,
                                                          FT_Face face, uint32_t face_id,
                                                          uint32_t gid, uint64_t frame) {
    if (!ensure_color_atlas(mgr)) {
        return NULL;
    }
    const FlangeAtlasGlyph *g = flange_atlas_find_subpixel(&mgr->color_atlas, face_id, gid, 0, frame);
    if (g) {
        return g;
    }
    if (FT_Load_Glyph(face, gid, FT_LOAD_RENDER | FT_LOAD_COLOR) != 0) {
        return NULL;
    }
    FT_GlyphSlot slot = face->glyph;
    if (slot->bitmap.width == 0 || slot->bitmap.rows == 0) {
        return NULL;
    }

    uint32_t w = slot->bitmap.width;
    uint32_t h = slot->bitmap.rows;

    if (slot->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA) {
        size_t rgba_bytes = (size_t)w * (size_t)h * 4u;
        uint8_t *rgba = malloc(rgba_bytes);
        if (!rgba) {
            return NULL;
        }
        int32_t pitch = slot->bitmap.pitch;
        for (uint32_t row = 0; row < h; row++) {
            const uint8_t *src = (pitch >= 0)
                ? (slot->bitmap.buffer + (size_t)row * (size_t)pitch)
                : (slot->bitmap.buffer + (size_t)(h - 1u - row) * (size_t)(-pitch));
            uint8_t *dst = rgba + (size_t)row * (size_t)w * 4u;
            for (uint32_t col = 0; col < w; col++) {
                /* FreeType BGRA is premultiplied; swap B and R -> premultiplied RGBA */
                dst[col * 4u + 0u] = src[col * 4u + 2u];
                dst[col * 4u + 1u] = src[col * 4u + 1u];
                dst[col * 4u + 2u] = src[col * 4u + 0u];
                dst[col * 4u + 3u] = src[col * 4u + 3u];
            }
        }
        g = flange_atlas_insert_subpixel(&mgr->color_atlas, face_id, gid, 0,
                                         rgba, w, h, (int32_t)(w * 4u),
                                         (int16_t)slot->bitmap_left,
                                         (int16_t)slot->bitmap_top,
                                         frame);
        free(rgba);
        return g;
    }

    return NULL;
}

static const FlangeAtlasGlyph *rasterize_and_insert_mono(FlangeFontMgr *mgr,
                                                         FT_Face face, uint32_t face_id,
                                                         uint32_t gid, uint8_t bin,
                                                         uint64_t frame) {
    const FlangeAtlasGlyph *g = flange_atlas_find_subpixel(&mgr->atlas, face_id, gid, bin, frame);
    if (g) {
        return g;
    }

    if (bin == 0) {
        if (FT_Load_Glyph(face, gid, FT_LOAD_RENDER) != 0) {
            return NULL;
        }
    } else {
        if (FT_Load_Glyph(face, gid, FT_LOAD_NO_BITMAP) != 0) {
            return NULL;
        }
        FT_GlyphSlot slot = face->glyph;
        if (slot->format == FT_GLYPH_FORMAT_OUTLINE) {
            /* Shift horizontal outline by bin * 0.25 px (16 in 26.6 fixed point) */
            FT_Outline_Translate(&slot->outline, (FT_Pos)bin * 16, 0);
        }
        if (FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL) != 0) {
            return NULL;
        }
    }

    FT_GlyphSlot slot = face->glyph;
    if (slot->bitmap.width == 0 || slot->bitmap.rows == 0) {
        return NULL;
    }

    return flange_atlas_insert_subpixel(&mgr->atlas, face_id, gid, bin,
                                        slot->bitmap.buffer,
                                        slot->bitmap.width, slot->bitmap.rows,
                                        slot->bitmap.pitch,
                                        (int16_t)slot->bitmap_left,
                                        (int16_t)slot->bitmap_top,
                                        frame);
}

static uint32_t shape_run(FlangeFontMgr *mgr, FT_Face face, hb_font_t *hb_font,
                          uint32_t face_id, uint32_t scaled_px, float inv_scale,
                          const char *utf8, size_t byte_len,
                          float *io_pen_x, float baseline_y, float letter_spacing,
                          uint64_t frame, FlangeShapedGlyph *out_glyphs, uint32_t max_glyphs,
                          uint32_t emitted) {
    hb_buffer_clear_contents(mgr->hb_buf);
    hb_buffer_add_utf8(mgr->hb_buf, utf8, (int)byte_len, 0, (int)byte_len);
    hb_buffer_guess_segment_properties(mgr->hb_buf);
    hb_shape(hb_font, mgr->hb_buf, NULL, 0);

    unsigned int count = 0;
    hb_glyph_info_t     *infos = hb_buffer_get_glyph_infos(mgr->hb_buf, &count);
    hb_glyph_position_t *pos   = hb_buffer_get_glyph_positions(mgr->hb_buf, &count);

    float pen_x = *io_pen_x;
    bool face_has_color = FT_HAS_COLOR(face) != 0;
    float color_strike_scale = 1.0f;
    if (face_has_color && face->size && face->size->metrics.y_ppem > 0) {
        float ppem = (float)face->size->metrics.y_ppem;
        float target = (float)scaled_px;
        if (target > 0.0f && fabsf(target - ppem) > 0.5f) {
            color_strike_scale = target / ppem;
            if (color_strike_scale < 0.05f) color_strike_scale = 0.05f;
            if (color_strike_scale > 8.0f)  color_strike_scale = 8.0f;
        }
    }
    float run_inv_scale = inv_scale * (face_has_color ? color_strike_scale : 1.0f);

    for (unsigned int i = 0; i < count; i++) {
        uint32_t gid = infos[i].codepoint;
        float eff_scale = inv_scale;
        float x_off = ((float)pos[i].x_offset / 64.0f) * run_inv_scale;
        float y_off = ((float)pos[i].y_offset / 64.0f) * run_inv_scale;

        if (out_glyphs && emitted < max_glyphs) {
            const FlangeAtlasGlyph *g = NULL;
            const FlangeGlyphAtlas *target_atlas = &mgr->atlas;
            bool is_color = false;
            float draw_x = pen_x + x_off;

            if (face_has_color) {
                g = rasterize_and_insert_color(mgr, face, face_id, gid, frame);
                if (g) {
                    target_atlas = &mgr->color_atlas;
                    is_color = true;
                    eff_scale = run_inv_scale;
                }
            }

            if (!g) {
                float exact_x = pen_x + x_off;
                float floor_x = floorf(exact_x);
                float frac = exact_x - floor_x;
                uint8_t bin = (uint8_t)((int)(frac * (float)FLANGE_SUBPIXEL_BINS) &
                                        (FLANGE_SUBPIXEL_BINS - 1));
                g = rasterize_and_insert_mono(mgr, face, face_id, gid, bin, frame);
                if (g) {
                    draw_x = floor_x;
                }
            }

            if (g) {
                float inv_w = 1.0f / (float)target_atlas->width;
                float inv_h = 1.0f / (float)target_atlas->height;
                float bx    = (float)g->bearing_x * eff_scale;
                float by    = (float)g->bearing_y * eff_scale;

                out_glyphs[emitted++] = (FlangeShapedGlyph){
                    .x        = draw_x + bx,
                    .y        = baseline_y - y_off - by,
                    .w        = (float)g->w * eff_scale,
                    .h        = (float)g->h * eff_scale,
                    .u0       = (float)g->x * inv_w,
                    .v0       = (float)g->y * inv_h,
                    .u1       = (float)(g->x + g->w) * inv_w,
                    .v1       = (float)(g->y + g->h) * inv_h,
                    .is_color = is_color,
                };
            }
        }

        /* Sempre avança a caneta (mesmo para espaços sem bitmap) */
        pen_x += ((float)pos[i].x_advance / 64.0f) * run_inv_scale;
        if (letter_spacing != 0.0f && (i + 1 == count || infos[i + 1].cluster != infos[i].cluster)) {
            pen_x += letter_spacing;
        }
    }

    *io_pen_x = pen_x;
    return emitted;
}

static uint32_t shape_slice(FlangeFontMgr *mgr, const FlangeFontSlot *slot,
                            const char *utf8, size_t total_len,
                            float start_x, float baseline_y, float letter_spacing,
                            uint64_t frame, FlangeShapedGlyph *out_glyphs, uint32_t max_glyphs,
                            float *out_advance_x) {
    float inv_scale = (slot->display_scale > 0.0f) ? (1.0f / slot->display_scale) : 1.0f;
    uint32_t scaled_px = compute_scaled_px(slot->px_size, slot->display_scale);
    float pen_x = start_x;
    uint32_t emitted = 0;

    if (total_len == 0) {
        if (out_advance_x) *out_advance_x = 0.0f;
        return 0;
    }

    size_t run_start = 0;
    size_t offset = 0;
    FT_Face    cur_face = NULL;
    hb_font_t *cur_hb   = NULL;
    uint32_t   cur_id   = 0;

    while (offset < total_len) {
        uint32_t cp = 0;
        uint32_t step = decode_utf8(utf8 + offset, total_len - offset, &cp);
        if (step == 0) {
            break;
        }

        FT_Face    next_face = NULL;
        hb_font_t *next_hb   = NULL;
        uint32_t   next_id   = 0;
        resolve_face_for_cp(mgr, slot, cp, &next_face, &next_hb, &next_id);

        if (cur_face == NULL) {
            cur_face = next_face;
            cur_hb   = next_hb;
            cur_id   = next_id;
            run_start = offset;
        } else if (next_id != cur_id) {
            emitted = shape_run(mgr, cur_face, cur_hb, cur_id, scaled_px, inv_scale,
                                utf8 + run_start, offset - run_start,
                                &pen_x, baseline_y, letter_spacing, frame,
                                out_glyphs, max_glyphs, emitted);
            cur_face = next_face;
            cur_hb   = next_hb;
            cur_id   = next_id;
            run_start = offset;
        }

        offset += step;
    }

    if (cur_face != NULL && total_len > run_start) {
        emitted = shape_run(mgr, cur_face, cur_hb, cur_id, scaled_px, inv_scale,
                            utf8 + run_start, total_len - run_start,
                            &pen_x, baseline_y, letter_spacing, frame,
                            out_glyphs, max_glyphs, emitted);
    }

    if (out_advance_x) {
        *out_advance_x = pen_x - start_x;
    }
    return emitted;
}

uint32_t flange_font_shape_utf8_handle_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                          const char *utf8, float start_x, float baseline_y,
                                          float letter_spacing, uint64_t frame,
                                          FlangeShapedGlyph *out_glyphs, uint32_t max_glyphs) {
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot || !utf8 || !out_glyphs || max_glyphs == 0) {
        return 0;
    }
    return shape_slice(mgr, slot, utf8, strlen(utf8),
                       start_x, baseline_y, letter_spacing, frame,
                       out_glyphs, max_glyphs, NULL);
}

uint32_t flange_font_shape_utf8_handle(FlangeFontMgr *mgr, FlangeHandle handle,
                                       const char *utf8, float start_x, float baseline_y,
                                       uint64_t frame, FlangeShapedGlyph *out_glyphs,
                                       uint32_t max_glyphs) {
    return flange_font_shape_utf8_handle_ex(mgr, handle, utf8, start_x, baseline_y,
                                            0.0f, frame, out_glyphs, max_glyphs);
}

uint32_t flange_font_shape_utf8(FlangeFontMgr *mgr, const char *utf8,
                                float start_x, float baseline_y, uint64_t frame,
                                FlangeShapedGlyph *out_glyphs, uint32_t max_glyphs) {
    if (!mgr || !utf8 || !out_glyphs || max_glyphs == 0) {
        return 0;
    }
    return flange_font_shape_utf8_handle(mgr, flange_font_primary_handle(mgr),
                                         utf8, start_x, baseline_y, frame,
                                         out_glyphs, max_glyphs);
}

static bool measure_slice(FlangeFontMgr *mgr, const FlangeFontSlot *slot,
                          const char *utf8, size_t len, float letter_spacing, float *out_w) {
    if (!slot || !out_w) {
        return false;
    }
    float adv = 0.0f;
    shape_slice(mgr, slot, utf8, len, 0.0f, 0.0f, letter_spacing, 0, NULL, 0, &adv);
    *out_w = adv;
    return true;
}

bool flange_font_measure_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                 const char *utf8, float letter_spacing,
                                 float *out_width, float *out_height) {
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot || !utf8) {
        return false;
    }
    float w = 0.0f;
    measure_slice(mgr, slot, utf8, strlen(utf8), letter_spacing, &w);
    if (out_width)  *out_width  = w;
    if (out_height) *out_height = slot->line_height;
    return true;
}

bool flange_font_measure_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                              const char *utf8,
                              float *out_width, float *out_height) {
    return flange_font_measure_utf8_ex(mgr, handle, utf8, 0.0f, out_width, out_height);
}

static bool walk_clusters_in_run(FlangeFontMgr *mgr, hb_font_t *hb_font, float inv_scale,
                                 const char *run_ptr, size_t run_len, size_t run_start_byte,
                                 float letter_spacing, float *io_pen_x,
                                 bool is_hit_test, float target_x, uint32_t target_byte,
                                 uint32_t *out_byte, float *out_x) {
    hb_buffer_clear_contents(mgr->hb_buf);
    hb_buffer_add_utf8(mgr->hb_buf, run_ptr, (int)run_len, 0, (int)run_len);
    hb_buffer_guess_segment_properties(mgr->hb_buf);
    hb_shape(hb_font, mgr->hb_buf, NULL, 0);

    unsigned int count = 0;
    hb_glyph_info_t     *infos = hb_buffer_get_glyph_infos(mgr->hb_buf, &count);
    hb_glyph_position_t *pos   = hb_buffer_get_glyph_positions(mgr->hb_buf, &count);

    float pen_x = *io_pen_x;
    unsigned int i = 0;
    while (i < count) {
        uint32_t cluster_rel = infos[i].cluster;
        uint32_t cluster_start = (uint32_t)(run_start_byte + cluster_rel);
        float cluster_adv = 0.0f;

        unsigned int j = i;
        while (j < count && infos[j].cluster == cluster_rel) {
            cluster_adv += ((float)pos[j].x_advance / 64.0f) * inv_scale;
            j++;
        }
        cluster_adv += letter_spacing;

        uint32_t cluster_end = (j < count)
            ? (uint32_t)(run_start_byte + infos[j].cluster)
            : (uint32_t)(run_start_byte + run_len);

        float cx0 = pen_x;
        float cx1 = pen_x + cluster_adv;

        if (is_hit_test) {
            if (target_x < cx1) {
                float mid = (cx0 + cx1) * 0.5f;
                *out_byte = (target_x < mid) ? cluster_start : cluster_end;
                *io_pen_x = cx1;
                return true;
            }
        } else {
            if (target_byte <= cluster_start) {
                *out_x = cx0;
                *io_pen_x = cx1;
                return true;
            }
            if (target_byte < cluster_end) {
                /* Dentro de ligadura/cluster multi-byte: interpolação linear */
                float t = (float)(target_byte - cluster_start) /
                          (float)(cluster_end - cluster_start);
                *out_x = cx0 + t * cluster_adv;
                *io_pen_x = cx1;
                return true;
            }
        }

        pen_x = cx1;
        i = j;
    }

    *io_pen_x = pen_x;
    return false;
}

static void walk_clusters_utf8(FlangeFontMgr *mgr, const FlangeFontSlot *slot,
                               const char *utf8, size_t total_len, float letter_spacing,
                               bool is_hit_test, float target_x, uint32_t target_byte,
                               uint32_t *out_byte, float *out_x) {
    float inv_scale = (slot->display_scale > 0.0f) ? (1.0f / slot->display_scale) : 1.0f;
    float pen_x = 0.0f;

    size_t run_start = 0;
    size_t offset = 0;
    FT_Face    cur_face = NULL;
    hb_font_t *cur_hb   = NULL;
    uint32_t   cur_id   = 0;

    while (offset < total_len) {
        uint32_t cp = 0;
        uint32_t step = decode_utf8(utf8 + offset, total_len - offset, &cp);
        if (step == 0) {
            break;
        }

        FT_Face    next_face = NULL;
        hb_font_t *next_hb   = NULL;
        uint32_t   next_id   = 0;
        resolve_face_for_cp(mgr, slot, cp, &next_face, &next_hb, &next_id);

        if (cur_face == NULL) {
            cur_face = next_face;
            cur_hb   = next_hb;
            cur_id   = next_id;
            run_start = offset;
        } else if (next_id != cur_id) {
            if (walk_clusters_in_run(mgr, cur_hb, inv_scale,
                                     utf8 + run_start, offset - run_start, run_start,
                                     letter_spacing, &pen_x, is_hit_test, target_x, target_byte,
                                     out_byte, out_x)) {
                return;
            }
            cur_face = next_face;
            cur_hb   = next_hb;
            cur_id   = next_id;
            run_start = offset;
        }

        offset += step;
    }

    if (cur_face != NULL && total_len > run_start) {
        if (walk_clusters_in_run(mgr, cur_hb, inv_scale,
                                 utf8 + run_start, total_len - run_start, run_start,
                                 letter_spacing, &pen_x, is_hit_test, target_x, target_byte,
                                 out_byte, out_x)) {
            return;
        }
    }

    if (is_hit_test) {
        *out_byte = (uint32_t)total_len;
    } else {
        *out_x = pen_x;
    }
}

uint32_t flange_font_hit_test_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                      const char *utf8, float target_x,
                                      float letter_spacing) {
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot || !utf8) {
        return 0;
    }
    size_t len = strlen(utf8);
    if (len == 0 || target_x <= 0.0f) {
        return 0;
    }
    uint32_t result_byte = (uint32_t)len;
    float dummy_x = 0.0f;
    walk_clusters_utf8(mgr, slot, utf8, len, letter_spacing, true, target_x, 0, &result_byte, &dummy_x);
    return result_byte;
}

uint32_t flange_font_hit_test_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                   const char *utf8, float target_x) {
    return flange_font_hit_test_utf8_ex(mgr, handle, utf8, target_x, 0.0f);
}

float flange_font_cursor_x_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                     const char *utf8, uint32_t byte_offset,
                                     float letter_spacing) {
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot || !utf8 || byte_offset == 0) {
        return 0.0f;
    }
    size_t len = strlen(utf8);
    if (len == 0) {
        return 0.0f;
    }
    if (byte_offset > (uint32_t)len) {
        byte_offset = (uint32_t)len;
    }
    uint32_t dummy_byte = 0;
    float result_x = 0.0f;
    walk_clusters_utf8(mgr, slot, utf8, len, letter_spacing, false, 0.0f, byte_offset, &dummy_byte, &result_x);
    return result_x;
}

float flange_font_cursor_x_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                  const char *utf8, uint32_t byte_offset) {
    return flange_font_cursor_x_utf8_ex(mgr, handle, utf8, byte_offset, 0.0f);
}

static bool is_ascii_space(char c) {
    return c == ' ' || c == '\t';
}

uint32_t flange_font_wrap_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                  const char *utf8, float max_width,
                                  float letter_spacing,
                                  FlangeTextLine *out_lines, uint32_t max_lines) {
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot || !utf8 || !out_lines || max_lines == 0) {
        return 0;
    }

    size_t len = strlen(utf8);
    if (len == 0) {
        return 0;
    }

    uint32_t lines = 0;
    size_t line_start = 0;

    while (line_start < len && lines < max_lines) {
        size_t pos = line_start;
        size_t last_break_end = 0;
        size_t last_break_pos = 0;
        bool has_break = false;
        bool hit_newline = false;

        while (pos < len) {
            if (utf8[pos] == '\n') {
                hit_newline = true;
                break;
            }
            uint32_t cp = 0;
            uint32_t step = decode_utf8(utf8 + pos, len - pos, &cp);
            if (step == 0) {
                break;
            }
            if (is_ascii_space(utf8[pos])) {
                last_break_end = pos;
                last_break_pos = pos + step;
                has_break = true;
            }

            if (max_width > 0.0f) {
                float w = 0.0f;
                measure_slice(mgr, slot, utf8 + line_start, (pos + step) - line_start, letter_spacing, &w);
                if (w > max_width && (pos > line_start)) {
                    if (has_break && last_break_end > line_start) {
                        float lw = 0.0f;
                        measure_slice(mgr, slot, utf8 + line_start,
                                      last_break_end - line_start, letter_spacing, &lw);
                        out_lines[lines++] = (FlangeTextLine){
                            .byte_offset = (uint32_t)line_start,
                            .byte_len    = (uint32_t)(last_break_end - line_start),
                            .width       = lw,
                        };
                        line_start = last_break_pos;
                    } else {
                        float lw = 0.0f;
                        measure_slice(mgr, slot, utf8 + line_start, pos - line_start, letter_spacing, &lw);
                        out_lines[lines++] = (FlangeTextLine){
                            .byte_offset = (uint32_t)line_start,
                            .byte_len    = (uint32_t)(pos - line_start),
                            .width       = lw,
                        };
                        line_start = pos;
                    }
                    goto next_line;
                }
            }

            pos += step;
        }

        {
            float lw = 0.0f;
            size_t end = pos;
            measure_slice(mgr, slot, utf8 + line_start, end - line_start, letter_spacing, &lw);
            out_lines[lines++] = (FlangeTextLine){
                .byte_offset = (uint32_t)line_start,
                .byte_len    = (uint32_t)(end - line_start),
                .width       = lw,
            };
            line_start = hit_newline ? (pos + 1) : end;
        }

    next_line:
        continue;
    }

    return lines;
}

uint32_t flange_font_wrap_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                               const char *utf8, float max_width,
                               FlangeTextLine *out_lines, uint32_t max_lines) {
    return flange_font_wrap_utf8_ex(mgr, handle, utf8, max_width, 0.0f, out_lines, max_lines);
}

uint32_t flange_font_shape_multiline_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                          const char *utf8, float start_x,
                                          float first_baseline_y, float max_width,
                                          float letter_spacing, float line_height,
                                          uint64_t frame,
                                          FlangeShapedGlyph *out_glyphs,
                                          uint32_t max_glyphs,
                                          float *out_total_height) {
    if (out_total_height) {
        *out_total_height = 0.0f;
    }
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot || !utf8 || !out_glyphs || max_glyphs == 0) {
        return 0;
    }

    FlangeTextLine lines[256];
    uint32_t line_count = flange_font_wrap_utf8_ex(mgr, handle, utf8, max_width,
                                                   letter_spacing, lines, 256u);
    float eff_lh = (line_height > 0.0f) ? line_height : slot->line_height;
    uint32_t emitted = 0;

    for (uint32_t i = 0; i < line_count && emitted < max_glyphs; i++) {
        float baseline_y = first_baseline_y + (float)i * eff_lh;
        uint32_t n = shape_slice(mgr, slot,
                                 utf8 + lines[i].byte_offset,
                                 lines[i].byte_len,
                                 start_x, baseline_y, letter_spacing, frame,
                                 out_glyphs + emitted, max_glyphs - emitted,
                                 NULL);
        emitted += n;
    }

    if (out_total_height) {
        *out_total_height = (float)line_count * eff_lh;
    }
    return emitted;
}

uint32_t flange_font_ellipsize_utf8_ex(FlangeFontMgr *mgr, FlangeHandle handle,
                                       const char *utf8, float max_width,
                                       float letter_spacing,
                                       char *out_buf, uint32_t out_cap) {
    const FlangeFontSlot *slot = get_valid_slot_const(mgr, handle);
    if (!slot || !utf8 || !out_buf || out_cap == 0) {
        return 0;
    }

    size_t len = strlen(utf8);
    float full_w = 0.0f;
    measure_slice(mgr, slot, utf8, len, letter_spacing, &full_w);

    if (max_width <= 0.0f || full_w <= max_width) {
        size_t copy = (len < (size_t)(out_cap - 1)) ? len : (size_t)(out_cap - 1);
        memcpy(out_buf, utf8, copy);
        out_buf[copy] = '\0';
        return (uint32_t)copy;
    }

    static const char ELLIPSIS[] = "...";
    const size_t ell_len = 3;
    float ell_w = 0.0f;
    measure_slice(mgr, slot, ELLIPSIS, ell_len, letter_spacing, &ell_w);

    if (out_cap <= ell_len) {
        out_buf[0] = '\0';
        return 0;
    }

    if (ell_w >= max_width) {
        memcpy(out_buf, ELLIPSIS, ell_len);
        out_buf[ell_len] = '\0';
        return (uint32_t)ell_len;
    }

    size_t best = 0;
    size_t pos = 0;
    size_t max_prefix = (size_t)(out_cap - 1) - ell_len;
    while (pos < len) {
        uint32_t cp = 0;
        uint32_t step = decode_utf8(utf8 + pos, len - pos, &cp);
        if (step == 0 || pos + step > max_prefix) {
            break;
        }
        float w = 0.0f;
        measure_slice(mgr, slot, utf8, pos + step, letter_spacing, &w);
        if (w + ell_w <= max_width) {
            best = pos + step;
            pos += step;
        } else {
            break;
        }
    }

    if (best > 0) {
        memcpy(out_buf, utf8, best);
    }
    memcpy(out_buf + best, ELLIPSIS, ell_len);
    out_buf[best + ell_len] = '\0';
    return (uint32_t)(best + ell_len);
}

uint32_t flange_font_ellipsize_utf8(FlangeFontMgr *mgr, FlangeHandle handle,
                                    const char *utf8, float max_width,
                                    char *out_buf, uint32_t out_cap) {
    return flange_font_ellipsize_utf8_ex(mgr, handle, utf8, max_width, 0.0f, out_buf, out_cap);
}
