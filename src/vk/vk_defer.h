#ifndef FLANGE_VK_DEFER_H
#define FLANGE_VK_DEFER_H

#include <stdint.h>
#include <stddef.h>
#include <vulkan/vulkan.h>

#ifndef FLANGE_DEFER_FRAMES
#define FLANGE_DEFER_FRAMES 2
#endif

typedef enum FlangeVkDeferKind {
    FLANGE_DEFER_IMAGE = 0,
    FLANGE_DEFER_BUFFER,
    FLANGE_DEFER_SAMPLER,
    FLANGE_DEFER_PIPELINE,
    FLANGE_DEFER_PIPELINE_LAYOUT,
    FLANGE_DEFER_DESC_POOL,
    FLANGE_DEFER_DESC_LAYOUT,
    FLANGE_DEFER_CUSTOM,
} FlangeVkDeferKind;

typedef void (*FlangeVkDeferFn)(VkDevice device, void *user);

typedef struct FlangeVkDeferItem {
    FlangeVkDeferKind kind;
    union {
        struct {
            VkImage        image;
            VkImageView    view;
            VkDeviceMemory mem;
        } img;
        struct {
            VkBuffer       buffer;
            VkDeviceMemory mem;
        } buf;
        VkSampler             sampler;
        VkPipeline            pipeline;
        VkPipelineLayout      pipeline_layout;
        VkDescriptorPool      desc_pool;
        VkDescriptorSetLayout desc_layout;
        struct {
            FlangeVkDeferFn fn;
            void           *user;
        } custom;
    } u;
} FlangeVkDeferItem;

typedef struct FlangeVkDeferBucket {
    FlangeVkDeferItem *items;
    size_t             count;
    size_t             cap;
} FlangeVkDeferBucket;

typedef struct FlangeVkDefer {
    FlangeVkDeferBucket buckets[FLANGE_DEFER_FRAMES];
} FlangeVkDefer;

void flange_vk_defer_init(FlangeVkDefer *d);
void flange_vk_defer_push_image(FlangeVkDefer *d, uint32_t frame_idx,
                                VkImage img, VkImageView view, VkDeviceMemory mem);
void flange_vk_defer_push_buffer(FlangeVkDefer *d, uint32_t frame_idx,
                                 VkBuffer buf, VkDeviceMemory mem);
void flange_vk_defer_push_sampler(FlangeVkDefer *d, uint32_t frame_idx, VkSampler sampler);
void flange_vk_defer_push_pipeline(FlangeVkDefer *d, uint32_t frame_idx, VkPipeline pipeline);
void flange_vk_defer_push_pipeline_layout(FlangeVkDefer *d, uint32_t frame_idx,
                                          VkPipelineLayout layout);
void flange_vk_defer_push_desc_pool(FlangeVkDefer *d, uint32_t frame_idx,
                                    VkDescriptorPool pool);
void flange_vk_defer_push_desc_layout(FlangeVkDefer *d, uint32_t frame_idx,
                                      VkDescriptorSetLayout layout);
void flange_vk_defer_push_custom(FlangeVkDefer *d, uint32_t frame_idx,
                                 FlangeVkDeferFn fn, void *user);

void flange_vk_defer_flush_frame(FlangeVkDefer *d, VkDevice device, uint32_t frame_idx);
void flange_vk_defer_flush_all(FlangeVkDefer *d, VkDevice device);

#endif /* FLANGE_VK_DEFER_H */
