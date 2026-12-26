#ifndef FLANGE_MODULE_H
#define FLANGE_MODULE_H

#include "flange.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * ABI version of the dynamic module vtable contract.
 * Bump this whenever FlangeModuleHost, FlangeModuleVTable, or any standard
 * interface struct changes layout or semantics incompatibly.
 */
#define FLANGE_MODULE_ABI_VERSION 1u

/** Single exported symbol required from every libflange_*.so module. */
#define FLANGE_MODULE_ENTRY_SYMBOL "flange_module_entry"

/** Standard interface identifiers returned by query_interface(). */
#define FLANGE_TEX_INTERFACE_NAME   "flange.tex.v1"
#define FLANGE_MEDIA_INTERFACE_NAME "flange.media.v1"

typedef enum {
    FLANGE_MODULE_KIND_CUSTOM = 0,
    FLANGE_MODULE_KIND_TEX    = 1,
    FLANGE_MODULE_KIND_MEDIA  = 2,
} FlangeModuleKind;

typedef enum {
    FLANGE_LOG_DEBUG = 0,
    FLANGE_LOG_INFO  = 1,
    FLANGE_LOG_WARN  = 2,
    FLANGE_LOG_ERROR = 3,
} FlangeModuleLogLevel;

/**
 * Host callbacks supplied by libflange (or the host app) when initializing a
 * dynamically loaded module. All pointers may be NULL except when required by
 * a specific module interface.
 */
typedef struct {
    void *user_data;
    void (*log)(void *user_data, FlangeModuleLogLevel level, const char *msg);
    void *(*alloc)(void *user_data, size_t size, size_t align);
    void (*free)(void *user_data, void *ptr);
    uint32_t (*shape_text)(void *user_data, const char *utf8,
                           float x, float baseline_y, FlangeColor color,
                           FlangeGlyph *out_glyphs, uint32_t max_glyphs);
} FlangeModuleHost;

/**
 * VTable returned by the single exported symbol `flange_module_entry`.
 * The host verifies `abi_version == FLANGE_MODULE_ABI_VERSION` and
 * `struct_size >= sizeof(FlangeModuleVTable)` before calling `init`.
 */
typedef struct {
    uint32_t         abi_version;
    uint32_t         struct_size;
    FlangeModuleKind kind;
    const char      *name;
    const char      *version;

    FlangeResult (*init)(const FlangeModuleHost *host, void **out_state);
    void         (*shutdown)(void *state);
    const void  *(*query_interface)(void *state, const char *iface_name);
} FlangeModuleVTable;

typedef const FlangeModuleVTable *(*FlangeModuleEntryFn)(void);

/** Opaque handle representing a dynamically loaded module instance. */
typedef struct FlangeLoadedModule FlangeLoadedModule;

/* -------------------------------------------------------------------------- */
/* Core loader API (implemented in src/module_loader.c using SDL_LoadObject)  */
/* -------------------------------------------------------------------------- */

uint32_t flange_module_abi_version(void);

FlangeResult flange_module_load(const char *path,
                                const FlangeModuleHost *host,
                                FlangeLoadedModule **out_mod);

void flange_module_unload(FlangeLoadedModule *mod);

const FlangeModuleVTable *flange_module_get_vtable(const FlangeLoadedModule *mod);

const void *flange_module_query_interface(const FlangeLoadedModule *mod,
                                          const char *iface_name);

/* -------------------------------------------------------------------------- */
/* Optional module interface: libflange_tex.so ("flange.tex.v1")              */
/* -------------------------------------------------------------------------- */

typedef struct {
    float x;
    float y;
    float font_size_px;
    FlangeColor color;
    uint32_t clip_id;
} FlangeTexLayoutParams;

typedef struct {
    uint32_t quads_written;
    uint32_t glyphs_written;
    float    width;
    float    height;
    float    ascent;
    float    descent;
} FlangeTexMetrics;

typedef struct {
    uint32_t struct_size;
    bool     has_ot_math;

    /**
     * Parses a lightweight LaTeX math subset (text, Greek aliases, _, ^,
     * \frac{num}{den}, \sqrt{body}) and emits FlangeQuad / FlangeGlyph
     * primitives directly into caller-owned buffers.
     */
    FlangeResult (*layout_math)(void *state,
                                const char *latex_utf8,
                                const FlangeTexLayoutParams *params,
                                FlangeQuad *out_quads, uint32_t max_quads,
                                FlangeGlyph *out_glyphs, uint32_t max_glyphs,
                                FlangeTexMetrics *out_metrics);

    /**
     * Optional OpenType MATH table constant query (returns 0 if unavailable
     * or if hb_face is NULL).
     */
    float (*get_math_constant)(void *state, const void *hb_face,
                               uint32_t constant_id, float font_size_px);
} FlangeTexInterface;

/* -------------------------------------------------------------------------- */
/* Optional module interface: libflange_media.so ("flange.media.v1")          */
/* -------------------------------------------------------------------------- */

typedef enum {
    FLANGE_AUDIO_FMT_S16 = 0,
    FLANGE_AUDIO_FMT_F32 = 1,
} FlangeAudioFormat;

typedef struct {
    FlangeAudioFormat format;
    int               channels;
    int               sample_rate;
} FlangeAudioSpec;

typedef struct {
    uint32_t width;
    uint32_t height;
    double   duration_sec;
    bool     has_video;
    bool     has_audio;
    bool     hwaccel_vaapi;
} FlangeMediaInfo;

typedef struct FlangeMediaPlayer FlangeMediaPlayer;

typedef struct {
    uint32_t struct_size;
    bool     has_ffmpeg;
    bool     has_vaapi;

    FlangeResult (*audio_open)(void *state, const FlangeAudioSpec *spec,
                               FlangeMediaPlayer **out_player);
    FlangeResult (*audio_push_pcm)(FlangeMediaPlayer *player,
                                   const void *samples, size_t byte_len);
    void         (*audio_clear)(FlangeMediaPlayer *player);
    void         (*audio_close)(FlangeMediaPlayer *player);

    /**
     * Probes container metadata via FFmpeg when built with libavformat/libavcodec.
     * Returns FLANGE_ERR_PLATFORM_INIT if FFmpeg support is not compiled in.
     */
    FlangeResult (*media_probe)(void *state, const char *path_utf8,
                                FlangeMediaInfo *out_info);
} FlangeMediaInterface;

#ifdef __cplusplus
}
#endif

#endif /* FLANGE_MODULE_H */
