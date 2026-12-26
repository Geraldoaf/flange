#include "vk_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FLANGE_SPV_DIR
#define FLANGE_SPV_DIR "build/shaders/spv"
#endif

typedef struct ImagePushConstants {
    float    viewport_w;
    float    viewport_h;
    uint32_t clip_count;
    uint32_t is_srgb;
    uint32_t clip_id;
    uint32_t _pad[3];
    float    bounds[4];
    float    uv[4];
    float    corner_radii[4];
    float    tint[4];
} ImagePushConstants;

FLANGE_STATIC_ASSERT(sizeof(ImagePushConstants) == 96, "ImagePushConstants must be 96 bytes");

typedef struct DeferredDescFree {
    VkDescriptorPool pool;
    VkDescriptorSet  sets[FLANGE_MAX_FRAMES_IN_FLIGHT];
    uint32_t         count;
} DeferredDescFree;

static void deferred_free_desc_sets(VkDevice device, void *user) {
    DeferredDescFree *df = (DeferredDescFree *)user;
    if (!df) {
        return;
    }
    if (device && df->pool && df->count > 0) {
        vkFreeDescriptorSets(device, df->pool, df->count, df->sets);
    }
    free(df);
}

static bool upload_rgba8_sync2(FlangeVk *vk, FlangeVkImageSlot *slot,
                               uint32_t width, uint32_t height,
                               const void *rgba8_pixels) {
    if (width == 0 || height == 0 || !rgba8_pixels) {
        return false;
    }
    size_t row_bytes = (size_t)width * 4u;
    if (row_bytes / 4u != (size_t)width || (size_t)height > SIZE_MAX / row_bytes) {
        return false;
    }
    VkDeviceSize byte_size = (VkDeviceSize)(row_bytes * (size_t)height);

    VkBuffer staging_buf = VK_NULL_HANDLE;
    VkDeviceMemory staging_mem = VK_NULL_HANDLE;
    void *staging_ptr = NULL;
    if (!flange_vk_create_mapped_buffer(vk, byte_size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                        &staging_buf, &staging_mem, &staging_ptr)) {
        if (staging_buf) vkDestroyBuffer(vk->device, staging_buf, NULL);
        if (staging_mem) vkFreeMemory(vk->device, staging_mem, NULL);
        return false;
    }
    memcpy(staging_ptr, rgba8_pixels, (size_t)byte_size);
    vkUnmapMemory(vk->device, staging_mem);

    VkCommandPoolCreateInfo pool_ci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
        .queueFamilyIndex = vk->graphics_family,
    };
    VkCommandPool pool = VK_NULL_HANDLE;
    if (vkCreateCommandPool(vk->device, &pool_ci, NULL, &pool) != VK_SUCCESS) {
        vkDestroyBuffer(vk->device, staging_buf, NULL);
        vkFreeMemory(vk->device, staging_mem, NULL);
        return false;
    }

    VkCommandBufferAllocateInfo alloc_ci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    bool ok = (vkAllocateCommandBuffers(vk->device, &alloc_ci, &cmd) == VK_SUCCESS);

    if (ok) {
        VkCommandBufferBeginInfo begin_ci = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        ok = (vkBeginCommandBuffer(cmd, &begin_ci) == VK_SUCCESS);
    }

    if (ok) {
        VkImageMemoryBarrier2 pre = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = slot->initialized ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
                                              : VK_PIPELINE_STAGE_2_NONE,
            .srcAccessMask = 0,
            .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = slot->image,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        VkDependencyInfo dep_pre = {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &pre,
        };
        vkCmdPipelineBarrier2(cmd, &dep_pre);

        VkBufferImageCopy region = {
            .bufferOffset = 0,
            .imageSubresource = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .layerCount = 1,
            },
            .imageExtent = { width, height, 1 },
        };
        vkCmdCopyBufferToImage(cmd, staging_buf, slot->image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

        VkImageMemoryBarrier2 post = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
            .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = slot->image,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        VkDependencyInfo dep_post = {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &post,
        };
        vkCmdPipelineBarrier2(cmd, &dep_post);
        ok = (vkEndCommandBuffer(cmd) == VK_SUCCESS);
    }

    if (ok) {
        VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        VkFence fence = VK_NULL_HANDLE;
        if (vkCreateFence(vk->device, &fci, NULL, &fence) == VK_SUCCESS) {
            VkCommandBufferSubmitInfo cmd_si = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                .commandBuffer = cmd,
            };
            VkSubmitInfo2 submit = {
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                .commandBufferInfoCount = 1,
                .pCommandBufferInfos = &cmd_si,
            };
            VkResult sub_res = vkQueueSubmit2(vk->graphics_queue, 1, &submit, fence);
            if (sub_res == VK_ERROR_DEVICE_LOST) {
                vk->device_lost = true;
                ok = false;
            } else if (sub_res == VK_SUCCESS) {
                VkResult wres = vkWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
                if (wres == VK_ERROR_DEVICE_LOST) {
                    vk->device_lost = true;
                    ok = false;
                } else {
                    ok = (wres == VK_SUCCESS);
                }
            } else {
                ok = false;
            }
            vkDestroyFence(vk->device, fence, NULL);
        } else {
            ok = false;
        }
    }

    vkDestroyCommandPool(vk->device, pool, NULL);
    vkDestroyBuffer(vk->device, staging_buf, NULL);
    vkFreeMemory(vk->device, staging_mem, NULL);

    if (ok) {
        slot->initialized = true;
    }
    return ok;
}

static bool create_gpu_image(FlangeVk *vk, uint32_t width, uint32_t height, VkFormat fmt,
                             VkImage *out_img, VkDeviceMemory *out_mem, VkImageView *out_view) {
    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = fmt,
        .extent = { width, height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(vk->device, &ici, NULL, out_img) != VK_SUCCESS) {
        return false;
    }

    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk->device, *out_img, &req);
    uint32_t mem_idx = 0;
    if (!flange_vk_find_memory_type(vk->physical_device, req.memoryTypeBits,
                                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mem_idx)) {
        vkDestroyImage(vk->device, *out_img, NULL);
        *out_img = VK_NULL_HANDLE;
        return false;
    }

    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = mem_idx,
    };
    if (vkAllocateMemory(vk->device, &mai, NULL, out_mem) != VK_SUCCESS ||
        vkBindImageMemory(vk->device, *out_img, *out_mem, 0) != VK_SUCCESS) {
        vkDestroyImage(vk->device, *out_img, NULL);
        *out_img = VK_NULL_HANDLE;
        if (*out_mem) {
            vkFreeMemory(vk->device, *out_mem, NULL);
            *out_mem = VK_NULL_HANDLE;
        }
        return false;
    }

    VkImageViewCreateInfo ivci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = *out_img,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = fmt,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .levelCount = 1,
            .layerCount = 1,
        },
    };
    if (vkCreateImageView(vk->device, &ivci, NULL, out_view) != VK_SUCCESS) {
        vkDestroyImage(vk->device, *out_img, NULL);
        *out_img = VK_NULL_HANDLE;
        vkFreeMemory(vk->device, *out_mem, NULL);
        *out_mem = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

static FlangeVkImageSlot *resolve_slot(FlangeVkImageSys *sys, FlangeHandle handle) {
    if (handle.generation == 0 || handle.index >= FLANGE_VK_MAX_IMAGES) {
        return NULL;
    }
    FlangeVkImageSlot *slot = &sys->slots[handle.index];
    if (!slot->alive || slot->generation != handle.generation) {
        return NULL;
    }
    return slot;
}

FlangeResult flange_vk_image_sys_init(FlangeVk *vk) {
    FlangeVkImageSys *sys = &vk->image;
    memset(sys, 0, sizeof(*sys));
    for (uint32_t i = 0; i < FLANGE_VK_MAX_IMAGES; i++) {
        sys->slots[i].generation = 1;
    }

    VkSamplerCreateInfo sci = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
    };
    if (vkCreateSampler(vk->device, &sci, NULL, &sys->sampler) != VK_SUCCESS) {
        flange_vk_image_sys_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkDescriptorSetLayoutBinding binds[2] = {
        {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
        {
            .binding = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
    };
    VkDescriptorSetLayoutCreateInfo dl_ci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2,
        .pBindings = binds,
    };
    if (vkCreateDescriptorSetLayout(vk->device, &dl_ci, NULL, &sys->desc_layout) != VK_SUCCESS) {
        flange_vk_image_sys_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkDescriptorPoolSize pool_sizes[2] = {
        { .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = FLANGE_VK_MAX_IMAGES * FLANGE_MAX_FRAMES_IN_FLIGHT },
        { .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         .descriptorCount = FLANGE_VK_MAX_IMAGES * FLANGE_MAX_FRAMES_IN_FLIGHT },
    };
    VkDescriptorPoolCreateInfo dp_ci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
        .maxSets = FLANGE_VK_MAX_IMAGES * FLANGE_MAX_FRAMES_IN_FLIGHT,
        .poolSizeCount = 2,
        .pPoolSizes = pool_sizes,
    };
    if (vkCreateDescriptorPool(vk->device, &dp_ci, NULL, &sys->desc_pool) != VK_SUCCESS) {
        flange_vk_image_sys_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkPushConstantRange push = {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(ImagePushConstants),
    };
    VkPipelineLayoutCreateInfo pl_ci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &sys->desc_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push,
    };
    if (vkCreatePipelineLayout(vk->device, &pl_ci, NULL, &sys->pipeline_layout) != VK_SUCCESS) {
        flange_vk_image_sys_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkShaderModule vert_mod = VK_NULL_HANDLE;
    VkShaderModule frag_mod = VK_NULL_HANDLE;
    if (!flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/image.vert.spv", &vert_mod) ||
        !flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/image.frag.spv", &frag_mod)) {
        if (vert_mod) vkDestroyShaderModule(vk->device, vert_mod, NULL);
        if (frag_mod) vkDestroyShaderModule(vk->device, frag_mod, NULL);
        flange_vk_image_sys_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkPipelineShaderStageCreateInfo stages[2] = {
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = vert_mod,
            .pName = "main",
        },
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = frag_mod,
            .pName = "main",
        },
    };
    VkPipelineVertexInputStateCreateInfo vertex_input = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
    };
    VkPipelineInputAssemblyStateCreateInfo input_asm = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
    };
    VkPipelineViewportStateCreateInfo viewport_state = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1,
        .scissorCount = 1,
    };
    VkPipelineRasterizationStateCreateInfo raster = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL,
        .cullMode = VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_CLOCKWISE,
        .lineWidth = 1.0f,
    };
    VkPipelineMultisampleStateCreateInfo msaa = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
    };
    VkPipelineColorBlendAttachmentState blend_att = {
        .blendEnable = VK_TRUE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = VK_COLOR_COMPONENT_R_BIT
                        | VK_COLOR_COMPONENT_G_BIT
                        | VK_COLOR_COMPONENT_B_BIT
                        | VK_COLOR_COMPONENT_A_BIT,
    };
    VkPipelineColorBlendStateCreateInfo blend = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1,
        .pAttachments = &blend_att,
    };
    VkDynamicState dyn_states[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = 2,
        .pDynamicStates = dyn_states,
    };
    VkFormat color_fmt = vk->swapchain_format;
    VkPipelineRenderingCreateInfo rendering_ci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
        .colorAttachmentCount = 1,
        .pColorAttachmentFormats = &color_fmt,
    };
    VkGraphicsPipelineCreateInfo gp_ci = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &rendering_ci,
        .stageCount = 2,
        .pStages = stages,
        .pVertexInputState = &vertex_input,
        .pInputAssemblyState = &input_asm,
        .pViewportState = &viewport_state,
        .pRasterizationState = &raster,
        .pMultisampleState = &msaa,
        .pColorBlendState = &blend,
        .pDynamicState = &dyn,
        .layout = sys->pipeline_layout,
        .renderPass = VK_NULL_HANDLE,
    };

    VkResult res = vkCreateGraphicsPipelines(vk->device, vk->pipeline_cache, 1, &gp_ci, NULL, &sys->pipeline);
    vkDestroyShaderModule(vk->device, frag_mod, NULL);
    vkDestroyShaderModule(vk->device, vert_mod, NULL);

    if (res != VK_SUCCESS) {
        flange_vk_image_sys_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    return FLANGE_OK;
}

FlangeResult flange_vk_image_create(FlangeVk *vk, uint32_t width, uint32_t height,
                                    const void *rgba8_pixels, FlangeHandle *out_handle) {
    if (!vk || !vk->device || !out_handle || width == 0 || height == 0 || !rgba8_pixels) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (vk->device_lost) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    FlangeVkImageSys *sys = &vk->image;
    uint32_t idx = FLANGE_VK_MAX_IMAGES;
    for (uint32_t i = 0; i < FLANGE_VK_MAX_IMAGES; i++) {
        if (!sys->slots[i].alive) {
            idx = i;
            break;
        }
    }
    if (idx == FLANGE_VK_MAX_IMAGES) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    VkFormat fmt = vk->is_srgb_swapchain ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    FlangeVkImageSlot *slot = &sys->slots[idx];

    if (!create_gpu_image(vk, width, height, fmt, &slot->image, &slot->mem, &slot->view)) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkDescriptorSetLayout layouts[FLANGE_MAX_FRAMES_IN_FLIGHT];
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        layouts[i] = sys->desc_layout;
    }
    VkDescriptorSetAllocateInfo ds_ai = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = sys->desc_pool,
        .descriptorSetCount = FLANGE_MAX_FRAMES_IN_FLIGHT,
        .pSetLayouts = layouts,
    };
    if (vkAllocateDescriptorSets(vk->device, &ds_ai, slot->desc_sets) != VK_SUCCESS) {
        vkDestroyImageView(vk->device, slot->view, NULL);
        vkDestroyImage(vk->device, slot->image, NULL);
        vkFreeMemory(vk->device, slot->mem, NULL);
        slot->view = VK_NULL_HANDLE;
        slot->image = VK_NULL_HANDLE;
        slot->mem = VK_NULL_HANDLE;
        return FLANGE_ERR_VULKAN_INIT;
    }

    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        VkDescriptorImageInfo dii = {
            .sampler = sys->sampler,
            .imageView = slot->view,
            .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        };
        VkDescriptorBufferInfo clip_dbi = {
            .buffer = vk->clip_bufs[i],
            .offset = 0,
            .range = (VkDeviceSize)FLANGE_MAX_CLIPS * sizeof(FlangeClip),
        };
        VkWriteDescriptorSet writes[2] = {
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = slot->desc_sets[i],
                .dstBinding = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &dii,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = slot->desc_sets[i],
                .dstBinding = 1,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pBufferInfo = &clip_dbi,
            },
        };
        vkUpdateDescriptorSets(vk->device, 2, writes, 0, NULL);
    }

    slot->width = width;
    slot->height = height;
    slot->format = fmt;
    slot->initialized = false;

    if (!upload_rgba8_sync2(vk, slot, width, height, rgba8_pixels)) {
        vkFreeDescriptorSets(vk->device, sys->desc_pool, FLANGE_MAX_FRAMES_IN_FLIGHT, slot->desc_sets);
        for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
            slot->desc_sets[i] = VK_NULL_HANDLE;
        }
        vkDestroyImageView(vk->device, slot->view, NULL);
        vkDestroyImage(vk->device, slot->image, NULL);
        vkFreeMemory(vk->device, slot->mem, NULL);
        slot->view = VK_NULL_HANDLE;
        slot->image = VK_NULL_HANDLE;
        slot->mem = VK_NULL_HANDLE;
        return FLANGE_ERR_VULKAN_INIT;
    }

    slot->alive = true;
    out_handle->index = idx;
    out_handle->generation = slot->generation;
    return FLANGE_OK;
}

FlangeResult flange_vk_image_update(FlangeVk *vk, FlangeHandle handle,
                                    uint32_t width, uint32_t height,
                                    const void *rgba8_pixels) {
    if (!vk || !vk->device || !rgba8_pixels) {
        return FLANGE_ERR_INVALID_ARG;
    }
    FlangeVkImageSlot *slot = resolve_slot(&vk->image, handle);
    if (!slot) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (width == 0 && height == 0) {
        width = slot->width;
        height = slot->height;
    }
    if (width == 0 || height == 0) {
        return FLANGE_ERR_INVALID_ARG;
    }

    if (width != slot->width || height != slot->height) {
        VkImage new_img = VK_NULL_HANDLE;
        VkDeviceMemory new_mem = VK_NULL_HANDLE;
        VkImageView new_view = VK_NULL_HANDLE;
        if (!create_gpu_image(vk, width, height, slot->format, &new_img, &new_mem, &new_view)) {
            return FLANGE_ERR_VULKAN_INIT;
        }
        flange_vk_defer_push_image(&vk->defer, flange_vk_defer_retire_frame(vk),
                                   slot->image, slot->view, slot->mem);
        slot->image = new_img;
        slot->mem = new_mem;
        slot->view = new_view;
        slot->width = width;
        slot->height = height;
        slot->initialized = false;

        vkDeviceWaitIdle(vk->device);
        for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
            VkDescriptorImageInfo dii = {
                .sampler = vk->image.sampler,
                .imageView = slot->view,
                .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
            };
            VkWriteDescriptorSet write = {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = slot->desc_sets[i],
                .dstBinding = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &dii,
            };
            vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
        }
    }

    return upload_rgba8_sync2(vk, slot, width, height, rgba8_pixels) ? FLANGE_OK
                                                                     : FLANGE_ERR_VULKAN_INIT;
}

void flange_vk_image_destroy(FlangeVk *vk, FlangeHandle handle) {
    if (!vk || !vk->device) {
        return;
    }
    FlangeVkImageSys *sys = &vk->image;
    FlangeVkImageSlot *slot = resolve_slot(sys, handle);
    if (!slot) {
        return;
    }

    uint32_t retire_frame = flange_vk_defer_retire_frame(vk);
    flange_vk_defer_push_image(&vk->defer, retire_frame, slot->image, slot->view, slot->mem);
    if (slot->desc_sets[0]) {
        DeferredDescFree *df = calloc(1, sizeof(*df));
        if (df) {
            df->pool = sys->desc_pool;
            df->count = FLANGE_MAX_FRAMES_IN_FLIGHT;
            for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
                df->sets[i] = slot->desc_sets[i];
            }
            flange_vk_defer_push_custom(&vk->defer, retire_frame,
                                        deferred_free_desc_sets, df);
        } else {
            vkDeviceWaitIdle(vk->device);
            vkFreeDescriptorSets(vk->device, sys->desc_pool, FLANGE_MAX_FRAMES_IN_FLIGHT, slot->desc_sets);
        }
        for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
            slot->desc_sets[i] = VK_NULL_HANDLE;
        }
    }
    slot->image = VK_NULL_HANDLE;
    slot->view = VK_NULL_HANDLE;
    slot->mem = VK_NULL_HANDLE;
    slot->width = 0;
    slot->height = 0;
    slot->initialized = false;
    slot->alive = false;
    slot->generation++;
    if (slot->generation == 0) {
        slot->generation = 1;
    }
}

void flange_vk_image_draw(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                          FlangeHandle handle, FlangeRect bounds, FlangeRect uv,
                          const float corner_radii[4], FlangeColor tint,
                          uint32_t clip_id) {
    FlangeVkImageSys *sys = &vk->image;
    if (!sys->pipeline || bounds.w <= 0.0f || bounds.h <= 0.0f) {
        return;
    }
    FlangeVkImageSlot *slot = resolve_slot(sys, handle);
    if (!slot || !slot->initialized) {
        return;
    }

    VkViewport vp = {
        .x = 0.0f,
        .y = 0.0f,
        .width = (float)vk->swapchain_extent.width,
        .height = (float)vk->swapchain_extent.height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    VkRect2D scissor = {
        .offset = { 0, 0 },
        .extent = vk->swapchain_extent,
    };
    float vp_w = 0.0f, vp_h = 0.0f;
    flange_vk_logical_viewport(vk, &vp_w, &vp_h);
    ImagePushConstants pc = {
        .viewport_w = vp_w,
        .viewport_h = vp_h,
        .clip_count = vk->clip_count[frame_idx],
        .is_srgb = vk->is_srgb_swapchain ? 1u : 0u,
        .clip_id = clip_id,
        .bounds = { bounds.x, bounds.y, bounds.w, bounds.h },
        .uv = { uv.x, uv.y, uv.w, uv.h },
        .corner_radii = {
            corner_radii ? corner_radii[0] : 0.0f,
            corner_radii ? corner_radii[1] : 0.0f,
            corner_radii ? corner_radii[2] : 0.0f,
            corner_radii ? corner_radii[3] : 0.0f,
        },
        .tint = { tint.r, tint.g, tint.b, tint.a },
    };

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sys->pipeline);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            sys->pipeline_layout, 0, 1, &slot->desc_sets[frame_idx], 0, NULL);
    vkCmdPushConstants(cmd, sys->pipeline_layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 6, 1, 0, 0);
}

void flange_vk_image_sys_destroy(FlangeVk *vk) {
    if (!vk || !vk->device) {
        return;
    }
    FlangeVkImageSys *sys = &vk->image;

    for (uint32_t i = 0; i < FLANGE_VK_MAX_IMAGES; i++) {
        FlangeVkImageSlot *slot = &sys->slots[i];
        if (slot->view) {
            vkDestroyImageView(vk->device, slot->view, NULL);
            slot->view = VK_NULL_HANDLE;
        }
        if (slot->image) {
            vkDestroyImage(vk->device, slot->image, NULL);
            slot->image = VK_NULL_HANDLE;
        }
        if (slot->mem) {
            vkFreeMemory(vk->device, slot->mem, NULL);
            slot->mem = VK_NULL_HANDLE;
        }
        for (uint32_t j = 0; j < FLANGE_MAX_FRAMES_IN_FLIGHT; j++) {
            slot->desc_sets[j] = VK_NULL_HANDLE;
        }
        slot->alive = false;
        slot->initialized = false;
    }
    if (sys->pipeline) {
        vkDestroyPipeline(vk->device, sys->pipeline, NULL);
        sys->pipeline = VK_NULL_HANDLE;
    }
    if (sys->pipeline_layout) {
        vkDestroyPipelineLayout(vk->device, sys->pipeline_layout, NULL);
        sys->pipeline_layout = VK_NULL_HANDLE;
    }
    if (sys->desc_pool) {
        vkDestroyDescriptorPool(vk->device, sys->desc_pool, NULL);
        sys->desc_pool = VK_NULL_HANDLE;
    }
    if (sys->desc_layout) {
        vkDestroyDescriptorSetLayout(vk->device, sys->desc_layout, NULL);
        sys->desc_layout = VK_NULL_HANDLE;
    }
    if (sys->sampler) {
        vkDestroySampler(vk->device, sys->sampler, NULL);
        sys->sampler = VK_NULL_HANDLE;
    }
}
