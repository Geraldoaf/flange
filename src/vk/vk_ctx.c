#include "vk_internal.h"
#include <SDL3/SDL_vulkan.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define FLANGE_MAX_PIPELINE_CACHE_BYTES (64u * 1024u * 1024u)

bool flange_vk_find_memory_type(VkPhysicalDevice phys, uint32_t type_bits,
                                VkMemoryPropertyFlags props, uint32_t *out_idx) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
        if ((type_bits & (1u << i)) &&
            (mp.memoryTypes[i].propertyFlags & props) == props) {
            *out_idx = i;
            return true;
        }
    }
    return false;
}

bool flange_vk_create_mapped_buffer(FlangeVk *vk, VkDeviceSize size, VkBufferUsageFlags usage,
                                    VkBuffer *out_buf, VkDeviceMemory *out_mem, void **out_ptr) {
    *out_buf = VK_NULL_HANDLE;
    *out_mem = VK_NULL_HANDLE;
    *out_ptr = NULL;

    VkBufferCreateInfo bci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (vkCreateBuffer(vk->device, &bci, NULL, out_buf) != VK_SUCCESS) {
        return false;
    }

    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(vk->device, *out_buf, &req);

    uint32_t mem_idx = 0;
    VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                                | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    if (!flange_vk_find_memory_type(vk->physical_device, req.memoryTypeBits, flags, &mem_idx)) {
        vkDestroyBuffer(vk->device, *out_buf, NULL);
        *out_buf = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = mem_idx,
    };
    if (vkAllocateMemory(vk->device, &mai, NULL, out_mem) != VK_SUCCESS) {
        vkDestroyBuffer(vk->device, *out_buf, NULL);
        *out_buf = VK_NULL_HANDLE;
        return false;
    }
    if (vkBindBufferMemory(vk->device, *out_buf, *out_mem, 0) != VK_SUCCESS) {
        vkDestroyBuffer(vk->device, *out_buf, NULL);
        vkFreeMemory(vk->device, *out_mem, NULL);
        *out_buf = VK_NULL_HANDLE;
        *out_mem = VK_NULL_HANDLE;
        return false;
    }
    if (vkMapMemory(vk->device, *out_mem, 0, size, 0, out_ptr) != VK_SUCCESS) {
        vkDestroyBuffer(vk->device, *out_buf, NULL);
        vkFreeMemory(vk->device, *out_mem, NULL);
        *out_buf = VK_NULL_HANDLE;
        *out_mem = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

bool flange_vk_load_spv(VkDevice device, const char *path, VkShaderModule *out_mod) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "flange: nao foi possivel abrir shader: %s\n", path);
        return false;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return false;
    }
    long size = ftell(f);
    if (size <= 0 || (size % 4) != 0) {
        fclose(f);
        return false;
    }
    rewind(f);

    uint32_t *code = malloc((size_t)size);
    if (!code) {
        fclose(f);
        return false;
    }
    bool ok = (fread(code, 1, (size_t)size, f) == (size_t)size);
    fclose(f);

    if (ok) {
        VkShaderModuleCreateInfo ci = {
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = (size_t)size,
            .pCode = code,
        };
        ok = (vkCreateShaderModule(device, &ci, NULL, out_mod) == VK_SUCCESS);
    }
    free(code);
    return ok;
}

bool flange_vk_is_format_srgb(VkFormat fmt) {
    switch (fmt) {
        case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_A8B8G8R8_SRGB_PACK32:
            return true;
        default:
            return false;
    }
}

void flange_vk_logical_viewport(const FlangeVk *vk, float *out_w, float *out_h) {
    int lw = 0, lh = 0;
    if (vk && vk->window) {
        SDL_GetWindowSize(vk->window, &lw, &lh);
    }
    if (lw > 0 && lh > 0) {
        *out_w = (float)lw;
        *out_h = (float)lh;
    } else {
        *out_w = (float)vk->swapchain_extent.width;
        *out_h = (float)vk->swapchain_extent.height;
    }
}

uint32_t flange_vk_upload_clips(FlangeVk *vk, uint32_t frame_idx, const FlangeFrameDesc *frame) {
    if (!vk || !vk->clip_mapped[frame_idx]) {
        return 0;
    }
    vk->clip_count[frame_idx] = 0;

    if (!frame || !frame->data || frame->clip_count == 0) {
        return 0;
    }

    uint32_t count = frame->clip_count;
    if (count > FLANGE_MAX_CLIPS) {
        count = FLANGE_MAX_CLIPS;
    }

    /* Validação overflow-safe em size_t contra buffer over-read na arena */
    size_t count_sz = (size_t)count;
    if (count_sz > SIZE_MAX / sizeof(FlangeRect)) {
        return 0;
    }
    size_t offset = (size_t)frame->clip_offset;
    size_t bytes = count_sz * sizeof(FlangeRect);
    size_t arena_size = (size_t)frame->size;
    if (offset > arena_size || bytes > (arena_size - offset)) {
        return 0;
    }

    const uint8_t *base = (const uint8_t *)frame->data;
    const FlangeRect *src_rects = (const FlangeRect *)(base + offset);
    FlangeClip *dst = (FlangeClip *)vk->clip_mapped[frame_idx];
    for (uint32_t i = 0; i < count; i++) {
        dst[i].rect = src_rects[i];
        dst[i].corner_radii[0] = 0.0f;
        dst[i].corner_radii[1] = 0.0f;
        dst[i].corner_radii[2] = 0.0f;
        dst[i].corner_radii[3] = 0.0f;
    }

    if (frame->clip_radii_count > 0) {
        uint32_t r_count = frame->clip_radii_count;
        if (r_count > count) {
            r_count = count;
        }
        size_t r_stride = 4u * sizeof(float);
        size_t r_count_sz = (size_t)r_count;
        size_t r_offset = (size_t)frame->clip_radii_offset;
        if (r_count_sz <= SIZE_MAX / r_stride) {
            size_t r_bytes = r_count_sz * r_stride;
            if (r_offset <= arena_size && r_bytes <= (arena_size - r_offset)) {
                const float *src_radii = (const float *)(base + r_offset);
                for (uint32_t i = 0; i < r_count; i++) {
                    dst[i].corner_radii[0] = src_radii[i * 4u + 0u];
                    dst[i].corner_radii[1] = src_radii[i * 4u + 1u];
                    dst[i].corner_radii[2] = src_radii[i * 4u + 2u];
                    dst[i].corner_radii[3] = src_radii[i * 4u + 3u];
                }
            }
        }
    }

    vk->clip_count[frame_idx] = count;
    return count;
}

void flange_vk_read_timestamps_for_frame(FlangeVk *vk, uint32_t frame_idx) {
    if (!vk || !vk->ts_supported || !vk->ts_pool || !vk->ts_frame_submitted[frame_idx]) {
        return;
    }

    uint64_t values[FLANGE_VK_TS_PER_FRAME] = {0};
    uint32_t first_query = frame_idx * FLANGE_VK_TS_PER_FRAME;
    VkResult res = vkGetQueryPoolResults(
        vk->device, vk->ts_pool, first_query, FLANGE_VK_TS_PER_FRAME,
        sizeof(values), values, sizeof(uint64_t),
        VK_QUERY_RESULT_64_BIT);
    if (res != VK_SUCCESS) {
        return;
    }

    double ns_to_us = (double)vk->ts_period_ns * 0.001;
    vk->last_timestamps.total_us = (values[1] >= values[0]) ? (double)(values[1] - values[0]) * ns_to_us : 0.0;
    vk->last_timestamps.quads_us = (values[3] >= values[2]) ? (double)(values[3] - values[2]) * ns_to_us : 0.0;
    vk->last_timestamps.text_us  = (values[5] >= values[4]) ? (double)(values[5] - values[4]) * ns_to_us : 0.0;
    vk->last_timestamps.post_us  = (values[7] >= values[6]) ? (double)(values[7] - values[6]) * ns_to_us : 0.0;
    vk->last_timestamps.images_us = 0.0;
    vk->last_timestamps.valid = true;
}

FlangeResult flange_vk_get_gpu_timestamps(const FlangeVk *vk, FlangeVkTimestamps *out) {
    if (!vk || !out) {
        return FLANGE_ERR_INVALID_ARG;
    }
    *out = vk->last_timestamps;
    return FLANGE_OK;
}

static bool get_pipeline_cache_path(char *out_dir, size_t dir_cap,
                                    char *out_file, size_t file_cap) {
    const char *xdg = getenv("XDG_CACHE_HOME");
    int n_dir = 0;
    if (xdg && xdg[0] != '\0') {
        n_dir = snprintf(out_dir, dir_cap, "%s/flange", xdg);
    } else {
        const char *home = getenv("HOME");
        if (!home || home[0] == '\0') {
            return false;
        }
        n_dir = snprintf(out_dir, dir_cap, "%s/.cache/flange", home);
    }
    if (n_dir <= 0 || (size_t)n_dir >= dir_cap) {
        return false;
    }

    int n_file = snprintf(out_file, file_cap, "%s/pipeline.cache", out_dir);
    return n_file > 0 && (size_t)n_file < file_cap;
}

static bool mkdir_p_dir(const char *dir) {
    char tmp[512];
    int len = snprintf(tmp, sizeof(tmp), "%s", dir);
    if (len <= 0 || (size_t)len >= sizeof(tmp)) {
        return false;
    }
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
                return false;
            }
            *p = '/';
        }
    }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST;
}

static void pipeline_cache_load(FlangeVk *vk) {
    char dir[512];
    char path[600];
    uint8_t *data = NULL;
    size_t data_size = 0;

    if (get_pipeline_cache_path(dir, sizeof(dir), path, sizeof(path))) {
        FILE *f = fopen(path, "rb");
        if (f) {
            if (fseek(f, 0, SEEK_END) == 0) {
                long sz = ftell(f);
                if (sz > 0 && (size_t)sz <= FLANGE_MAX_PIPELINE_CACHE_BYTES) {
                    rewind(f);
                    data = malloc((size_t)sz);
                    if (data && fread(data, 1, (size_t)sz, f) == (size_t)sz) {
                        data_size = (size_t)sz;
                    } else {
                        free(data);
                        data = NULL;
                    }
                }
            }
            fclose(f);
        }
    }

    VkPipelineCacheCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
        .initialDataSize = data_size,
        .pInitialData = data,
    };
    if (vkCreatePipelineCache(vk->device, &ci, NULL, &vk->pipeline_cache) != VK_SUCCESS) {
        if (data_size > 0) {
            ci.initialDataSize = 0;
            ci.pInitialData = NULL;
            vkCreatePipelineCache(vk->device, &ci, NULL, &vk->pipeline_cache);
        }
    }
    free(data);
}

static void pipeline_cache_save_and_destroy(FlangeVk *vk) {
    if (!vk->pipeline_cache) {
        return;
    }

    if (!vk->device_lost) {
        char dir[512];
        char path[600];
        char tmp_path[620];
        if (get_pipeline_cache_path(dir, sizeof(dir), path, sizeof(path)) && mkdir_p_dir(dir)) {
            size_t size = 0;
            if (vkGetPipelineCacheData(vk->device, vk->pipeline_cache, &size, NULL) == VK_SUCCESS &&
                size > 0 && size <= FLANGE_MAX_PIPELINE_CACHE_BYTES) {
                void *blob = malloc(size);
                if (blob) {
                    if (vkGetPipelineCacheData(vk->device, vk->pipeline_cache, &size, blob) == VK_SUCCESS) {
                        int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
                        if (n > 0 && (size_t)n < sizeof(tmp_path)) {
                            FILE *f = fopen(tmp_path, "wb");
                            if (f) {
                                bool ok = (fwrite(blob, 1, size, f) == size);
                                if (fclose(f) == 0 && ok) {
                                    rename(tmp_path, path);
                                } else {
                                    remove(tmp_path);
                                }
                            }
                        }
                    }
                    free(blob);
                }
            }
        }
    }

    vkDestroyPipelineCache(vk->device, vk->pipeline_cache, NULL);
    vk->pipeline_cache = VK_NULL_HANDLE;
}

#ifndef NDEBUG
static bool has_validation_layer(void) {
    uint32_t count = 0;
    vkEnumerateInstanceLayerProperties(&count, NULL);
    if (count == 0) return false;

    VkLayerProperties *layers = malloc(count * sizeof(*layers));
    if (!layers) return false;
    vkEnumerateInstanceLayerProperties(&count, layers);

    bool found = false;
    for (uint32_t i = 0; i < count; i++) {
        if (strcmp(layers[i].layerName, "VK_LAYER_KHRONOS_validation") == 0) {
            found = true;
            break;
        }
    }
    free(layers);
    return found;
}
#endif

static bool device_supports_swapchain(VkPhysicalDevice dev) {
    uint32_t ext_count = 0;
    vkEnumerateDeviceExtensionProperties(dev, NULL, &ext_count, NULL);
    if (ext_count == 0) return false;

    VkExtensionProperties *exts = malloc(ext_count * sizeof(*exts));
    if (!exts) return false;
    vkEnumerateDeviceExtensionProperties(dev, NULL, &ext_count, exts);

    bool found = false;
    for (uint32_t i = 0; i < ext_count; i++) {
        if (strcmp(exts[i].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
            found = true;
            break;
        }
    }
    free(exts);
    return found;
}

static int score_device_type(VkPhysicalDeviceType type, bool prefer_discrete) {
    switch (type) {
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return prefer_discrete ? 3 : 4;
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   return prefer_discrete ? 4 : 3;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    return 2;
        case VK_PHYSICAL_DEVICE_TYPE_OTHER:          return 1;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:            return 0;
        default:                                     return 0;
    }
}

static bool pick_physical_device(FlangeVk *vk, bool prefer_discrete) {
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(vk->instance, &count, NULL);
    if (count == 0) return false;

    VkPhysicalDevice *devs = malloc(count * sizeof(*devs));
    if (!devs) return false;
    vkEnumeratePhysicalDevices(vk->instance, &count, devs);

    VkPhysicalDevice best_dev = VK_NULL_HANDLE;
    uint32_t         best_family = 0;
    int              best_score = -1;
    VkPhysicalDeviceProperties best_props = {0};

    for (uint32_t i = 0; i < count; i++) {
        VkPhysicalDeviceProperties props;
        vkGetPhysicalDeviceProperties(devs[i], &props);

        if (props.apiVersion < VK_API_VERSION_1_3) {
            continue;
        }
        if (!device_supports_swapchain(devs[i])) {
            continue;
        }

        VkPhysicalDeviceVulkan13Features feat13 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        };
        VkPhysicalDeviceFeatures2 feat2 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
            .pNext = &feat13,
        };
        vkGetPhysicalDeviceFeatures2(devs[i], &feat2);
        if (!feat13.dynamicRendering || !feat13.synchronization2 || !feat13.shaderDemoteToHelperInvocation) {
            continue;
        }

        uint32_t qcount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qcount, NULL);
        if (qcount == 0) continue;

        VkQueueFamilyProperties *qprops = malloc(qcount * sizeof(*qprops));
        if (!qprops) continue;
        vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qcount, qprops);

        bool has_queue = false;
        uint32_t family = 0;
        for (uint32_t q = 0; q < qcount; q++) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(devs[i], q, vk->surface, &present);
            if ((qprops[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                family = q;
                has_queue = true;
                break;
            }
        }
        free(qprops);

        if (!has_queue) continue;

        int score = score_device_type(props.deviceType, prefer_discrete);
        if (score > best_score) {
            best_score = score;
            best_dev = devs[i];
            best_family = family;
            best_props = props;
        }
    }

    free(devs);

    if (best_dev == VK_NULL_HANDLE) {
        return false;
    }

    vk->physical_device = best_dev;
    vk->graphics_family = best_family;
    vk->ts_period_ns = best_props.limits.timestampPeriod;
    {
        extern void flange_log_emit(FlangeLogLevel level, const char *msg);
        char msg[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE + 64];
        snprintf(msg, sizeof(msg), "flange: GPU selecionada: %s", best_props.deviceName);
        flange_log_emit(FLANGE_LOG_LEVEL_INFO, msg);
    }
    return true;
}

static void clip_buffers_destroy(FlangeVk *vk) {
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (vk->clip_mapped[i] && vk->clip_mems[i]) {
            vkUnmapMemory(vk->device, vk->clip_mems[i]);
            vk->clip_mapped[i] = NULL;
        }
        if (vk->clip_bufs[i]) {
            vkDestroyBuffer(vk->device, vk->clip_bufs[i], NULL);
            vk->clip_bufs[i] = VK_NULL_HANDLE;
        }
        if (vk->clip_mems[i]) {
            vkFreeMemory(vk->device, vk->clip_mems[i], NULL);
            vk->clip_mems[i] = VK_NULL_HANDLE;
        }
        vk->clip_count[i] = 0;
    }
}

static bool clip_buffers_create(FlangeVk *vk) {
    VkDeviceSize clip_bytes = (VkDeviceSize)FLANGE_MAX_CLIPS * sizeof(FlangeClip);
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (!flange_vk_create_mapped_buffer(vk, clip_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                            &vk->clip_bufs[i], &vk->clip_mems[i],
                                            &vk->clip_mapped[i])) {
            clip_buffers_destroy(vk);
            return false;
        }
        memset(vk->clip_mapped[i], 0, (size_t)clip_bytes);
        vk->clip_count[i] = 0;
    }
    return true;
}

static void timestamp_pool_init(FlangeVk *vk) {
    vk->ts_supported = false;
    vk->ts_pool = VK_NULL_HANDLE;
    memset(&vk->last_timestamps, 0, sizeof(vk->last_timestamps));
    memset(vk->ts_frame_submitted, 0, sizeof(vk->ts_frame_submitted));

    if (vk->ts_period_ns <= 0.0f) {
        return;
    }

    uint32_t qcount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vk->physical_device, &qcount, NULL);
    if (vk->graphics_family >= qcount) {
        return;
    }
    VkQueueFamilyProperties *qprops = malloc(qcount * sizeof(*qprops));
    if (!qprops) {
        return;
    }
    vkGetPhysicalDeviceQueueFamilyProperties(vk->physical_device, &qcount, qprops);
    uint32_t valid_bits = qprops[vk->graphics_family].timestampValidBits;
    free(qprops);

    if (valid_bits == 0) {
        return;
    }

    VkQueryPoolCreateInfo qci = {
        .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .queryType = VK_QUERY_TYPE_TIMESTAMP,
        .queryCount = FLANGE_MAX_FRAMES_IN_FLIGHT * FLANGE_VK_TS_PER_FRAME,
    };
    if (vkCreateQueryPool(vk->device, &qci, NULL, &vk->ts_pool) == VK_SUCCESS) {
        vk->ts_supported = true;
    }
}

static bool has_ext_in_list(const char *const *list, uint32_t count, const char *name) {
    for (uint32_t i = 0; i < count; i++) {
        if (list[i] && strcmp(list[i], name) == 0) {
            return true;
        }
    }
    return false;
}

static bool has_instance_extension(const VkExtensionProperties *exts, uint32_t count, const char *name) {
    for (uint32_t i = 0; i < count; i++) {
        if (strcmp(exts[i].extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

#ifdef VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME
static bool device_supports_extension(VkPhysicalDevice dev, const char *name) {
    uint32_t ext_count = 0;
    vkEnumerateDeviceExtensionProperties(dev, NULL, &ext_count, NULL);
    if (ext_count == 0) return false;

    VkExtensionProperties *exts = malloc(ext_count * sizeof(*exts));
    if (!exts) return false;
    vkEnumerateDeviceExtensionProperties(dev, NULL, &ext_count, exts);

    bool found = false;
    for (uint32_t i = 0; i < ext_count; i++) {
        if (strcmp(exts[i].extensionName, name) == 0) {
            found = true;
            break;
        }
    }
    free(exts);
    return found;
}
#endif

FlangeResult flange_vk_init(FlangeVk *vk, SDL_Window *window, bool transparent,
                            bool prefer_discrete_gpu) {
    vk->window = window;
    vk->transparent = transparent;
    vk->device_lost = false;
    vk->has_swapchain_maintenance1 = false;
    flange_vk_defer_init(&vk->defer);

    Uint32 sdl_ext_count = 0;
    const char *const *sdl_exts = SDL_Vulkan_GetInstanceExtensions(&sdl_ext_count);
    if (!sdl_exts) {
        fprintf(stderr, "flange: SDL_Vulkan_GetInstanceExtensions falhou: %s\n", SDL_GetError());
        return FLANGE_ERR_VULKAN_INIT;
    }

    bool enable_surf_maint1 = false;
    uint32_t inst_ext_count = sdl_ext_count;
    const char **inst_exts = malloc(((size_t)sdl_ext_count + 2u) * sizeof(const char *));
    if (!inst_exts) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    for (uint32_t i = 0; i < sdl_ext_count; i++) {
        inst_exts[i] = sdl_exts[i];
    }

#ifdef VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME
#if defined(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) && defined(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME)
    {
        uint32_t avail_count = 0;
        vkEnumerateInstanceExtensionProperties(NULL, &avail_count, NULL);
        if (avail_count > 0) {
            VkExtensionProperties *avail = malloc(avail_count * sizeof(*avail));
            if (avail) {
                if (vkEnumerateInstanceExtensionProperties(NULL, &avail_count, avail) == VK_SUCCESS) {
                    bool has_surf_caps2 = has_instance_extension(avail, avail_count,
                                                                 VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME);
                    bool has_surf_maint1 = has_instance_extension(avail, avail_count,
                                                                  VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME);
                    if (has_surf_caps2 && has_surf_maint1) {
                        if (!has_ext_in_list(inst_exts, inst_ext_count,
                                             VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
                            inst_exts[inst_ext_count++] = VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME;
                        }
                        if (!has_ext_in_list(inst_exts, inst_ext_count,
                                             VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME)) {
                            inst_exts[inst_ext_count++] = VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME;
                        }
                        enable_surf_maint1 = true;
                    }
                }
                free(avail);
            }
        }
    }
#endif
#endif

    const char *validation = "VK_LAYER_KHRONOS_validation";
    uint32_t layer_count = 0;
#ifndef NDEBUG
    if (has_validation_layer()) {
        layer_count = 1;
    }
#endif

    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "flange",
        .applicationVersion = VK_MAKE_VERSION(FLANGE_VERSION_MAJOR, FLANGE_VERSION_MINOR, 0),
        .pEngineName = "libflange",
        .engineVersion = VK_MAKE_VERSION(0, 1, 0),
        .apiVersion = VK_API_VERSION_1_3,
    };

    VkInstanceCreateInfo inst_ci = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
        .enabledLayerCount = layer_count,
        .ppEnabledLayerNames = layer_count ? &validation : NULL,
        .enabledExtensionCount = inst_ext_count,
        .ppEnabledExtensionNames = inst_exts,
    };

    VkResult inst_res = vkCreateInstance(&inst_ci, NULL, &vk->instance);
    free(inst_exts);
    if (inst_res != VK_SUCCESS) {
        fprintf(stderr, "flange: vkCreateInstance falhou\n");
        return FLANGE_ERR_VULKAN_INIT;
    }

    if (!SDL_Vulkan_CreateSurface(window, vk->instance, NULL, &vk->surface)) {
        fprintf(stderr, "flange: SDL_Vulkan_CreateSurface falhou: %s\n", SDL_GetError());
        flange_vk_shutdown(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    if (!pick_physical_device(vk, prefer_discrete_gpu)) {
        fprintf(stderr, "flange: nenhuma GPU Vulkan 1.3 compativel encontrada\n");
        flange_vk_shutdown(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue_ci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = vk->graphics_family,
        .queueCount = 1,
        .pQueuePriorities = &priority,
    };

    VkPhysicalDeviceVulkan13Features feat13 = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .synchronization2 = VK_TRUE,
        .dynamicRendering = VK_TRUE,
        .shaderDemoteToHelperInvocation = VK_TRUE,
    };

    const char *dev_exts[2];
    uint32_t dev_ext_count = 0;
    dev_exts[dev_ext_count++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;

#ifdef VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME
    VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT maint1_feat = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT,
    };
    if (enable_surf_maint1 &&
        device_supports_extension(vk->physical_device, VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME)) {
        VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT q_maint1 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT,
        };
        VkPhysicalDeviceFeatures2 q_feat2 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
            .pNext = &q_maint1,
        };
        vkGetPhysicalDeviceFeatures2(vk->physical_device, &q_feat2);
        if (q_maint1.swapchainMaintenance1 == VK_TRUE) {
            maint1_feat.swapchainMaintenance1 = VK_TRUE;
            feat13.pNext = &maint1_feat;
            dev_exts[dev_ext_count++] = VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME;
            vk->has_swapchain_maintenance1 = true;
        }
    }
#else
    (void)enable_surf_maint1;
#endif

    VkDeviceCreateInfo dev_ci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &feat13,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &queue_ci,
        .enabledExtensionCount = dev_ext_count,
        .ppEnabledExtensionNames = dev_exts,
    };

    if (vkCreateDevice(vk->physical_device, &dev_ci, NULL, &vk->device) != VK_SUCCESS) {
        fprintf(stderr, "flange: vkCreateDevice falhou\n");
        flange_vk_shutdown(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    vkGetDeviceQueue(vk->device, vk->graphics_family, 0, &vk->graphics_queue);

    FlangeResult res = flange_vk_frame_resources_create(vk);
    if (res != FLANGE_OK) {
        flange_vk_shutdown(vk);
        return res;
    }

    res = flange_vk_swapchain_create(vk);
    if (res != FLANGE_OK) {
        flange_vk_shutdown(vk);
        return res;
    }

    if (!clip_buffers_create(vk)) {
        flange_vk_shutdown(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    timestamp_pool_init(vk);

    pipeline_cache_load(vk);

    res = flange_vk_quad_init(vk);
    if (res != FLANGE_OK) {
        flange_vk_shutdown(vk);
        return res;
    }

    res = flange_vk_text_init(vk);
    if (res != FLANGE_OK) {
        flange_vk_shutdown(vk);
        return res;
    }

    res = flange_vk_image_sys_init(vk);
    if (res != FLANGE_OK) {
        flange_vk_shutdown(vk);
        return res;
    }

    res = flange_vk_post_init(vk);
    if (res != FLANGE_OK) {
        flange_vk_shutdown(vk);
        return res;
    }

    return FLANGE_OK;
}

void flange_vk_shutdown(FlangeVk *vk) {
    if (vk->device && !vk->device_lost) {
        vkDeviceWaitIdle(vk->device);
    }

    if (vk->device) {
        flange_vk_defer_flush_all(&vk->defer, vk->device);
    }

    flange_vk_post_destroy(vk);
    flange_vk_image_sys_destroy(vk);
    flange_vk_text_destroy(vk);
    flange_vk_quad_destroy(vk);
    pipeline_cache_save_and_destroy(vk);

    if (vk->ts_pool && vk->device) {
        vkDestroyQueryPool(vk->device, vk->ts_pool, NULL);
        vk->ts_pool = VK_NULL_HANDLE;
    }
    vk->ts_supported = false;

    if (vk->device) {
        clip_buffers_destroy(vk);
    }

    flange_vk_swapchain_destroy(vk);
    flange_vk_frame_resources_destroy(vk);

    if (vk->device) {
        vkDestroyDevice(vk->device, NULL);
        vk->device = VK_NULL_HANDLE;
    }
    if (vk->surface) {
        vkDestroySurfaceKHR(vk->instance, vk->surface, NULL);
        vk->surface = VK_NULL_HANDLE;
    }
    if (vk->instance) {
        vkDestroyInstance(vk->instance, NULL);
        vk->instance = VK_NULL_HANDLE;
    }

    vk->physical_device = VK_NULL_HANDLE;
    vk->graphics_queue = VK_NULL_HANDLE;
    vk->window = NULL;
}
