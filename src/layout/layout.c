#include "flange_layout.h"
#include <stdalign.h>
#include <string.h>

#define FLANGE_NODE_NONE 0xFFFFFFFFu

struct FlangeLayoutNode {
    FlangeLayoutStyle style;
    uint32_t          parent;
    uint32_t          first_child;
    uint32_t          last_child;
    uint32_t          next_sibling;
    uint32_t          child_count;

    float             measured_w;
    float             measured_h;
    float             content_w;
    float             content_h;
    float             scroll_x;
    float             scroll_y;
    FlangeRect        rect;
    uint32_t          clip_id;
};

static size_t align_up(size_t value, size_t alignment) {
    size_t mask = alignment - 1u;
    return (value + mask) & ~mask;
}

static float clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static float apply_size_constraints(float v, float min_v, float max_v) {
    if (max_v > 0.0f && v > max_v) v = max_v;
    if (min_v > 0.0f && v < min_v) v = min_v;
    return (v < 0.0f) ? 0.0f : v;
}

static FlangeRect intersect_rects(FlangeRect a, FlangeRect b) {
    float x0 = (a.x > b.x) ? a.x : b.x;
    float y0 = (a.y > b.y) ? a.y : b.y;
    float ax1 = a.x + a.w;
    float ay1 = a.y + a.h;
    float bx1 = b.x + b.w;
    float by1 = b.y + b.h;
    float x1 = (ax1 < bx1) ? ax1 : bx1;
    float y1 = (ay1 < by1) ? ay1 : by1;
    if (x1 <= x0 || y1 <= y0) {
        return (FlangeRect){ x0, y0, 0.0f, 0.0f };
    }
    return (FlangeRect){ x0, y0, x1 - x0, y1 - y0 };
}

static bool point_in_rect(float px, float py, FlangeRect r) {
    return px >= r.x && px < (r.x + r.w) &&
           py >= r.y && py < (r.y + r.h);
}

size_t flange_layout_arena_size(uint32_t max_nodes, uint32_t max_clips) {
    if (max_clips == 0) {
        max_clips = 1;
    }
    size_t nodes_bytes = (size_t)max_nodes * sizeof(FlangeLayoutNode);
    size_t clips_bytes = (size_t)max_clips * sizeof(FlangeRect);
    size_t total = align_up(nodes_bytes, alignof(FlangeRect)) + clips_bytes +
                   alignof(FlangeLayoutNode);
    return total;
}

FlangeResult flange_layout_init(FlangeLayout *layout, void *arena, size_t arena_bytes,
                                uint32_t max_nodes, uint32_t max_clips) {
    if (!layout || !arena || max_nodes == 0) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (max_clips == 0) {
        max_clips = 1;
    }

    uintptr_t base = (uintptr_t)arena;
    uintptr_t end  = base + arena_bytes;
    uintptr_t nodes_addr = (uintptr_t)align_up((size_t)base, alignof(FlangeLayoutNode));
    size_t nodes_bytes = (size_t)max_nodes * sizeof(FlangeLayoutNode);
    if (nodes_addr > end || nodes_bytes > (size_t)(end - nodes_addr)) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    uintptr_t clips_addr = (uintptr_t)align_up((size_t)(nodes_addr + nodes_bytes),
                                               alignof(FlangeRect));
    size_t clips_bytes = (size_t)max_clips * sizeof(FlangeRect);
    if (clips_addr > end || clips_bytes > (size_t)(end - clips_addr)) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    memset(layout, 0, sizeof(*layout));
    layout->nodes    = (FlangeLayoutNode *)nodes_addr;
    layout->node_cap = max_nodes;
    layout->clip_rects = (FlangeRect *)clips_addr;
    layout->clip_cap   = max_clips;
    return FLANGE_OK;
}

void flange_layout_begin(FlangeLayout *layout, float viewport_w, float viewport_h,
                         const FlangeLayoutInput *input) {
    if (!layout) {
        return;
    }
    layout->node_count = 0;
    layout->clip_count = 1; /* índice 0 = sem clip */
    layout->clip_rects[0] = (FlangeRect){ 0.0f, 0.0f, viewport_w, viewport_h };
    layout->stack_top  = 0;
    layout->viewport_w = viewport_w;
    layout->viewport_h = viewport_h;
    if (input) {
        layout->input = *input;
    } else {
        memset(&layout->input, 0, sizeof(layout->input));
    }
    layout->hot_id      = 0;
    layout->clicked_id  = 0;
    layout->scrolled_id = 0;
    layout->building    = true;
    layout->finalized   = false;
}

static uint32_t alloc_node(FlangeLayout *layout, const FlangeLayoutStyle *style) {
    if (!layout || !layout->building || layout->node_count >= layout->node_cap) {
        return FLANGE_NODE_NONE;
    }
    uint32_t idx = layout->node_count++;
    FlangeLayoutNode *n = &layout->nodes[idx];
    memset(n, 0, sizeof(*n));
    if (style) {
        n->style = *style;
    }
    n->parent       = (layout->stack_top > 0) ? layout->stack[layout->stack_top - 1u]
                                              : FLANGE_NODE_NONE;
    n->first_child  = FLANGE_NODE_NONE;
    n->last_child   = FLANGE_NODE_NONE;
    n->next_sibling = FLANGE_NODE_NONE;

    if (n->parent != FLANGE_NODE_NONE) {
        FlangeLayoutNode *p = &layout->nodes[n->parent];
        if (p->first_child == FLANGE_NODE_NONE) {
            p->first_child = idx;
        } else {
            layout->nodes[p->last_child].next_sibling = idx;
        }
        p->last_child = idx;
        p->child_count++;
    }
    return idx;
}

FlangeResult flange_layout_open(FlangeLayout *layout, const FlangeLayoutStyle *style) {
    if (!layout || !layout->building) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (layout->stack_top >= FLANGE_LAYOUT_MAX_DEPTH) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    uint32_t idx = alloc_node(layout, style);
    if (idx == FLANGE_NODE_NONE) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    layout->stack[layout->stack_top++] = idx;
    return FLANGE_OK;
}

FlangeResult flange_layout_close(FlangeLayout *layout) {
    if (!layout || !layout->building || layout->stack_top == 0) {
        return FLANGE_ERR_INVALID_ARG;
    }
    layout->stack_top--;
    return FLANGE_OK;
}

FlangeResult flange_layout_leaf(FlangeLayout *layout, const FlangeLayoutStyle *style) {
    if (!layout || !layout->building) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (alloc_node(layout, style) == FLANGE_NODE_NONE) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    return FLANGE_OK;
}

static FlangeScrollState *get_scroll_state(FlangeLayout *layout, uint64_t id) {
    if (id == 0) {
        return NULL;
    }
    FlangeScrollState *free_slot = NULL;
    for (uint32_t i = 0; i < FLANGE_LAYOUT_MAX_SCROLL; i++) {
        FlangeScrollState *s = &layout->scroll_states[i];
        if (s->used && s->id == id) {
            return s;
        }
        if (!s->used && !free_slot) {
            free_slot = s;
        }
    }
    if (free_slot) {
        free_slot->id = id;
        free_slot->scroll_x = 0.0f;
        free_slot->scroll_y = 0.0f;
        free_slot->used = true;
    }
    return free_slot;
}

static void measure_node(FlangeLayout *layout, uint32_t idx) {
    FlangeLayoutNode *n = &layout->nodes[idx];
    const FlangeLayoutStyle *st = &n->style;
    float pad_x = st->padding.left + st->padding.right;
    float pad_y = st->padding.top + st->padding.bottom;

    float content_w = 0.0f;
    float content_h = 0.0f;
    uint32_t count = 0;

    for (uint32_t c = n->first_child; c != FLANGE_NODE_NONE;
         c = layout->nodes[c].next_sibling) {
        measure_node(layout, c);
        FlangeLayoutNode *ch = &layout->nodes[c];
        if (st->dir == FLANGE_DIR_ROW) {
            content_w += ch->measured_w;
            if (ch->measured_h > content_h) content_h = ch->measured_h;
        } else {
            content_h += ch->measured_h;
            if (ch->measured_w > content_w) content_w = ch->measured_w;
        }
        count++;
    }

    if (count > 1) {
        float total_gap = st->gap * (float)(count - 1u);
        if (st->dir == FLANGE_DIR_ROW) {
            content_w += total_gap;
        } else {
            content_h += total_gap;
        }
    }

    n->content_w = content_w;
    n->content_h = content_h;

    float w = (st->width > 0.0f)  ? st->width  : (content_w + pad_x);
    float h = (st->height > 0.0f) ? st->height : (content_h + pad_y);

    n->measured_w = apply_size_constraints(w, st->min_width, st->max_width);
    n->measured_h = apply_size_constraints(h, st->min_height, st->max_height);
}

static uint32_t push_clip_rect(FlangeLayout *layout, uint32_t parent_clip_id,
                               FlangeRect rect) {
    if (layout->clip_count >= layout->clip_cap) {
        return parent_clip_id;
    }
    FlangeRect effective = rect;
    if (parent_clip_id > 0 && parent_clip_id < layout->clip_count) {
        effective = intersect_rects(layout->clip_rects[parent_clip_id], rect);
    }
    uint32_t id = layout->clip_count++;
    layout->clip_rects[id] = effective;
    return id;
}

static void arrange_node(FlangeLayout *layout, uint32_t idx,
                         FlangeRect assigned, uint32_t parent_clip_id) {
    FlangeLayoutNode *n = &layout->nodes[idx];
    const FlangeLayoutStyle *st = &n->style;

    n->rect = assigned;

    bool is_scroll = st->scroll_x || st->scroll_y;
    uint32_t child_clip = parent_clip_id;
    if (is_scroll) {
        child_clip = push_clip_rect(layout, parent_clip_id, assigned);
    }
    n->clip_id = is_scroll ? child_clip : parent_clip_id;

    float inner_x = assigned.x + st->padding.left;
    float inner_y = assigned.y + st->padding.top;
    float inner_w = assigned.w - (st->padding.left + st->padding.right);
    float inner_h = assigned.h - (st->padding.top + st->padding.bottom);
    if (inner_w < 0.0f) inner_w = 0.0f;
    if (inner_h < 0.0f) inner_h = 0.0f;

    /* Atualiza scroll se for container rolável */
    float sx = 0.0f;
    float sy = 0.0f;
    if (is_scroll && st->id != 0) {
        FlangeScrollState *ss = get_scroll_state(layout, st->id);
        if (ss) {
            float max_sx = n->content_w - inner_w;
            float max_sy = n->content_h - inner_h;
            if (max_sx < 0.0f) max_sx = 0.0f;
            if (max_sy < 0.0f) max_sy = 0.0f;
            ss->scroll_x = st->scroll_x ? clampf(ss->scroll_x, 0.0f, max_sx) : 0.0f;
            ss->scroll_y = st->scroll_y ? clampf(ss->scroll_y, 0.0f, max_sy) : 0.0f;
            sx = ss->scroll_x;
            sy = ss->scroll_y;
        }
    }
    n->scroll_x = sx;
    n->scroll_y = sy;

    if (n->child_count == 0) {
        return;
    }

    bool is_row = (st->dir == FLANGE_DIR_ROW);
    float main_avail = is_row ? inner_w : inner_h;
    float cross_avail = is_row ? inner_h : inner_w;
    float total_gap = (n->child_count > 1u)
        ? st->gap * (float)(n->child_count - 1u)
        : 0.0f;

    float used_main = total_gap;
    float total_grow = 0.0f;
    float total_shrink_weight = 0.0f;

    for (uint32_t c = n->first_child; c != FLANGE_NODE_NONE;
         c = layout->nodes[c].next_sibling) {
        FlangeLayoutNode *ch = &layout->nodes[c];
        float base = is_row ? ch->measured_w : ch->measured_h;
        used_main += base;
        if (ch->style.grow > 0.0f) {
            total_grow += ch->style.grow;
        }
        if (ch->style.shrink > 0.0f) {
            total_shrink_weight += ch->style.shrink * base;
        }
    }

    float free_space = main_avail - used_main;

    /* Se não há flex-shrink explícito e o conteúdo excede o container,
       permite que filhos flexíveis (grow > 0) ou roláveis absorvam o déficit. */
    float auto_shrink_total = 0.0f;
    if (free_space < 0.0f && total_shrink_weight == 0.0f) {
        for (uint32_t c = n->first_child; c != FLANGE_NODE_NONE;
             c = layout->nodes[c].next_sibling) {
            const FlangeLayoutNode *ch = &layout->nodes[c];
            bool flex_or_scroll = (ch->style.grow > 0.0f) ||
                (is_row ? ch->style.scroll_x : ch->style.scroll_y);
            if (flex_or_scroll) {
                float w = (ch->style.grow > 0.0f) ? ch->style.grow : 1.0f;
                auto_shrink_total += w;
            }
        }
    }

    /* Calcula posição inicial ao longo do eixo principal e espaçamento extra (justify) */
    float extra_gap = 0.0f;
    float start_offset = 0.0f;
    if (free_space > 0.0f && total_grow == 0.0f) {
        switch (st->justify) {
            case FLANGE_ALIGN_CENTER:
                start_offset = free_space * 0.5f;
                break;
            case FLANGE_ALIGN_END:
                start_offset = free_space;
                break;
            case FLANGE_ALIGN_SPACE_BETWEEN:
                if (n->child_count > 1u) {
                    extra_gap = free_space / (float)(n->child_count - 1u);
                }
                break;
            case FLANGE_ALIGN_SPACE_AROUND:
                if (n->child_count > 0u) {
                    extra_gap = free_space / (float)n->child_count;
                    start_offset = extra_gap * 0.5f;
                }
                break;
            default:
                break;
        }
    }

    float cursor_main = (is_row ? (inner_x - sx) : (inner_y - sy)) + start_offset;
    float cross_origin = is_row ? (inner_y - sy) : (inner_x - sx);

    for (uint32_t c = n->first_child; c != FLANGE_NODE_NONE;
         c = layout->nodes[c].next_sibling) {
        FlangeLayoutNode *ch = &layout->nodes[c];
        float base_main  = is_row ? ch->measured_w : ch->measured_h;
        float base_cross = is_row ? ch->measured_h : ch->measured_w;

        float final_main = base_main;
        if (free_space > 0.0f && total_grow > 0.0f && ch->style.grow > 0.0f) {
            final_main += free_space * (ch->style.grow / total_grow);
        } else if (free_space < 0.0f && total_shrink_weight > 0.0f &&
                   ch->style.shrink > 0.0f) {
            float weight = ch->style.shrink * base_main;
            final_main += free_space * (weight / total_shrink_weight);
        } else if (free_space < 0.0f && total_shrink_weight == 0.0f &&
                   auto_shrink_total > 0.0f) {
            bool flex_or_scroll = (ch->style.grow > 0.0f) ||
                (is_row ? ch->style.scroll_x : ch->style.scroll_y);
            if (flex_or_scroll) {
                float w = (ch->style.grow > 0.0f) ? ch->style.grow : 1.0f;
                final_main += free_space * (w / auto_shrink_total);
            }
        }

        if (is_row) {
            final_main = apply_size_constraints(final_main,
                                                ch->style.min_width, ch->style.max_width);
        } else {
            final_main = apply_size_constraints(final_main,
                                                ch->style.min_height, ch->style.max_height);
        }

        float final_cross = base_cross;
        float cross_pos = cross_origin;
        switch (st->align) {
            case FLANGE_ALIGN_STRETCH:
                if ((is_row && ch->style.height == 0.0f) ||
                    (!is_row && ch->style.width == 0.0f)) {
                    final_cross = cross_avail;
                }
                break;
            case FLANGE_ALIGN_CENTER:
                cross_pos += (cross_avail - final_cross) * 0.5f;
                break;
            case FLANGE_ALIGN_END:
                cross_pos += (cross_avail - final_cross);
                break;
            default:
                break;
        }

        if (is_row) {
            final_cross = apply_size_constraints(final_cross,
                                                 ch->style.min_height, ch->style.max_height);
        } else {
            final_cross = apply_size_constraints(final_cross,
                                                 ch->style.min_width, ch->style.max_width);
        }

        FlangeRect crect = is_row
            ? (FlangeRect){ cursor_main, cross_pos, final_main, final_cross }
            : (FlangeRect){ cross_pos, cursor_main, final_cross, final_main };

        arrange_node(layout, c, crect, child_clip);
        cursor_main += final_main + st->gap + extra_gap;
    }
}

static void run_hit_testing(FlangeLayout *layout) {
    float mx = layout->input.mouse_x;
    float my = layout->input.mouse_y;
    bool has_scroll = (layout->input.scroll_dx != 0.0f ||
                       layout->input.scroll_dy != 0.0f);

    uint64_t best_hot = 0;
    uint32_t best_hit_node = FLANGE_NODE_NONE;
    uint32_t best_scroll_node = FLANGE_NODE_NONE;

    for (uint32_t i = 0; i < layout->node_count; i++) {
        const FlangeLayoutNode *n = &layout->nodes[i];
        if (n->style.id == 0) {
            continue;
        }
        FlangeRect hit_rect = n->rect;
        if (n->clip_id > 0 && n->clip_id < layout->clip_count) {
            hit_rect = intersect_rects(hit_rect, layout->clip_rects[n->clip_id]);
        }
        if (!point_in_rect(mx, my, hit_rect)) {
            continue;
        }
        best_hit_node = i;
        if (n->style.interactive) {
            best_hot = n->style.id;
        }
    }

    /* Propaga o scroll wheel do nó sob o cursor para o ancestral rolável mais próximo. */
    for (uint32_t cur = best_hit_node; cur != FLANGE_NODE_NONE;
         cur = layout->nodes[cur].parent) {
        if (layout->nodes[cur].style.scroll_x ||
            layout->nodes[cur].style.scroll_y) {
            best_scroll_node = cur;
            break;
        }
    }

    layout->hot_id = best_hot;

    if (layout->input.mouse_pressed) {
        layout->active_id = best_hot;
    }
    if (layout->input.mouse_released) {
        if (layout->active_id != 0 && layout->active_id == best_hot) {
            layout->clicked_id = layout->active_id;
        }
        layout->active_id = 0;
    } else if (!layout->input.mouse_down && !layout->input.mouse_pressed) {
        layout->active_id = 0;
    }

    if (has_scroll && best_scroll_node != FLANGE_NODE_NONE) {
        FlangeLayoutNode *sn = &layout->nodes[best_scroll_node];
        FlangeScrollState *ss = get_scroll_state(layout, sn->style.id);
        if (ss) {
            float inner_w = sn->rect.w - (sn->style.padding.left + sn->style.padding.right);
            float inner_h = sn->rect.h - (sn->style.padding.top + sn->style.padding.bottom);
            float max_sx = (sn->content_w > inner_w) ? (sn->content_w - inner_w) : 0.0f;
            float max_sy = (sn->content_h > inner_h) ? (sn->content_h - inner_h) : 0.0f;
            if (sn->style.scroll_x) {
                ss->scroll_x = clampf(ss->scroll_x - layout->input.scroll_dx, 0.0f, max_sx);
            }
            if (sn->style.scroll_y) {
                ss->scroll_y = clampf(ss->scroll_y - layout->input.scroll_dy, 0.0f, max_sy);
            }
            sn->scroll_x = ss->scroll_x;
            sn->scroll_y = ss->scroll_y;
            layout->scrolled_id = sn->style.id;
        }
    }
}

FlangeResult flange_layout_end(FlangeLayout *layout) {
    if (!layout || !layout->building) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (layout->stack_top != 0) {
        layout->building = false;
        return FLANGE_ERR_INVALID_ARG;
    }

    layout->building = false;
    layout->finalized = true;

    if (layout->node_count == 0) {
        return FLANGE_OK;
    }

    /* Passo 1: medição intrínseca bottom-up para todas as raízes */
    for (uint32_t i = 0; i < layout->node_count; i++) {
        if (layout->nodes[i].parent == FLANGE_NODE_NONE) {
            measure_node(layout, i);
        }
    }

    /* Passo 2: posicionamento top-down + flex + scroll + clip_rects */
    FlangeRect root_rect = { 0.0f, 0.0f, layout->viewport_w, layout->viewport_h };
    for (uint32_t i = 0; i < layout->node_count; i++) {
        if (layout->nodes[i].parent == FLANGE_NODE_NONE) {
            arrange_node(layout, i, root_rect, 0);
        }
    }

    /* Passo 3: hit-testing por uint64_t id */
    run_hit_testing(layout);
    return FLANGE_OK;
}

static const FlangeLayoutNode *find_node_by_id(const FlangeLayout *layout, uint64_t id) {
    if (!layout || !layout->finalized || id == 0) {
        return NULL;
    }
    for (uint32_t i = layout->node_count; i > 0; i--) {
        const FlangeLayoutNode *n = &layout->nodes[i - 1u];
        if (n->style.id == id) {
            return n;
        }
    }
    return NULL;
}

bool flange_layout_get_box(const FlangeLayout *layout, uint64_t id,
                           FlangeLayoutBox *out_box) {
    if (!out_box) {
        return false;
    }
    memset(out_box, 0, sizeof(*out_box));
    const FlangeLayoutNode *n = find_node_by_id(layout, id);
    if (!n) {
        return false;
    }
    out_box->rect      = n->rect;
    out_box->clip_id   = n->clip_id;
    out_box->scroll_x  = n->scroll_x;
    out_box->scroll_y  = n->scroll_y;
    out_box->content_w = n->content_w;
    out_box->content_h = n->content_h;
    out_box->hovered   = (layout->hot_id == id);
    out_box->pressed   = (layout->active_id == id);
    out_box->clicked   = (layout->clicked_id == id);
    out_box->scrolled  = (layout->scrolled_id == id);
    out_box->found     = true;
    return true;
}

bool flange_layout_is_hovered(const FlangeLayout *layout, uint64_t id) {
    return layout && layout->finalized && id != 0 && layout->hot_id == id;
}

bool flange_layout_is_pressed(const FlangeLayout *layout, uint64_t id) {
    return layout && layout->finalized && id != 0 && layout->active_id == id;
}

bool flange_layout_is_clicked(const FlangeLayout *layout, uint64_t id) {
    return layout && layout->finalized && id != 0 && layout->clicked_id == id;
}

bool flange_layout_is_scrolled(const FlangeLayout *layout, uint64_t id,
                               float *out_scroll_x, float *out_scroll_y) {
    if (!layout || !layout->finalized || id == 0 || layout->scrolled_id != id) {
        return false;
    }
    const FlangeLayoutNode *n = find_node_by_id(layout, id);
    if (n) {
        if (out_scroll_x) *out_scroll_x = n->scroll_x;
        if (out_scroll_y) *out_scroll_y = n->scroll_y;
    }
    return true;
}

const FlangeRect *flange_layout_clip_rects(const FlangeLayout *layout,
                                           uint32_t *out_count) {
    if (!layout) {
        if (out_count) *out_count = 0;
        return NULL;
    }
    if (out_count) {
        *out_count = layout->clip_count;
    }
    return layout->clip_rects;
}

uint32_t flange_layout_node_count(const FlangeLayout *layout) {
    return layout ? layout->node_count : 0;
}
