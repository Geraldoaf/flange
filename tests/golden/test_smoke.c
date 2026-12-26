#include "flange.h"
#include "flange_events.h"
#include "flange_layout.h"
#include "flange_module.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static int g_log_calls = 0;
static void test_log_cb(FlangeLogLevel level, const char *msg, void *userdata) {
    (void)level;
    (void)msg;
    int *count = (int *)userdata;
    if (count) {
        (*count)++;
    }
}

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "CHECK failed (%s:%d): %s\n", __FILE__, __LINE__, #cond); \
        exit(1); \
    } \
} while (0)

static void test_abi_sizes(void) {
    CHECK(sizeof(FlangeQuad) == 96);
    CHECK(sizeof(FlangeGlyph) == 48);
    CHECK(sizeof(FlangeRect) == 16);
    CHECK(sizeof(FlangeColor) == 16);
    CHECK(sizeof(FlangeClip) == 32);
    CHECK(flange_abi_version() == FLANGE_ABI_VERSION);
    CHECK(flange_module_abi_version() == FLANGE_MODULE_ABI_VERSION);
    CHECK(FLANGE_QUAD_FLAG_SHADOW == (1u << 0));
    CHECK(FLANGE_QUAD_FLAG_GRADIENT == (1u << 1));
    CHECK(FLANGE_QUAD_FLAG_UNDERCURL == (1u << 2));
    CHECK(FLANGE_QUAD_FLAG_ARC == (1u << 3));

    /* Log callback & NULL-safe v2 API checks */
    flange_set_log_callback(test_log_cb, &g_log_calls);
    flange_set_log_callback(NULL, NULL);
    FlangeTextStyle ts_pos = { .letter_spacing = 0.2f };
    FlangeTextStyle ts_neg = { .letter_spacing = -0.5f };
    FlangeFontStyle fs_400 = { .weight = 400, .italic = false };
    FlangeFontStyle fs_500 = { .weight = 500, .italic = false };
    FlangeFontStyle fs_600 = { .weight = 600, .italic = true };
    CHECK(flange_text_hit_test(NULL, (FlangeHandle){0, 0}, "abc", 10.0f) == 0);
    CHECK(flange_text_hit_test_ex(NULL, (FlangeHandle){0, 0}, "abc", 10.0f, &ts_pos) == 0);
    CHECK(flange_text_cursor_x(NULL, (FlangeHandle){0, 0}, "abc", 1) == 0.0f);
    CHECK(flange_text_cursor_x_ex(NULL, (FlangeHandle){0, 0}, "abc", 1, &ts_neg) == 0.0f);
    float tw = 0.0f, th = 0.0f;
    CHECK(!flange_measure_text_ex(NULL, (FlangeHandle){0, 0}, "abc", &ts_pos, &tw, &th));
    char ebuf[32];
    CHECK(flange_ellipsize_text_ex(NULL, (FlangeHandle){0, 0}, "abc", 10.0f, &ts_neg, ebuf, sizeof(ebuf)) == 0);
    CHECK(flange_post_set_blur(NULL, true, 2.0f) == FLANGE_ERR_INVALID_ARG);
    FlangePostUniforms u = { .opacity = 1.0f };
    CHECK(flange_post_set_uniforms(NULL, &u) == FLANGE_ERR_INVALID_ARG);
    CHECK(flange_window_set_icon(NULL, 16, 16, &u) == FLANGE_ERR_INVALID_ARG);
    FlangeHandle fh = {0, 0};
    CHECK(flange_font_load_family_ex(NULL, "sans-serif", 16, 1.0f, &fs_400, &fh) == FLANGE_ERR_INVALID_ARG);
    CHECK(flange_font_load_file(NULL, "/nonexistent.ttf", 16, 1.0f, &fh) == FLANGE_ERR_INVALID_ARG);
    CHECK(flange_font_load_file_ex(NULL, "/nonexistent.ttf", 16, 1.0f, &fs_500, &fh) == FLANGE_ERR_INVALID_ARG);
    CHECK(flange_font_load_memory(NULL, (const uint8_t *)"x", 1, 16, 1.0f, &fh) == FLANGE_ERR_INVALID_ARG);
    CHECK(flange_font_load_memory_ex(NULL, (const uint8_t *)"x", 1, 16, 1.0f, &fs_600, &fh) == FLANGE_ERR_INVALID_ARG);
    CHECK(!flange_font_has_glyph(NULL, fh, 'A'));
    CHECK(flange_image_update(NULL, fh, 0, 0, &u) == FLANGE_ERR_INVALID_ARG);
    CHECK(flange_post_add_shader_spv(NULL, NULL, 0) == FLANGE_ERR_INVALID_ARG);
    CHECK(flange_post_pass_count(NULL) == 0);

    /* Wrap & multi-line NULL-safety checks */
    FlangeTextLine lines[4];
    FlangeGlyph glyphs[4];
    float total_h = 0.0f;
    CHECK(flange_wrap_text(NULL, fh, "hello world", 100.0f, lines, 4) == 0);
    CHECK(flange_wrap_text_ex(NULL, fh, "hello world", 100.0f, &ts_pos, lines, 4) == 0);
    CHECK(flange_shape_text_multiline(NULL, fh, "hello world", 0.0f, 0.0f, 100.0f,
                                      (FlangeColor){1, 1, 1, 1}, &ts_pos,
                                      glyphs, 4, &total_h) == 0);

    /* SVG rasterization & NULL-safety checks */
    static const char SVG_RED[] =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\">"
        "<rect width=\"16\" height=\"16\" fill=\"#ff0000\"/></svg>";
    uint8_t rgba[16 * 16 * 4] = {0};
    CHECK(flange_image_create_svg(NULL, (const uint8_t *)SVG_RED, sizeof(SVG_RED) - 1,
                                  16, 16, 1.0f, &fh) == FLANGE_ERR_INVALID_ARG);
    CHECK(flange_image_create_svg_file(NULL, "/nonexistent.svg", 16, 16, 1.0f, &fh) == FLANGE_ERR_INVALID_ARG);
    FlangeResult svg_res = flange_svg_rasterize((const uint8_t *)SVG_RED, sizeof(SVG_RED) - 1,
                                                16, 16, rgba, sizeof(rgba));
    CHECK(svg_res == FLANGE_OK);
    size_t center = (8u * 16u + 8u) * 4u;
    CHECK(rgba[center + 0] == 255u && rgba[center + 1] == 0u &&
          rgba[center + 2] == 0u && rgba[center + 3] == 255u);
}

static void test_layout_flexbox_and_hit(void) {
    const uint32_t max_nodes = 32;
    const uint32_t max_clips = 8;
    size_t arena_bytes = flange_layout_arena_size(max_nodes, max_clips);
    CHECK(arena_bytes > 0);

    void *arena = calloc(1, arena_bytes);
    CHECK(arena != NULL);

    FlangeLayout layout;
    CHECK(flange_layout_init(&layout, arena, arena_bytes, max_nodes, max_clips) == FLANGE_OK);

    FlangeLayoutInput input = {
        .mouse_x = 120.0f,
        .mouse_y = 40.0f,
        .mouse_down = true,
        .mouse_pressed = true,
        .mouse_released = false,
    };

    flange_layout_begin(&layout, 800.0f, 600.0f, &input);

    FlangeLayoutStyle root = {
        .id = 1,
        .dir = FLANGE_DIR_ROW,
        .padding = { 10.0f, 10.0f, 10.0f, 10.0f },
        .gap = 10.0f,
        .width = 800.0f,
        .height = 600.0f,
    };
    CHECK(flange_layout_open(&layout, &root) == FLANGE_OK);

    FlangeLayoutStyle child_a = {
        .id = 2,
        .width = 100.0f,
        .height = 50.0f,
        .interactive = true,
    };
    FlangeLayoutStyle child_b = {
        .id = 3,
        .width = 100.0f,
        .height = 50.0f,
        .interactive = true,
    };
    CHECK(flange_layout_leaf(&layout, &child_a) == FLANGE_OK);
    CHECK(flange_layout_leaf(&layout, &child_b) == FLANGE_OK);
    CHECK(flange_layout_close(&layout) == FLANGE_OK);
    CHECK(flange_layout_end(&layout) == FLANGE_OK);

    FlangeLayoutBox box_a = {0};
    FlangeLayoutBox box_b = {0};
    CHECK(flange_layout_get_box(&layout, 2, &box_a));
    CHECK(flange_layout_get_box(&layout, 3, &box_b));
    CHECK(box_a.rect.x == 10.0f && box_a.rect.y == 10.0f);
    CHECK(box_b.rect.x == 120.0f && box_b.rect.y == 10.0f);
    CHECK(flange_layout_is_hovered(&layout, 3));
    CHECK(flange_layout_is_pressed(&layout, 3));
    CHECK(!flange_layout_is_hovered(&layout, 2));

    free(arena);
}

int main(void) {
    test_abi_sizes();
    test_layout_flexbox_and_hit();
    printf("flange smoke tests passed.\n");
    return 0;
}
