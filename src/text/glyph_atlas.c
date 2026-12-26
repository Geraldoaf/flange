#include "text_internal.h"
#include <stdlib.h>
#include <string.h>

static uint32_t hash_glyph_key(uint32_t face_id, uint32_t glyph_id, uint8_t subpixel_bin) {
    uint32_t h = glyph_id * 2654435761u;
    h ^= face_id * 2246822519u;
    h ^= (uint32_t)subpixel_bin * 3266489917u;
    h ^= h >> 16;
    return h % FLANGE_ATLAS_CAP;
}

void flange_atlas_mark_dirty_rect(FlangeGlyphAtlas *atlas,
                                  uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    if (!atlas || w == 0 || h == 0) {
        return;
    }
    if (x >= atlas->width || y >= atlas->height) {
        return;
    }
    uint32_t x1 = (x + w > atlas->width) ? atlas->width : (x + w);
    uint32_t y1 = (y + h > atlas->height) ? atlas->height : (y + h);
    if (x1 <= x || y1 <= y) {
        return;
    }

    if (!atlas->dirty || atlas->dirty_x1 <= atlas->dirty_x0 ||
        atlas->dirty_y1 <= atlas->dirty_y0) {
        atlas->dirty_x0 = x;
        atlas->dirty_y0 = y;
        atlas->dirty_x1 = x1;
        atlas->dirty_y1 = y1;
    } else {
        if (x < atlas->dirty_x0) atlas->dirty_x0 = x;
        if (y < atlas->dirty_y0) atlas->dirty_y0 = y;
        if (x1 > atlas->dirty_x1) atlas->dirty_x1 = x1;
        if (y1 > atlas->dirty_y1) atlas->dirty_y1 = y1;
    }
    atlas->dirty = true;
}

void flange_atlas_clear_dirty(FlangeGlyphAtlas *atlas) {
    if (!atlas) {
        return;
    }
    atlas->dirty = false;
    atlas->dirty_x0 = 0;
    atlas->dirty_y0 = 0;
    atlas->dirty_x1 = 0;
    atlas->dirty_y1 = 0;
}

bool flange_atlas_get_dirty_rect(const FlangeGlyphAtlas *atlas,
                                 uint32_t *out_x, uint32_t *out_y,
                                 uint32_t *out_w, uint32_t *out_h) {
    if (!atlas || !atlas->dirty ||
        atlas->dirty_x1 <= atlas->dirty_x0 ||
        atlas->dirty_y1 <= atlas->dirty_y0) {
        return false;
    }
    if (out_x) *out_x = atlas->dirty_x0;
    if (out_y) *out_y = atlas->dirty_y0;
    if (out_w) *out_w = atlas->dirty_x1 - atlas->dirty_x0;
    if (out_h) *out_h = atlas->dirty_y1 - atlas->dirty_y0;
    return true;
}

static FlangeResult atlas_init_bpp(FlangeGlyphAtlas *atlas, uint32_t w, uint32_t h,
                                   uint32_t bpp) {
    if (!atlas || w == 0 || h == 0 || (bpp != 1 && bpp != 4)) {
        return FLANGE_ERR_INVALID_ARG;
    }

    memset(atlas, 0, sizeof(*atlas));
    atlas->pixels = calloc((size_t)w * (size_t)h * (size_t)bpp, 1);
    if (!atlas->pixels) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    atlas->width = w;
    atlas->height = h;
    atlas->bpp = bpp;
    atlas->cursor_x = 1; /* margem de 1px na borda do atlas */
    atlas->cursor_y = 1;
    atlas->row_h = 0;
    atlas->evict_age = FLANGE_DEFAULT_EVICT_AGE;
    flange_atlas_mark_dirty_rect(atlas, 0, 0, w, h);
    return FLANGE_OK;
}

FlangeResult flange_atlas_init(FlangeGlyphAtlas *atlas, uint32_t w, uint32_t h) {
    return atlas_init_bpp(atlas, w, h, 1);
}

FlangeResult flange_atlas_init_rgba(FlangeGlyphAtlas *atlas, uint32_t w, uint32_t h) {
    return atlas_init_bpp(atlas, w, h, 4);
}

void flange_atlas_destroy(FlangeGlyphAtlas *atlas) {
    if (!atlas) {
        return;
    }
    free(atlas->pixels);
    memset(atlas, 0, sizeof(*atlas));
}

void flange_atlas_reset(FlangeGlyphAtlas *atlas) {
    if (!atlas || !atlas->pixels) {
        return;
    }
    size_t bpp = (atlas->bpp > 0) ? (size_t)atlas->bpp : 1u;
    memset(atlas->pixels, 0, (size_t)atlas->width * (size_t)atlas->height * bpp);
    memset(atlas->entries, 0, sizeof(atlas->entries));
    atlas->cursor_x = 1;
    atlas->cursor_y = 1;
    atlas->row_h = 0;
    flange_atlas_mark_dirty_rect(atlas, 0, 0, atlas->width, atlas->height);
}

uint32_t flange_atlas_evict_stale(FlangeGlyphAtlas *atlas,
                                  uint64_t current_frame, uint64_t max_age) {
    if (!atlas || !atlas->pixels || max_age == 0) {
        return 0;
    }

    size_t bpp = (atlas->bpp > 0) ? (size_t)atlas->bpp : 1u;
    uint32_t evicted = 0;
    for (uint32_t i = 0; i < FLANGE_ATLAS_CAP; i++) {
        FlangeAtlasGlyph *e = &atlas->entries[i];
        if (!e->occupied) {
            continue;
        }
        if (current_frame > e->last_used_frame &&
            (current_frame - e->last_used_frame) > max_age) {
            for (uint32_t row = 0; row < e->h; row++) {
                uint8_t *dst = atlas->pixels
                             + ((size_t)(e->y + row) * (size_t)atlas->width + (size_t)e->x) * bpp;
                memset(dst, 0, (size_t)e->w * bpp);
            }
            flange_atlas_mark_dirty_rect(atlas, e->x, e->y, e->w, e->h);
            e->occupied = false;
            e->tombstone = true;
            e->glyph_id = 0;
            e->face_id = 0;
            e->subpixel_bin = 0;
            evicted++;
        }
    }
    return evicted;
}

uint32_t flange_atlas_invalidate_face(FlangeGlyphAtlas *atlas, uint32_t face_id) {
    if (!atlas || !atlas->pixels) {
        return 0;
    }
    size_t bpp = (atlas->bpp > 0) ? (size_t)atlas->bpp : 1u;
    uint32_t invalidated = 0;
    for (uint32_t i = 0; i < FLANGE_ATLAS_CAP; i++) {
        FlangeAtlasGlyph *e = &atlas->entries[i];
        if (!e->occupied || e->face_id != face_id) {
            continue;
        }
        for (uint32_t row = 0; row < e->h; row++) {
            uint8_t *dst = atlas->pixels
                         + ((size_t)(e->y + row) * (size_t)atlas->width + (size_t)e->x) * bpp;
            memset(dst, 0, (size_t)e->w * bpp);
        }
        flange_atlas_mark_dirty_rect(atlas, e->x, e->y, e->w, e->h);
        e->occupied = false;
        e->tombstone = true;
        e->glyph_id = 0;
        e->face_id = 0;
        e->subpixel_bin = 0;
        invalidated++;
    }
    return invalidated;
}

const FlangeAtlasGlyph *flange_atlas_find_subpixel(FlangeGlyphAtlas *atlas,
                                                   uint32_t face_id, uint32_t glyph_id,
                                                   uint8_t subpixel_bin, uint64_t frame) {
    if (!atlas) {
        return NULL;
    }
    subpixel_bin &= (uint8_t)(FLANGE_SUBPIXEL_BINS - 1u);
    uint32_t slot = hash_glyph_key(face_id, glyph_id, subpixel_bin);
    for (uint32_t i = 0; i < FLANGE_ATLAS_CAP; i++) {
        FlangeAtlasGlyph *e = &atlas->entries[(slot + i) % FLANGE_ATLAS_CAP];
        if (!e->occupied && !e->tombstone) {
            return NULL;
        }
        if (e->occupied && e->face_id == face_id &&
            e->glyph_id == glyph_id && e->subpixel_bin == subpixel_bin) {
            e->last_used_frame = frame;
            return e;
        }
    }
    return NULL;
}

const FlangeAtlasGlyph *flange_atlas_find_ex(FlangeGlyphAtlas *atlas,
                                             uint32_t face_id, uint32_t glyph_id,
                                             uint64_t frame) {
    return flange_atlas_find_subpixel(atlas, face_id, glyph_id, 0, frame);
}

const FlangeAtlasGlyph *flange_atlas_find(FlangeGlyphAtlas *atlas,
                                          uint32_t glyph_id, uint64_t frame) {
    return flange_atlas_find_subpixel(atlas, 0, glyph_id, 0, frame);
}

static FlangeAtlasGlyph *find_insert_slot(FlangeGlyphAtlas *atlas,
                                          uint32_t face_id, uint32_t glyph_id,
                                          uint8_t subpixel_bin) {
    uint32_t slot = hash_glyph_key(face_id, glyph_id, subpixel_bin);
    FlangeAtlasGlyph *first_tombstone = NULL;

    for (uint32_t i = 0; i < FLANGE_ATLAS_CAP; i++) {
        FlangeAtlasGlyph *e = &atlas->entries[(slot + i) % FLANGE_ATLAS_CAP];
        if (e->occupied && e->face_id == face_id &&
            e->glyph_id == glyph_id && e->subpixel_bin == subpixel_bin) {
            return e;
        }
        if (!e->occupied) {
            if (!e->tombstone) {
                return first_tombstone ? first_tombstone : e;
            }
            if (!first_tombstone) {
                first_tombstone = e;
            }
        }
    }
    return first_tombstone;
}

const FlangeAtlasGlyph *flange_atlas_insert_subpixel(FlangeGlyphAtlas *atlas,
                                                     uint32_t face_id, uint32_t glyph_id,
                                                     uint8_t subpixel_bin,
                                                     const uint8_t *bitmap, uint32_t w, uint32_t h,
                                                     int32_t pitch, int16_t bx, int16_t by,
                                                     uint64_t frame) {
    if (!atlas || !atlas->pixels || !bitmap || w == 0 || h == 0) {
        return NULL;
    }
    subpixel_bin &= (uint8_t)(FLANGE_SUBPIXEL_BINS - 1u);

    /* Glifo maior que o próprio atlas (com 1px de borda de cada lado) */
    if (w + 2 > atlas->width || h + 2 > atlas->height) {
        return NULL;
    }

    /* Se não cabe na prateleira atual, desce para a próxima */
    if (atlas->cursor_x + w + 1 > atlas->width) {
        atlas->cursor_x = 1;
        atlas->cursor_y += atlas->row_h + 1;
        atlas->row_h = 0;
    }
    /* Se não cabe verticalmente, só reseta como último recurso (quando a página enche). */
    if (atlas->cursor_y + h + 1 > atlas->height) {
        flange_atlas_reset(atlas);
    }

    FlangeAtlasGlyph *dst_entry = find_insert_slot(atlas, face_id, glyph_id, subpixel_bin);
    if (!dst_entry && atlas->evict_age > 0) {
        uint32_t evicted = flange_atlas_evict_stale(atlas, frame, atlas->evict_age);
        if (evicted > 0) {
            dst_entry = find_insert_slot(atlas, face_id, glyph_id, subpixel_bin);
        }
    }
    if (!dst_entry) {
        flange_atlas_reset(atlas);
        dst_entry = &atlas->entries[hash_glyph_key(face_id, glyph_id, subpixel_bin)];
    }

    uint32_t x = atlas->cursor_x;
    uint32_t y = atlas->cursor_y;
    size_t bpp = (atlas->bpp > 0) ? (size_t)atlas->bpp : 1u;
    size_t row_bytes = (size_t)w * bpp;

    /* Copia linha por linha tratando pitch positivo (top-down) ou negativo (bottom-up) */
    for (uint32_t row = 0; row < h; row++) {
        const uint8_t *src = (pitch >= 0)
            ? (bitmap + (size_t)row * (size_t)pitch)
            : (bitmap + (size_t)(h - 1 - row) * (size_t)(-pitch));
        uint8_t *dst = atlas->pixels
                     + ((size_t)(y + row) * (size_t)atlas->width + (size_t)x) * bpp;
        memcpy(dst, src, row_bytes);
    }

    atlas->cursor_x += w + 1; /* +1 px de padding horizontal */
    if (h > atlas->row_h) {
        atlas->row_h = h;
    }
    flange_atlas_mark_dirty_rect(atlas, x, y, w, h);

    dst_entry->glyph_id = glyph_id;
    dst_entry->face_id = face_id;
    dst_entry->subpixel_bin = subpixel_bin;
    dst_entry->occupied = true;
    dst_entry->tombstone = false;
    dst_entry->x = (uint16_t)x;
    dst_entry->y = (uint16_t)y;
    dst_entry->w = (uint16_t)w;
    dst_entry->h = (uint16_t)h;
    dst_entry->bearing_x = bx;
    dst_entry->bearing_y = by;
    dst_entry->last_used_frame = frame;
    return dst_entry;
}

const FlangeAtlasGlyph *flange_atlas_insert_ex(FlangeGlyphAtlas *atlas,
                                               uint32_t face_id, uint32_t glyph_id,
                                               const uint8_t *bitmap, uint32_t w, uint32_t h,
                                               int32_t pitch, int16_t bx, int16_t by,
                                               uint64_t frame) {
    return flange_atlas_insert_subpixel(atlas, face_id, glyph_id, 0,
                                        bitmap, w, h, pitch, bx, by, frame);
}

const FlangeAtlasGlyph *flange_atlas_insert(FlangeGlyphAtlas *atlas, uint32_t glyph_id,
                                            const uint8_t *bitmap, uint32_t w, uint32_t h,
                                            int32_t pitch, int16_t bx, int16_t by,
                                            uint64_t frame) {
    return flange_atlas_insert_subpixel(atlas, 0, glyph_id, 0,
                                        bitmap, w, h, pitch, bx, by, frame);
}
