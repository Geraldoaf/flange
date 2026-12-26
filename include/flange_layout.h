#ifndef FLANGE_LAYOUT_H
#define FLANGE_LAYOUT_H

#include "flange.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FLANGE_LAYOUT_MAX_DEPTH  32
#define FLANGE_LAYOUT_MAX_SCROLL 64

typedef enum {
    FLANGE_DIR_ROW    = 0,
    FLANGE_DIR_COLUMN = 1,
} FlangeLayoutDir;

typedef enum {
    FLANGE_ALIGN_START         = 0,
    FLANGE_ALIGN_CENTER        = 1,
    FLANGE_ALIGN_END           = 2,
    FLANGE_ALIGN_STRETCH       = 3, /* cross axis */
    FLANGE_ALIGN_SPACE_BETWEEN = 4, /* main axis */
    FLANGE_ALIGN_SPACE_AROUND  = 5, /* main axis */
} FlangeLayoutAlign;

typedef struct {
    float top;
    float right;
    float bottom;
    float left;
} FlangePadding;

typedef struct {
    uint64_t          id;
    FlangeLayoutDir   dir;
    FlangeLayoutAlign justify;
    FlangeLayoutAlign align;
    FlangePadding     padding;
    float             gap;
    float             width;       /* >0 fixed; 0 = auto/content or grow */
    float             height;      /* >0 fixed; 0 = auto/content or grow */
    float             min_width;
    float             min_height;
    float             max_width;   /* 0 = unbounded */
    float             max_height;  /* 0 = unbounded */
    float             grow;
    float             shrink;
    bool              scroll_x;
    bool              scroll_y;
    bool              interactive;
} FlangeLayoutStyle;

typedef struct {
    float mouse_x;
    float mouse_y;
    float scroll_dx;
    float scroll_dy;
    bool  mouse_down;
    bool  mouse_pressed;
    bool  mouse_released;
} FlangeLayoutInput;

typedef struct {
    FlangeRect rect;
    uint32_t   clip_id;   /* 0 = sem clip; >0 = índice em clip_rects[] */
    float      scroll_x;
    float      scroll_y;
    float      content_w;
    float      content_h;
    bool       hovered;
    bool       pressed;
    bool       clicked;
    bool       scrolled;
    bool       found;
} FlangeLayoutBox;

typedef struct {
    uint64_t id;
    float    scroll_x;
    float    scroll_y;
    bool     used;
} FlangeScrollState;

typedef struct FlangeLayoutNode FlangeLayoutNode;

typedef struct {
    FlangeLayoutNode *nodes;
    uint32_t          node_cap;
    uint32_t          node_count;

    FlangeRect       *clip_rects;
    uint32_t          clip_cap;
    uint32_t          clip_count;

    uint32_t          stack[FLANGE_LAYOUT_MAX_DEPTH];
    uint32_t          stack_top;

    float             viewport_w;
    float             viewport_h;
    FlangeLayoutInput input;
    bool              building;
    bool              finalized;

    uint64_t          hot_id;
    uint64_t          active_id;
    uint64_t          clicked_id;
    uint64_t          scrolled_id;

    FlangeScrollState scroll_states[FLANGE_LAYOUT_MAX_SCROLL];
} FlangeLayout;

/* Calcula o tamanho mínimo da arena (em bytes) para comportar max_nodes e max_clips. */
size_t flange_layout_arena_size(uint32_t max_nodes, uint32_t max_clips);

/* Inicializa o layout usando uma arena de propriedade do caller (zero malloc por frame). */
FlangeResult flange_layout_init(FlangeLayout *layout, void *arena, size_t arena_bytes,
                                uint32_t max_nodes, uint32_t max_clips);

/* Inicia um novo frame de layout. */
void flange_layout_begin(FlangeLayout *layout, float viewport_w, float viewport_h,
                         const FlangeLayoutInput *input);

/* Abre um container (empilha na árvore). */
FlangeResult flange_layout_open(FlangeLayout *layout, const FlangeLayoutStyle *style);

/* Fecha o container atual. */
FlangeResult flange_layout_close(FlangeLayout *layout);

/* Adiciona um nó folha (sem filhos). */
FlangeResult flange_layout_leaf(FlangeLayout *layout, const FlangeLayoutStyle *style);

/* Resolve tamanhos, posições, scroll, clip_rects e hit-testing. */
FlangeResult flange_layout_end(FlangeLayout *layout);

/* Consultas pós-layout por id (uint64_t). */
bool flange_layout_get_box(const FlangeLayout *layout, uint64_t id,
                           FlangeLayoutBox *out_box);
bool flange_layout_is_hovered(const FlangeLayout *layout, uint64_t id);
bool flange_layout_is_pressed(const FlangeLayout *layout, uint64_t id);
bool flange_layout_is_clicked(const FlangeLayout *layout, uint64_t id);
bool flange_layout_is_scrolled(const FlangeLayout *layout, uint64_t id,
                               float *out_scroll_x, float *out_scroll_y);

const FlangeRect *flange_layout_clip_rects(const FlangeLayout *layout,
                                           uint32_t *out_count);
uint32_t          flange_layout_node_count(const FlangeLayout *layout);

#ifdef __cplusplus
}
#endif

#endif /* FLANGE_LAYOUT_H */
