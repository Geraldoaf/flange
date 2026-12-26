#include "flange_module.h"

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef FLANGE_HAS_HB_OT_MATH
#include <hb.h>
#include <hb-ot.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
#define FLANGE_MODULE_EXPORT __attribute__((visibility("default")))
#else
#define FLANGE_MODULE_EXPORT
#endif

typedef struct {
    FlangeModuleHost host;
} TexState;

typedef struct {
    const char       *src;
    size_t            len;
    size_t            pos;
    FlangeModuleHost *host;
    FlangeColor       color;
    uint32_t          clip_id;

    FlangeQuad  *quads;
    uint32_t     max_quads;
    uint32_t     quad_count;

    FlangeGlyph *glyphs;
    uint32_t     max_glyphs;
    uint32_t     glyph_count;

    int          depth;
} TexCtx;

typedef struct {
    bool  valid;
    float min_x;
    float min_y;
    float max_x;
    float max_y;
} TexBBox;

typedef struct {
    const char *cmd;
    const char *utf8;
} SymbolEntry;

static const SymbolEntry k_symbols[] = {
    { "alpha",   "\xCE\xB1" },
    { "beta",    "\xCE\xB2" },
    { "gamma",   "\xCE\xB3" },
    { "delta",   "\xCE\xB4" },
    { "theta",   "\xCE\xB8" },
    { "lambda",  "\xCE\xBB" },
    { "mu",      "\xCE\xBC" },
    { "pi",      "\xCF\x80" },
    { "sigma",   "\xCF\x83" },
    { "omega",   "\xCF\x89" },
    { "Delta",   "\xCE\x94" },
    { "Sigma",   "\xCE\xA3" },
    { "Omega",   "\xCE\xA9" },
    { "sum",     "\xE2\x88\x91" },
    { "prod",    "\xE2\x88\x8F" },
    { "int",     "\xE2\x88\xAB" },
    { "infty",   "\xE2\x88\x9E" },
    { "times",   "\xC3\x97" },
    { "cdot",    "\xC2\xB7" },
    { "pm",      "\xC2\xB1" },
    { "leq",     "\xE2\x89\xA4" },
    { "geq",     "\xE2\x89\xA5" },
    { "neq",     "\xE2\x89\xA0" },
    { "approx",  "\xE2\x89\x88" },
    { "to",      "\xE2\x86\x92" },
    { "partial", "\xE2\x88\x82" },
};

static const char *lookup_symbol(const char *cmd, size_t cmd_len) {
    size_t count = sizeof(k_symbols) / sizeof(k_symbols[0]);
    for (size_t i = 0; i < count; ++i) {
        if (strlen(k_symbols[i].cmd) == cmd_len &&
            memcmp(k_symbols[i].cmd, cmd, cmd_len) == 0) {
            return k_symbols[i].utf8;
        }
    }
    return NULL;
}

static bool is_big_op_centered(const char *cmd, size_t cmd_len) {
    return (cmd_len == 3 && memcmp(cmd, "sum", 3) == 0) ||
           (cmd_len == 4 && memcmp(cmd, "prod", 4) == 0);
}

static bool is_big_op_integral(const char *cmd, size_t cmd_len) {
    return (cmd_len == 3 && memcmp(cmd, "int", 3) == 0);
}

static bool is_binary_rel_cmd(const char *cmd, size_t cmd_len) {
    static const char *const k_ops[] = {
        "pm", "times", "cdot", "leq", "geq", "neq", "approx", "to"
    };
    size_t count = sizeof(k_ops) / sizeof(k_ops[0]);
    for (size_t i = 0; i < count; ++i) {
        if (strlen(k_ops[i]) == cmd_len && memcmp(k_ops[i], cmd, cmd_len) == 0) {
            return true;
        }
    }
    return false;
}

static bool is_binary_rel_char(char c) {
    return c == '=' || c == '+' || c == '-';
}

static void bbox_include(TexBBox *b, float x, float y, float w, float h) {
    if (w <= 0.0f && h <= 0.0f) {
        return;
    }
    float x1 = x + w;
    float y1 = y + h;
    if (!b->valid) {
        b->valid = true;
        b->min_x = x;
        b->min_y = y;
        b->max_x = x1;
        b->max_y = y1;
        return;
    }
    if (x  < b->min_x) { b->min_x = x; }
    if (y  < b->min_y) { b->min_y = y; }
    if (x1 > b->max_x) { b->max_x = x1; }
    if (y1 > b->max_y) { b->max_y = y1; }
}

static TexBBox measure_emitted_bbox(const TexCtx *tc, uint32_t q_start, uint32_t g_start) {
    TexBBox b;
    memset(&b, 0, sizeof(b));
    if (tc->quads != NULL) {
        for (uint32_t i = q_start; i < tc->quad_count; ++i) {
            const FlangeRect *r = &tc->quads[i].bounds;
            bbox_include(&b, r->x, r->y, r->w, r->h);
        }
    }
    if (tc->glyphs != NULL) {
        for (uint32_t i = g_start; i < tc->glyph_count; ++i) {
            const FlangeRect *r = &tc->glyphs[i].bounds;
            bbox_include(&b, r->x, r->y, r->w, r->h);
        }
    }
    return b;
}

static void shift_range(TexCtx *tc,
                        uint32_t q_start, uint32_t q_end,
                        uint32_t g_start, uint32_t g_end,
                        float dx, float dy) {
    if (dx == 0.0f && dy == 0.0f) {
        return;
    }
    if (tc->quads != NULL) {
        for (uint32_t i = q_start; i < q_end; ++i) {
            tc->quads[i].bounds.x += dx;
            tc->quads[i].bounds.y += dy;
        }
    }
    if (tc->glyphs != NULL) {
        for (uint32_t i = g_start; i < g_end; ++i) {
            tc->glyphs[i].bounds.x += dx;
            tc->glyphs[i].bounds.y += dy;
        }
    }
}

static TexBBox measure_emitted_bbox_range(const TexCtx *tc,
                                          uint32_t q_start, uint32_t q_end,
                                          uint32_t g_start, uint32_t g_end) {
    TexBBox b;
    memset(&b, 0, sizeof(b));
    if (tc->quads != NULL) {
        for (uint32_t i = q_start; i < q_end; ++i) {
            const FlangeRect *r = &tc->quads[i].bounds;
            bbox_include(&b, r->x, r->y, r->w, r->h);
        }
    }
    if (tc->glyphs != NULL) {
        for (uint32_t i = g_start; i < g_end; ++i) {
            const FlangeRect *r = &tc->glyphs[i].bounds;
            bbox_include(&b, r->x, r->y, r->w, r->h);
        }
    }
    return b;
}

static void emit_quad(TexCtx *tc, float x, float y, float w, float h) {
    if (tc->quads == NULL || tc->quad_count >= tc->max_quads) {
        return;
    }
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    FlangeQuad *q = &tc->quads[tc->quad_count++];
    memset(q, 0, sizeof(*q));
    q->bounds.x = x;
    q->bounds.y = y;
    q->bounds.w = w;
    q->bounds.h = h;
    q->bg_color = tc->color;
    q->clip_id  = tc->clip_id;
}

static float emit_text_run(TexCtx *tc, const char *utf8, float x, float baseline_y, float size_px) {
    if (utf8 == NULL || utf8[0] == '\0') {
        return 0.0f;
    }

    uint32_t g_start = tc->glyph_count;
    uint32_t emitted = 0;

    if (tc->host != NULL && tc->host->shape_text != NULL &&
        tc->glyphs != NULL && tc->glyph_count < tc->max_glyphs) {
        uint32_t avail = tc->max_glyphs - tc->glyph_count;
        emitted = tc->host->shape_text(
            tc->host->user_data, utf8, x, baseline_y, tc->color,
            &tc->glyphs[tc->glyph_count], avail);
        tc->glyph_count += emitted;
    }

    if (emitted > 0) {
        float max_x = x;
        for (uint32_t i = 0; i < emitted; ++i) {
            const FlangeRect *r = &tc->glyphs[g_start + i].bounds;
            float gx1 = r->x + r->w;
            if (gx1 > max_x) {
                max_x = gx1;
            }
        }
        float w = max_x - x;
        if (w > 0.0f) {
            return w + size_px * 0.05f;
        }
    }

    /* Fallback advance for whitespace or headless/dry-run shaping. */
    size_t cp_count = 0;
    for (const unsigned char *p = (const unsigned char *)utf8; *p != '\0'; ++p) {
        if ((*p & 0xC0u) != 0x80u) {
            ++cp_count;
        }
    }
    return (float)cp_count * (size_px * 0.45f);
}

static void skip_spaces(TexCtx *tc) {
    while (tc->pos < tc->len && isspace((unsigned char)tc->src[tc->pos])) {
        tc->pos++;
    }
}

static void parse_group_slice(TexCtx *tc, size_t *out_start, size_t *out_end) {
    skip_spaces(tc);
    if (tc->pos >= tc->len) {
        *out_start = tc->pos;
        *out_end   = tc->pos;
        return;
    }
    if (tc->src[tc->pos] == '{') {
        size_t start = ++tc->pos;
        int brace = 1;
        while (tc->pos < tc->len && brace > 0) {
            if (tc->src[tc->pos] == '{') {
                ++brace;
            } else if (tc->src[tc->pos] == '}') {
                --brace;
                if (brace == 0) {
                    break;
                }
            }
            ++tc->pos;
        }
        *out_start = start;
        *out_end   = tc->pos;
        if (tc->pos < tc->len && tc->src[tc->pos] == '}') {
            ++tc->pos;
        }
        return;
    }

    size_t start = tc->pos;
    if (tc->src[tc->pos] == '\\') {
        ++tc->pos;
        while (tc->pos < tc->len && isalpha((unsigned char)tc->src[tc->pos])) {
            ++tc->pos;
        }
        if (tc->pos == start + 1 && tc->pos < tc->len) {
            ++tc->pos;
        }
    } else {
        ++tc->pos;
    }
    *out_start = start;
    *out_end   = tc->pos;
}

static float measure_and_emit(TexCtx *tc, size_t start, size_t end,
                              float x, float baseline_y, float size_px,
                              float *out_ascent, float *out_descent) {
    if (tc->depth > 16 || start >= end) {
        *out_ascent  = size_px * 0.72f;
        *out_descent = size_px * 0.18f;
        return 0.0f;
    }

    size_t saved_pos = tc->pos;
    size_t saved_len = tc->len;
    tc->pos = start;
    tc->len = end;
    tc->depth++;

    float cursor_x = x;
    float max_asc  = size_px * 0.72f;
    float max_desc = size_px * 0.18f;
    float rule_t   = fmaxf(1.5f, size_px * 0.07f);

    while (tc->pos < tc->len) {
        skip_spaces(tc);
        if (tc->pos >= tc->len) {
            break;
        }

        uint32_t atom_q = tc->quad_count;
        uint32_t atom_g = tc->glyph_count;
        float atom_x    = cursor_x;
        float atom_w    = 0.0f;
        float atom_asc  = size_px * 0.72f;
        float atom_desc = size_px * 0.18f;
        bool  big_center = false;
        bool  big_int    = false;
        bool  add_gap_after = false;

        char ch = tc->src[tc->pos];
        if (ch == '\\') {
            ++tc->pos;
            size_t cmd_start = tc->pos;
            while (tc->pos < tc->len && isalpha((unsigned char)tc->src[tc->pos])) {
                ++tc->pos;
            }
            size_t cmd_len = tc->pos - cmd_start;
            const char *cmd = tc->src + cmd_start;

            if (cmd_len == 4 && memcmp(cmd, "frac", 4) == 0) {
                size_t num_s, num_e, den_s, den_e;
                parse_group_slice(tc, &num_s, &num_e);
                parse_group_slice(tc, &den_s, &den_e);

                float sub_size = size_px * 0.80f;
                float bar_pad  = size_px * 0.28f;
                float bar_gap  = fmaxf(4.0f, size_px * 0.22f);
                float axis_y   = baseline_y - size_px * 0.28f;

                /* Emit numerator and denominator at origin to measure true bboxes. */
                uint32_t num_q = tc->quad_count;
                uint32_t num_g = tc->glyph_count;
                float n_asc = 0.0f, n_desc = 0.0f;
                float num_adv = measure_and_emit(tc, num_s, num_e, 0.0f,
                                                 axis_y, sub_size,
                                                 &n_asc, &n_desc);
                uint32_t num_q_end = tc->quad_count;
                uint32_t num_g_end = tc->glyph_count;
                TexBBox num_bb = measure_emitted_bbox_range(tc, num_q, num_q_end, num_g, num_g_end);
                float num_w = num_bb.valid ? (num_bb.max_x - num_bb.min_x) : num_adv;

                uint32_t den_q = tc->quad_count;
                uint32_t den_g = tc->glyph_count;
                float d_asc = 0.0f, d_desc = 0.0f;
                float den_adv = measure_and_emit(tc, den_s, den_e, 0.0f,
                                                 axis_y, sub_size,
                                                 &d_asc, &d_desc);
                uint32_t den_q_end = tc->quad_count;
                uint32_t den_g_end = tc->glyph_count;
                TexBBox den_bb = measure_emitted_bbox_range(tc, den_q, den_q_end, den_g, den_g_end);
                float den_w = den_bb.valid ? (den_bb.max_x - den_bb.min_x) : den_adv;

                float bar_w = fmaxf(num_w, den_w) + bar_pad * 2.0f;
                float bar_top = axis_y - rule_t * 0.5f;
                float bar_bot = axis_y + rule_t * 0.5f;

                /* Horizontally center numerator & denominator and clear bar vertically. */
                float num_origin_x = num_bb.valid ? num_bb.min_x : 0.0f;
                float den_origin_x = den_bb.valid ? den_bb.min_x : 0.0f;
                float num_dx = cursor_x + (bar_w - num_w) * 0.5f - num_origin_x;
                float den_dx = cursor_x + (bar_w - den_w) * 0.5f - den_origin_x;

                float num_dy = num_bb.valid
                    ? ((bar_top - bar_gap) - num_bb.max_y)
                    : (-bar_gap - sub_size * 0.35f);
                float den_dy = den_bb.valid
                    ? ((bar_bot + bar_gap) - den_bb.min_y)
                    : (bar_gap + sub_size * 0.85f);

                shift_range(tc, num_q, num_q_end, num_g, num_g_end, num_dx, num_dy);
                shift_range(tc, den_q, den_q_end, den_g, den_g_end, den_dx, den_dy);

                emit_quad(tc, cursor_x, bar_top, bar_w, rule_t);

                float frac_top = num_bb.valid ? (num_bb.min_y + num_dy) : (bar_top - bar_gap - n_asc);
                float frac_bot = den_bb.valid ? (den_bb.max_y + den_dy) : (bar_bot + bar_gap + d_desc);
                atom_asc  = baseline_y - frac_top;
                atom_desc = frac_bot - baseline_y;
                atom_w    = bar_w;
                add_gap_after = true;
            } else if (cmd_len == 4 && memcmp(cmd, "sqrt", 4) == 0) {
                size_t body_s, body_e;
                parse_group_slice(tc, &body_s, &body_e);

                /* Measure radical symbol width at cursor_x. */
                uint32_t rad_g = tc->glyph_count;
                float rad_w = emit_text_run(tc, "\xE2\x88\x9A", cursor_x, baseline_y, size_px);
                TexBBox rad_bb = measure_emitted_bbox(tc, tc->quad_count, rad_g);
                if (rad_bb.valid) {
                    rad_w = (rad_bb.max_x - cursor_x) + size_px * 0.08f;
                }

                uint32_t body_q = tc->quad_count;
                uint32_t body_g = tc->glyph_count;
                float b_asc = 0.0f, b_desc = 0.0f;
                float body_adv = measure_and_emit(tc, body_s, body_e,
                                                  cursor_x + rad_w,
                                                  baseline_y, size_px,
                                                  &b_asc, &b_desc);
                TexBBox body_bb = measure_emitted_bbox(tc, body_q, body_g);
                float bar_start = rad_bb.valid ? (rad_bb.max_x - size_px * 0.04f) : (cursor_x + rad_w * 0.72f);
                float bar_end   = body_bb.valid ? (body_bb.max_x + size_px * 0.14f) : (cursor_x + rad_w + body_adv + size_px * 0.12f);
                float top_y     = body_bb.valid ? (body_bb.min_y - fmaxf(2.5f, size_px * 0.12f)) : (baseline_y - b_asc - rule_t * 2.0f);
                if (rad_bb.valid && rad_bb.min_y < top_y) {
                    top_y = rad_bb.min_y;
                }

                emit_quad(tc, bar_start, top_y, bar_end - bar_start, rule_t);

                atom_asc  = baseline_y - top_y;
                atom_desc = body_bb.valid ? (body_bb.max_y - baseline_y) : b_desc;
                atom_w    = bar_end - cursor_x;
                add_gap_after = true;
            } else {
                const char *sym = lookup_symbol(cmd, cmd_len);
                big_center = is_big_op_centered(cmd, cmd_len);
                big_int    = is_big_op_integral(cmd, cmd_len);

                if (is_binary_rel_cmd(cmd, cmd_len)) {
                    cursor_x += size_px * 0.22f;
                    atom_x = cursor_x;
                    add_gap_after = true;
                }

                if (sym != NULL) {
                    atom_w = emit_text_run(tc, sym, cursor_x, baseline_y, size_px);
                } else if (cmd_len > 0) {
                    char buf[64];
                    size_t copy = cmd_len < sizeof(buf) - 1 ? cmd_len : sizeof(buf) - 1;
                    memcpy(buf, cmd, copy);
                    buf[copy] = '\0';
                    atom_w = emit_text_run(tc, buf, cursor_x, baseline_y, size_px);
                }
            }
        } else if (ch == '{') {
            size_t gs, ge;
            parse_group_slice(tc, &gs, &ge);
            atom_w = measure_and_emit(tc, gs, ge, cursor_x, baseline_y,
                                      size_px, &atom_asc, &atom_desc);
        } else if (ch == '}') {
            ++tc->pos;
            continue;
        } else if (ch == '^' || ch == '_') {
            /* Orphan script with no base atom: still attach to zero-width base. */
            atom_w = 0.0f;
        } else {
            char buf[8];
            size_t n = 0;
            unsigned char first = (unsigned char)tc->src[tc->pos];
            if (first < 0x80u) {
                buf[n++] = tc->src[tc->pos++];
            } else {
                buf[n++] = tc->src[tc->pos++];
                while (tc->pos < tc->len && n < sizeof(buf) - 1 &&
                       (((unsigned char)tc->src[tc->pos]) & 0xC0u) == 0x80u) {
                    buf[n++] = tc->src[tc->pos++];
                }
            }
            buf[n] = '\0';

            if (n == 1 && is_binary_rel_char(buf[0])) {
                cursor_x += size_px * 0.22f;
                atom_x = cursor_x;
                add_gap_after = true;
            }
            atom_w = emit_text_run(tc, buf, cursor_x, baseline_y, size_px);
        }

        uint32_t atom_q_end = tc->quad_count;
        uint32_t atom_g_end = tc->glyph_count;
        TexBBox base_bb = measure_emitted_bbox_range(tc, atom_q, atom_q_end, atom_g, atom_g_end);
        if (base_bb.valid) {
            float b_top = baseline_y - base_bb.min_y;
            float b_bot = base_bb.max_y - baseline_y;
            if (b_top > atom_asc)  { atom_asc  = b_top; }
            if (b_bot > atom_desc) { atom_desc = b_bot; }
            atom_w = fmaxf(atom_w, base_bb.max_x - atom_x);
        }

        /* Collect optional _sub and ^sup attached to this same base atom. */
        bool has_sub = false, has_sup = false;
        size_t sub_s = 0, sub_e = 0, sup_s = 0, sup_e = 0;
        for (;;) {
            skip_spaces(tc);
            if (tc->pos < tc->len && tc->src[tc->pos] == '_' && !has_sub) {
                ++tc->pos;
                parse_group_slice(tc, &sub_s, &sub_e);
                has_sub = true;
            } else if (tc->pos < tc->len && tc->src[tc->pos] == '^' && !has_sup) {
                ++tc->pos;
                parse_group_slice(tc, &sup_s, &sup_e);
                has_sup = true;
            } else {
                break;
            }
        }

        float total_w = atom_w;
        if (has_sub || has_sup) {
            float script_size = size_px * 0.65f;
            float sub_w = 0.0f, sup_w = 0.0f;
            uint32_t sub_q = 0, sub_q_end = 0, sub_g = 0, sub_g_end = 0;
            uint32_t sup_q = 0, sup_q_end = 0, sup_g = 0, sup_g_end = 0;
            TexBBox sub_bb = {0}, sup_bb = {0};

            if (has_sub) {
                sub_q = tc->quad_count;
                sub_g = tc->glyph_count;
                float s_asc = 0.0f, s_desc = 0.0f;
                float adv = measure_and_emit(tc, sub_s, sub_e, 0.0f, baseline_y,
                                             script_size, &s_asc, &s_desc);
                sub_q_end = tc->quad_count;
                sub_g_end = tc->glyph_count;
                sub_bb = measure_emitted_bbox_range(tc, sub_q, sub_q_end, sub_g, sub_g_end);
                sub_w  = sub_bb.valid ? (sub_bb.max_x - sub_bb.min_x) : adv;
            }
            if (has_sup) {
                sup_q = tc->quad_count;
                sup_g = tc->glyph_count;
                float s_asc = 0.0f, s_desc = 0.0f;
                float adv = measure_and_emit(tc, sup_s, sup_e, 0.0f, baseline_y,
                                             script_size, &s_asc, &s_desc);
                sup_q_end = tc->quad_count;
                sup_g_end = tc->glyph_count;
                sup_bb = measure_emitted_bbox_range(tc, sup_q, sup_q_end, sup_g, sup_g_end);
                sup_w  = sup_bb.valid ? (sup_bb.max_x - sup_bb.min_x) : adv;
            }

            if (big_center) {
                /* Center sub below and sup above \sum / \prod. */
                float block_w = fmaxf(atom_w, fmaxf(sub_w, sup_w));
                float base_dx = (block_w - atom_w) * 0.5f;
                shift_range(tc, atom_q, atom_q_end, atom_g, atom_g_end, base_dx, 0.0f);

                float b_min_y = base_bb.valid ? base_bb.min_y : (baseline_y - size_px * 0.72f);
                float b_max_y = base_bb.valid ? base_bb.max_y : (baseline_y + size_px * 0.18f);
                float v_gap   = fmaxf(3.0f, size_px * 0.16f);

                if (has_sub) {
                    float sx = sub_bb.valid ? sub_bb.min_x : 0.0f;
                    float dx = atom_x + (block_w - sub_w) * 0.5f - sx;
                    float dy = sub_bb.valid ? ((b_max_y + v_gap) - sub_bb.min_y) : (size_px * 0.75f);
                    shift_range(tc, sub_q, sub_q_end, sub_g, sub_g_end, dx, dy);
                    float bot = sub_bb.valid ? (sub_bb.max_y + dy - baseline_y) : (size_px * 0.95f);
                    if (bot > atom_desc) { atom_desc = bot; }
                }
                if (has_sup) {
                    float sx = sup_bb.valid ? sup_bb.min_x : 0.0f;
                    float dx = atom_x + (block_w - sup_w) * 0.5f - sx;
                    float dy = sup_bb.valid ? ((b_min_y - v_gap) - sup_bb.max_y) : (-size_px * 0.75f);
                    shift_range(tc, sup_q, sup_q_end, sup_g, sup_g_end, dx, dy);
                    float top = sup_bb.valid ? (baseline_y - (sup_bb.min_y + dy)) : (size_px * 1.15f);
                    if (top > atom_asc) { atom_asc = top; }
                }
                total_w = block_w + size_px * 0.22f;
            } else {
                /* Side-by-side scripts aligned to the same x; advance by max(sub_w, sup_w). */
                float script_x = atom_x + atom_w + (big_int ? size_px * 0.04f : size_px * 0.02f);
                float sub_dy   = big_int ? (size_px * 0.36f) : (size_px * 0.30f);
                float sup_dy   = big_int ? (-size_px * 0.52f) : (-size_px * 0.44f);

                if (has_sub) {
                    float sx = sub_bb.valid ? sub_bb.min_x : 0.0f;
                    shift_range(tc, sub_q, sub_q_end, sub_g, sub_g_end, script_x - sx, sub_dy);
                    float bot = sub_bb.valid ? (sub_bb.max_y + sub_dy - baseline_y) : (sub_dy + script_size * 0.2f);
                    if (bot > atom_desc) { atom_desc = bot; }
                }
                if (has_sup) {
                    float sx = sup_bb.valid ? sup_bb.min_x : 0.0f;
                    shift_range(tc, sup_q, sup_q_end, sup_g, sup_g_end, script_x - sx, sup_dy);
                    float top = sup_bb.valid ? (baseline_y - (sup_bb.min_y + sup_dy)) : (-sup_dy + script_size * 0.7f);
                    if (top > atom_asc) { atom_asc = top; }
                }
                total_w = (script_x - atom_x) + fmaxf(sub_w, sup_w) + (big_int ? size_px * 0.18f : size_px * 0.08f);
            }
        }

        if (atom_asc  > max_asc)  { max_asc  = atom_asc; }
        if (atom_desc > max_desc) { max_desc = atom_desc; }

        cursor_x = atom_x + total_w;
        if (add_gap_after) {
            cursor_x += size_px * 0.22f;
        }
    }

    tc->depth--;
    tc->pos = saved_pos;
    tc->len = saved_len;

    *out_ascent  = max_asc;
    *out_descent = max_desc;
    return cursor_x - x;
}

static FlangeResult tex_layout_math(void *state,
                                    const char *latex_utf8,
                                    const FlangeTexLayoutParams *params,
                                    FlangeQuad *out_quads, uint32_t max_quads,
                                    FlangeGlyph *out_glyphs, uint32_t max_glyphs,
                                    FlangeTexMetrics *out_metrics) {
    if (state == NULL || latex_utf8 == NULL || params == NULL || out_metrics == NULL) {
        return FLANGE_ERR_INVALID_ARG;
    }

    TexState *ts = (TexState *)state;
    float font_px = params->font_size_px > 0.0f ? params->font_size_px : 18.0f;

    TexCtx tc;
    memset(&tc, 0, sizeof(tc));
    tc.src        = latex_utf8;
    tc.len        = strlen(latex_utf8);
    tc.host       = &ts->host;
    tc.color      = params->color;
    tc.clip_id    = params->clip_id;
    tc.quads      = out_quads;
    tc.max_quads  = max_quads;
    tc.glyphs     = out_glyphs;
    tc.max_glyphs = max_glyphs;

    float asc = 0.0f, desc = 0.0f;
    float width = measure_and_emit(&tc, 0, tc.len, params->x, params->y,
                                   font_px, &asc, &desc);

    out_metrics->quads_written  = tc.quad_count;
    out_metrics->glyphs_written = tc.glyph_count;
    out_metrics->width          = width;
    out_metrics->height         = asc + desc;
    out_metrics->ascent         = asc;
    out_metrics->descent        = desc;
    return FLANGE_OK;
}

static float tex_get_math_constant(void *state, const void *hb_face_ptr,
                                   uint32_t constant_id, float font_size_px) {
    (void)state;
#ifdef FLANGE_HAS_HB_OT_MATH
    if (hb_face_ptr == NULL || font_size_px <= 0.0f) {
        return 0.0f;
    }
    const hb_face_t *face = (const hb_face_t *)hb_face_ptr;
    unsigned int upem = hb_face_get_upem((hb_face_t *)face);
    if (upem == 0u || !hb_ot_math_has_data((hb_face_t *)face)) {
        return 0.0f;
    }
    hb_font_t *font = hb_font_create((hb_face_t *)face);
    hb_position_t val = hb_ot_math_get_constant(font, (hb_ot_math_constant_t)constant_id);
    hb_font_destroy(font);
    return ((float)val / (float)upem) * font_size_px;
#else
    (void)hb_face_ptr;
    (void)constant_id;
    (void)font_size_px;
    return 0.0f;
#endif
}

static const FlangeTexInterface k_tex_iface = {
    .struct_size       = (uint32_t)sizeof(FlangeTexInterface),
#ifdef FLANGE_HAS_HB_OT_MATH
    .has_ot_math       = true,
#else
    .has_ot_math       = false,
#endif
    .layout_math       = tex_layout_math,
    .get_math_constant = tex_get_math_constant,
};

static FlangeResult tex_init(const FlangeModuleHost *host, void **out_state) {
    if (out_state == NULL) {
        return FLANGE_ERR_INVALID_ARG;
    }
    TexState *ts = calloc(1, sizeof(*ts));
    if (ts == NULL) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    if (host != NULL) {
        ts->host = *host;
    }
    *out_state = ts;
    return FLANGE_OK;
}

static void tex_shutdown(void *state) {
    free(state);
}

static const void *tex_query_interface(void *state, const char *iface_name) {
    (void)state;
    if (iface_name != NULL && strcmp(iface_name, FLANGE_TEX_INTERFACE_NAME) == 0) {
        return &k_tex_iface;
    }
    return NULL;
}

static const FlangeModuleVTable k_tex_vtable = {
    .abi_version     = FLANGE_MODULE_ABI_VERSION,
    .struct_size     = (uint32_t)sizeof(FlangeModuleVTable),
    .kind            = FLANGE_MODULE_KIND_TEX,
    .name            = "flange_tex",
    .version         = "0.1.0",
    .init            = tex_init,
    .shutdown        = tex_shutdown,
    .query_interface = tex_query_interface,
};

FLANGE_MODULE_EXPORT const FlangeModuleVTable *flange_module_entry(void) {
    return &k_tex_vtable;
}
