#include "flange.h"
#include <stdio.h>
#include <stdlib.h>

#ifdef FLANGE_HAS_SVG
#include <cairo/cairo.h>
#include <librsvg/rsvg.h>
#endif

static uint8_t unpremultiply_channel(uint32_t c, uint32_t a) {
    uint32_t v = (c * 255u + a / 2u) / a;
    return (v > 255u) ? 255u : (uint8_t)v;
}

FlangeResult flange_svg_rasterize(const uint8_t *svg_data,
                                  size_t svg_size,
                                  uint32_t width,
                                  uint32_t height,
                                  uint8_t *out_rgba,
                                  size_t out_cap_bytes) {
    if (!svg_data || svg_size == 0 || width == 0 || height == 0 || !out_rgba) {
        return FLANGE_ERR_INVALID_ARG;
    }

    size_t w_sz = (size_t)width;
    size_t h_sz = (size_t)height;
    if (w_sz > SIZE_MAX / 4u || h_sz > (SIZE_MAX / 4u) / w_sz) {
        return FLANGE_ERR_INVALID_ARG;
    }
    size_t needed = w_sz * h_sz * 4u;
    if (out_cap_bytes < needed) {
        return FLANGE_ERR_INVALID_ARG;
    }

#ifdef FLANGE_HAS_SVG
    GError *err = NULL;
    RsvgHandle *handle = rsvg_handle_new_from_data(svg_data, svg_size, &err);
    if (!handle) {
        if (err) {
            g_error_free(err);
        }
        return FLANGE_ERR_PLATFORM_INIT;
    }

    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)width, (int)height);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(surface);
        g_object_unref(handle);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    cairo_t *cr = cairo_create(surface);
    if (cairo_status(cr) != CAIRO_STATUS_SUCCESS) {
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        g_object_unref(handle);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    RsvgRectangle viewport = {
        .x = 0.0,
        .y = 0.0,
        .width = (double)width,
        .height = (double)height,
    };

    gboolean rendered = rsvg_handle_render_document(handle, cr, &viewport, &err);
    if (!rendered) {
        if (err) {
            g_error_free(err);
        }
        cairo_destroy(cr);
        cairo_surface_destroy(surface);
        g_object_unref(handle);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    cairo_surface_flush(surface);
    const unsigned char *src_data = cairo_image_surface_get_data(surface);
    int stride = cairo_image_surface_get_stride(surface);

    for (uint32_t y = 0; y < height; y++) {
        const uint32_t *src_row = (const uint32_t *)(src_data + (size_t)y * (size_t)stride);
        uint8_t *dst_row = out_rgba + (size_t)y * w_sz * 4u;
        for (uint32_t x = 0; x < width; x++) {
            uint32_t px = src_row[x];
            uint32_t a = (px >> 24) & 0xFFu;
            uint32_t r = (px >> 16) & 0xFFu;
            uint32_t g = (px >> 8)  & 0xFFu;
            uint32_t b =  px        & 0xFFu;
            if (a == 0u) {
                dst_row[x * 4u + 0u] = 0u;
                dst_row[x * 4u + 1u] = 0u;
                dst_row[x * 4u + 2u] = 0u;
                dst_row[x * 4u + 3u] = 0u;
            } else if (a == 255u) {
                dst_row[x * 4u + 0u] = (uint8_t)r;
                dst_row[x * 4u + 1u] = (uint8_t)g;
                dst_row[x * 4u + 2u] = (uint8_t)b;
                dst_row[x * 4u + 3u] = 255u;
            } else {
                dst_row[x * 4u + 0u] = unpremultiply_channel(r, a);
                dst_row[x * 4u + 1u] = unpremultiply_channel(g, a);
                dst_row[x * 4u + 2u] = unpremultiply_channel(b, a);
                dst_row[x * 4u + 3u] = (uint8_t)a;
            }
        }
    }

    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    g_object_unref(handle);
    return FLANGE_OK;
#else
    (void)needed;
    return FLANGE_ERR_PLATFORM_INIT;
#endif
}

FlangeResult flange_image_create_svg(FlangeContext *ctx,
                                     const uint8_t *svg_data,
                                     size_t svg_size,
                                     uint32_t logical_w,
                                     uint32_t logical_h,
                                     float display_scale,
                                     FlangeHandle *out_handle) {
    if (!ctx || !svg_data || svg_size == 0 || logical_w == 0 || logical_h == 0 || !out_handle) {
        return FLANGE_ERR_INVALID_ARG;
    }

    float scale = (display_scale >= 0.25f) ? display_scale : 1.0f;
    float fw = (float)logical_w * scale + 0.5f;
    float fh = (float)logical_h * scale + 0.5f;
    uint32_t phys_w = (fw < 1.0f) ? 1u : (uint32_t)fw;
    uint32_t phys_h = (fh < 1.0f) ? 1u : (uint32_t)fh;

    size_t w_sz = (size_t)phys_w;
    size_t h_sz = (size_t)phys_h;
    if (w_sz > SIZE_MAX / 4u || h_sz > (SIZE_MAX / 4u) / w_sz) {
        return FLANGE_ERR_INVALID_ARG;
    }
    size_t bytes = w_sz * h_sz * 4u;

    uint8_t *rgba = malloc(bytes);
    if (!rgba) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    FlangeResult res = flange_svg_rasterize(svg_data, svg_size, phys_w, phys_h, rgba, bytes);
    if (res == FLANGE_OK) {
        res = flange_image_create(ctx, phys_w, phys_h, rgba, out_handle);
    }

    free(rgba);
    return res;
}

FlangeResult flange_image_create_svg_file(FlangeContext *ctx,
                                          const char *path,
                                          uint32_t logical_w,
                                          uint32_t logical_h,
                                          float display_scale,
                                          FlangeHandle *out_handle) {
    if (!ctx || !path || !path[0] || logical_w == 0 || logical_h == 0 || !out_handle) {
        return FLANGE_ERR_INVALID_ARG;
    }

    FILE *f = fopen(path, "rb");
    if (!f) {
        return FLANGE_ERR_PLATFORM_INIT;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return FLANGE_ERR_PLATFORM_INIT;
    }
    long file_size = ftell(f);
    if (file_size <= 0) {
        fclose(f);
        return FLANGE_ERR_PLATFORM_INIT;
    }
    rewind(f);

    uint8_t *buf = malloc((size_t)file_size);
    if (!buf) {
        fclose(f);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    size_t nread = fread(buf, 1, (size_t)file_size, f);
    fclose(f);
    if (nread != (size_t)file_size) {
        free(buf);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    FlangeResult res = flange_image_create_svg(ctx, buf, nread, logical_w, logical_h,
                                               display_scale, out_handle);
    free(buf);
    return res;
}
