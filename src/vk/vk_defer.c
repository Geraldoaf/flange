#include "vk_defer.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static bool bucket_push(FlangeVkDeferBucket *b, const FlangeVkDeferItem *item) {
    if (b->count >= b->cap) {
        size_t new_cap = (b->cap == 0) ? 16 : (b->cap * 2);
        if (new_cap < b->cap || new_cap > SIZE_MAX / sizeof(*b->items)) {
            return false;
        }
        FlangeVkDeferItem *next = realloc(b->items, new_cap * sizeof(*b->items));
        if (!next) {
            return false;
        }
        b->items = next;
        b->cap = new_cap;
    }
    b->items[b->count++] = *item;
    return true;
}

static void destroy_item(VkDevice device, FlangeVkDeferItem *item) {
    if (!device) {
        return;
    }
    switch (item->kind) {
        case FLANGE_DEFER_IMAGE:
            if (item->u.img.view) {
                vkDestroyImageView(device, item->u.img.view, NULL);
                item->u.img.view = VK_NULL_HANDLE;
            }
            if (item->u.img.image) {
                vkDestroyImage(device, item->u.img.image, NULL);
                item->u.img.image = VK_NULL_HANDLE;
            }
            if (item->u.img.mem) {
                vkFreeMemory(device, item->u.img.mem, NULL);
                item->u.img.mem = VK_NULL_HANDLE;
            }
            break;
        case FLANGE_DEFER_BUFFER:
            if (item->u.buf.buffer) {
                vkDestroyBuffer(device, item->u.buf.buffer, NULL);
                item->u.buf.buffer = VK_NULL_HANDLE;
            }
            if (item->u.buf.mem) {
                vkFreeMemory(device, item->u.buf.mem, NULL);
                item->u.buf.mem = VK_NULL_HANDLE;
            }
            break;
        case FLANGE_DEFER_SAMPLER:
            if (item->u.sampler) {
                vkDestroySampler(device, item->u.sampler, NULL);
                item->u.sampler = VK_NULL_HANDLE;
            }
            break;
        case FLANGE_DEFER_PIPELINE:
            if (item->u.pipeline) {
                vkDestroyPipeline(device, item->u.pipeline, NULL);
                item->u.pipeline = VK_NULL_HANDLE;
            }
            break;
        case FLANGE_DEFER_PIPELINE_LAYOUT:
            if (item->u.pipeline_layout) {
                vkDestroyPipelineLayout(device, item->u.pipeline_layout, NULL);
                item->u.pipeline_layout = VK_NULL_HANDLE;
            }
            break;
        case FLANGE_DEFER_DESC_POOL:
            if (item->u.desc_pool) {
                vkDestroyDescriptorPool(device, item->u.desc_pool, NULL);
                item->u.desc_pool = VK_NULL_HANDLE;
            }
            break;
        case FLANGE_DEFER_DESC_LAYOUT:
            if (item->u.desc_layout) {
                vkDestroyDescriptorSetLayout(device, item->u.desc_layout, NULL);
                item->u.desc_layout = VK_NULL_HANDLE;
            }
            break;
        case FLANGE_DEFER_CUSTOM:
            if (item->u.custom.fn) {
                item->u.custom.fn(device, item->u.custom.user);
                item->u.custom.fn = NULL;
                item->u.custom.user = NULL;
            }
            break;
    }
}

void flange_vk_defer_init(FlangeVkDefer *d) {
    if (!d) {
        return;
    }
    memset(d, 0, sizeof(*d));
}

static uint32_t clamp_bucket(uint32_t frame_idx) {
    return frame_idx % FLANGE_DEFER_FRAMES;
}

void flange_vk_defer_push_image(FlangeVkDefer *d, uint32_t frame_idx,
                                VkImage img, VkImageView view, VkDeviceMemory mem) {
    if (!d || (!img && !view && !mem)) return;
    FlangeVkDeferItem item = { .kind = FLANGE_DEFER_IMAGE };
    item.u.img.image = img;
    item.u.img.view = view;
    item.u.img.mem = mem;
    (void)bucket_push(&d->buckets[clamp_bucket(frame_idx)], &item);
}

void flange_vk_defer_push_buffer(FlangeVkDefer *d, uint32_t frame_idx,
                                 VkBuffer buf, VkDeviceMemory mem) {
    if (!d || (!buf && !mem)) return;
    FlangeVkDeferItem item = { .kind = FLANGE_DEFER_BUFFER };
    item.u.buf.buffer = buf;
    item.u.buf.mem = mem;
    (void)bucket_push(&d->buckets[clamp_bucket(frame_idx)], &item);
}

void flange_vk_defer_push_sampler(FlangeVkDefer *d, uint32_t frame_idx, VkSampler sampler) {
    if (!d || !sampler) return;
    FlangeVkDeferItem item = { .kind = FLANGE_DEFER_SAMPLER };
    item.u.sampler = sampler;
    (void)bucket_push(&d->buckets[clamp_bucket(frame_idx)], &item);
}

void flange_vk_defer_push_pipeline(FlangeVkDefer *d, uint32_t frame_idx, VkPipeline pipeline) {
    if (!d || !pipeline) return;
    FlangeVkDeferItem item = { .kind = FLANGE_DEFER_PIPELINE };
    item.u.pipeline = pipeline;
    (void)bucket_push(&d->buckets[clamp_bucket(frame_idx)], &item);
}

void flange_vk_defer_push_pipeline_layout(FlangeVkDefer *d, uint32_t frame_idx,
                                          VkPipelineLayout layout) {
    if (!d || !layout) return;
    FlangeVkDeferItem item = { .kind = FLANGE_DEFER_PIPELINE_LAYOUT };
    item.u.pipeline_layout = layout;
    (void)bucket_push(&d->buckets[clamp_bucket(frame_idx)], &item);
}

void flange_vk_defer_push_desc_pool(FlangeVkDefer *d, uint32_t frame_idx,
                                    VkDescriptorPool pool) {
    if (!d || !pool) return;
    FlangeVkDeferItem item = { .kind = FLANGE_DEFER_DESC_POOL };
    item.u.desc_pool = pool;
    (void)bucket_push(&d->buckets[clamp_bucket(frame_idx)], &item);
}

void flange_vk_defer_push_desc_layout(FlangeVkDefer *d, uint32_t frame_idx,
                                      VkDescriptorSetLayout layout) {
    if (!d || !layout) return;
    FlangeVkDeferItem item = { .kind = FLANGE_DEFER_DESC_LAYOUT };
    item.u.desc_layout = layout;
    (void)bucket_push(&d->buckets[clamp_bucket(frame_idx)], &item);
}

void flange_vk_defer_push_custom(FlangeVkDefer *d, uint32_t frame_idx,
                                 FlangeVkDeferFn fn, void *user) {
    if (!d || !fn) return;
    FlangeVkDeferItem item = { .kind = FLANGE_DEFER_CUSTOM };
    item.u.custom.fn = fn;
    item.u.custom.user = user;
    (void)bucket_push(&d->buckets[clamp_bucket(frame_idx)], &item);
}

void flange_vk_defer_flush_frame(FlangeVkDefer *d, VkDevice device, uint32_t frame_idx) {
    if (!d) return;
    FlangeVkDeferBucket *b = &d->buckets[clamp_bucket(frame_idx)];
    for (size_t i = 0; i < b->count; i++) {
        destroy_item(device, &b->items[i]);
    }
    b->count = 0;
}

void flange_vk_defer_flush_all(FlangeVkDefer *d, VkDevice device) {
    if (!d) return;
    for (uint32_t i = 0; i < FLANGE_DEFER_FRAMES; i++) {
        FlangeVkDeferBucket *b = &d->buckets[i];
        for (size_t j = 0; j < b->count; j++) {
            destroy_item(device, &b->items[j]);
        }
        free(b->items);
        b->items = NULL;
        b->count = 0;
        b->cap = 0;
    }
}
