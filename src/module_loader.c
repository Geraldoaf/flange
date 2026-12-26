#include "flange_module.h"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_loadso.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct FlangeLoadedModule {
    SDL_SharedObject         *so;
    const FlangeModuleVTable *vtable;
    void                     *state;
    FlangeModuleHost          host;
};

static void module_log(const FlangeModuleHost *host,
                       FlangeModuleLogLevel level,
                       const char *msg) {
    if (host != NULL && host->log != NULL) {
        host->log(host->user_data, level, msg);
        return;
    }
    if (level >= FLANGE_LOG_WARN) {
        fprintf(stderr, "[flange_module] %s\n", msg);
    }
}

uint32_t flange_module_abi_version(void) {
    return FLANGE_MODULE_ABI_VERSION;
}

FlangeResult flange_module_load(const char *path,
                                const FlangeModuleHost *host,
                                FlangeLoadedModule **out_mod) {
    if (path == NULL || path[0] == '\0' || out_mod == NULL) {
        return FLANGE_ERR_INVALID_ARG;
    }
    *out_mod = NULL;

    SDL_SharedObject *so = SDL_LoadObject(path);
    if (so == NULL) {
        char buf[512];
        snprintf(buf, sizeof(buf), "SDL_LoadObject('%s') failed: %s",
                 path, SDL_GetError());
        module_log(host, FLANGE_LOG_ERROR, buf);
        return FLANGE_ERR_PLATFORM_INIT;
    }

    SDL_FunctionPointer sym = SDL_LoadFunction(so, FLANGE_MODULE_ENTRY_SYMBOL);
    if (sym == NULL) {
        char buf[512];
        snprintf(buf, sizeof(buf), "SDL_LoadFunction('%s') failed in '%s': %s",
                 FLANGE_MODULE_ENTRY_SYMBOL, path, SDL_GetError());
        module_log(host, FLANGE_LOG_ERROR, buf);
        SDL_UnloadObject(so);
        return FLANGE_ERR_INVALID_ARG;
    }

    FlangeModuleEntryFn entry = (FlangeModuleEntryFn)(uintptr_t)sym;
    const FlangeModuleVTable *vt = entry();
    if (vt == NULL) {
        module_log(host, FLANGE_LOG_ERROR, "Module entry returned NULL vtable");
        SDL_UnloadObject(so);
        return FLANGE_ERR_INVALID_ARG;
    }

    if (vt->abi_version != FLANGE_MODULE_ABI_VERSION) {
        char buf[256];
        snprintf(buf, sizeof(buf),
                 "Module ABI mismatch in '%s': got %u, expected %u",
                 path, vt->abi_version, FLANGE_MODULE_ABI_VERSION);
        module_log(host, FLANGE_LOG_ERROR, buf);
        SDL_UnloadObject(so);
        return FLANGE_ERR_INVALID_ARG;
    }

    if (vt->struct_size < sizeof(FlangeModuleVTable) ||
        vt->name == NULL || vt->init == NULL || vt->shutdown == NULL) {
        module_log(host, FLANGE_LOG_ERROR, "Module vtable is incomplete");
        SDL_UnloadObject(so);
        return FLANGE_ERR_INVALID_ARG;
    }

    FlangeLoadedModule *mod = calloc(1, sizeof(*mod));
    if (mod == NULL) {
        SDL_UnloadObject(so);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    mod->so = so;
    mod->vtable = vt;
    if (host != NULL) {
        mod->host = *host;
    }

    void *state = NULL;
    FlangeResult res = vt->init(host != NULL ? &mod->host : NULL, &state);
    if (res != FLANGE_OK) {
        free(mod);
        SDL_UnloadObject(so);
        return res;
    }

    mod->state = state;
    *out_mod = mod;
    return FLANGE_OK;
}

void flange_module_unload(FlangeLoadedModule *mod) {
    if (mod == NULL) {
        return;
    }
    if (mod->vtable != NULL && mod->vtable->shutdown != NULL) {
        mod->vtable->shutdown(mod->state);
        mod->state = NULL;
    }
    if (mod->so != NULL) {
        SDL_UnloadObject(mod->so);
        mod->so = NULL;
    }
    free(mod);
}

const FlangeModuleVTable *flange_module_get_vtable(const FlangeLoadedModule *mod) {
    if (mod == NULL) {
        return NULL;
    }
    return mod->vtable;
}

const void *flange_module_query_interface(const FlangeLoadedModule *mod,
                                          const char *iface_name) {
    if (mod == NULL || iface_name == NULL || mod->vtable == NULL ||
        mod->vtable->query_interface == NULL) {
        return NULL;
    }
    return mod->vtable->query_interface(mod->state, iface_name);
}
