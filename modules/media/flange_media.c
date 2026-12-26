#include "flange_module.h"

#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_init.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef FLANGE_MEDIA_HAS_FFMPEG
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
#define FLANGE_MODULE_EXPORT __attribute__((visibility("default")))
#else
#define FLANGE_MODULE_EXPORT
#endif

typedef struct {
    FlangeModuleHost host;
} MediaState;

struct FlangeMediaPlayer {
    SDL_AudioStream *stream;
    FlangeAudioSpec  spec;
};

static FlangeResult media_audio_open(void *state, const FlangeAudioSpec *spec,
                                     FlangeMediaPlayer **out_player) {
    (void)state;
    if (spec == NULL || out_player == NULL || spec->channels <= 0 || spec->sample_rate <= 0) {
        return FLANGE_ERR_INVALID_ARG;
    }
    *out_player = NULL;

    SDL_AudioSpec sdl_src;
    memset(&sdl_src, 0, sizeof(sdl_src));
    sdl_src.format = (spec->format == FLANGE_AUDIO_FMT_F32) ? SDL_AUDIO_F32 : SDL_AUDIO_S16;
    sdl_src.channels = spec->channels;
    sdl_src.freq = spec->sample_rate;

    (void)SDL_InitSubSystem(SDL_INIT_AUDIO);
    SDL_AudioStream *stream = SDL_OpenAudioDeviceStream(
        SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &sdl_src, NULL, NULL);
    if (stream != NULL) {
        (void)SDL_ResumeAudioStreamDevice(stream);
    } else {
        /* Fallback headless caso nao haja dispositivo de audio disponivel */
        stream = SDL_CreateAudioStream(&sdl_src, &sdl_src);
    }
    if (stream == NULL) {
        return FLANGE_ERR_PLATFORM_INIT;
    }

    FlangeMediaPlayer *player = calloc(1, sizeof(*player));
    if (player == NULL) {
        SDL_DestroyAudioStream(stream);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    player->stream = stream;
    player->spec = *spec;
    *out_player = player;
    return FLANGE_OK;
}

static FlangeResult media_audio_push_pcm(FlangeMediaPlayer *player,
                                         const void *samples, size_t byte_len) {
    if (player == NULL || player->stream == NULL || samples == NULL) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (byte_len == 0) {
        return FLANGE_OK;
    }
    if (byte_len > (size_t)INT32_MAX) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (!SDL_PutAudioStreamData(player->stream, samples, (int)byte_len)) {
        return FLANGE_ERR_PLATFORM_INIT;
    }
    return FLANGE_OK;
}

static void media_audio_clear(FlangeMediaPlayer *player) {
    if (player != NULL && player->stream != NULL) {
        SDL_ClearAudioStream(player->stream);
    }
}

static void media_audio_close(FlangeMediaPlayer *player) {
    if (player == NULL) {
        return;
    }
    if (player->stream != NULL) {
        SDL_DestroyAudioStream(player->stream);
        player->stream = NULL;
    }
    free(player);
}

static FlangeResult media_probe(void *state, const char *path_utf8,
                                FlangeMediaInfo *out_info) {
    (void)state;
    if (path_utf8 == NULL || path_utf8[0] == '\0' || out_info == NULL) {
        return FLANGE_ERR_INVALID_ARG;
    }
    memset(out_info, 0, sizeof(*out_info));

#ifdef FLANGE_MEDIA_HAS_FFMPEG
    AVFormatContext *fmt_ctx = NULL;
    if (avformat_open_input(&fmt_ctx, path_utf8, NULL, NULL) < 0) {
        return FLANGE_ERR_PLATFORM_INIT;
    }
    if (avformat_find_stream_info(fmt_ctx, NULL) < 0) {
        avformat_close_input(&fmt_ctx);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    if (fmt_ctx->duration > 0) {
        out_info->duration_sec = (double)fmt_ctx->duration / (double)AV_TIME_BASE;
    }

    for (unsigned int i = 0; i < fmt_ctx->nb_streams; ++i) {
        const AVCodecParameters *par = fmt_ctx->streams[i]->codecpar;
        if (par->codec_type == AVMEDIA_TYPE_VIDEO && !out_info->has_video) {
            out_info->has_video = true;
            out_info->width  = (uint32_t)(par->width > 0 ? par->width : 0);
            out_info->height = (uint32_t)(par->height > 0 ? par->height : 0);
        } else if (par->codec_type == AVMEDIA_TYPE_AUDIO) {
            out_info->has_audio = true;
        }
    }

    avformat_close_input(&fmt_ctx);
    return FLANGE_OK;
#else
    (void)path_utf8;
    return FLANGE_ERR_PLATFORM_INIT;
#endif
}

static const FlangeMediaInterface k_media_iface = {
    .struct_size    = (uint32_t)sizeof(FlangeMediaInterface),
#ifdef FLANGE_MEDIA_HAS_FFMPEG
    .has_ffmpeg     = true,
#else
    .has_ffmpeg     = false,
#endif
    .has_vaapi      = false,
    .audio_open     = media_audio_open,
    .audio_push_pcm = media_audio_push_pcm,
    .audio_clear    = media_audio_clear,
    .audio_close    = media_audio_close,
    .media_probe    = media_probe,
};

static FlangeResult media_init(const FlangeModuleHost *host, void **out_state) {
    if (out_state == NULL) {
        return FLANGE_ERR_INVALID_ARG;
    }
    MediaState *ms = calloc(1, sizeof(*ms));
    if (ms == NULL) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    if (host != NULL) {
        ms->host = *host;
    }
    *out_state = ms;
    return FLANGE_OK;
}

static void media_shutdown(void *state) {
    free(state);
}

static const void *media_query_interface(void *state, const char *iface_name) {
    (void)state;
    if (iface_name != NULL && strcmp(iface_name, FLANGE_MEDIA_INTERFACE_NAME) == 0) {
        return &k_media_iface;
    }
    return NULL;
}

static const FlangeModuleVTable k_media_vtable = {
    .abi_version     = FLANGE_MODULE_ABI_VERSION,
    .struct_size     = (uint32_t)sizeof(FlangeModuleVTable),
    .kind            = FLANGE_MODULE_KIND_MEDIA,
    .name            = "flange_media",
    .version         = "0.1.0",
    .init            = media_init,
    .shutdown        = media_shutdown,
    .query_interface = media_query_interface,
};

FLANGE_MODULE_EXPORT const FlangeModuleVTable *flange_module_entry(void) {
    return &k_media_vtable;
}
