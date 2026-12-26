#include "vk_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FLANGE_SPV_DIR
#define FLANGE_SPV_DIR "build/shaders/spv"
#endif

typedef struct TextPushConstants {
    float    viewport_w;
    float    viewport_h;
    uint32_t clip_count;
    uint32_t is_srgb;
    uint32_t clip_id;
    uint32_t _pad;
} TextPushConstants;

FLANGE_STATIC_ASSERT(sizeof(TextPushConstants) == 24, "TextPushConstants must be 24 bytes");

FlangeResult flange_vk_text_init(FlangeVk *vk) {
    FlangeVkText *t = &vk->text;
    VkDeviceSize atlas_bytes = (VkDeviceSize)FLANGE_ATLAS_SIZE * (VkDeviceSize)FLANGE_ATLAS_SIZE;
    VkDeviceSize color_atlas_bytes = (VkDeviceSize)FLANGE_COLOR_ATLAS_SIZE * (VkDeviceSize)FLANGE_COLOR_ATLAS_SIZE * 4u;
    VkDeviceSize glyph_bytes = (VkDeviceSize)FLANGE_INITIAL_GLYPHS * sizeof(FlangeGlyph);
    VkDeviceSize clip_bytes  = (VkDeviceSize)FLANGE_MAX_CLIPS * sizeof(FlangeClip);

    /* 1. Textura do Atlas (R8_UNORM, 1024x1024) */
    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8_UNORM,
        .extent = { FLANGE_ATLAS_SIZE, FLANGE_ATLAS_SIZE, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(vk->device, &ici, NULL, &t->atlas_img) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkMemoryRequirements ireq;
    vkGetImageMemoryRequirements(vk->device, t->atlas_img, &ireq);
    uint32_t imem_idx = 0;
    if (!flange_vk_find_memory_type(vk->physical_device, ireq.memoryTypeBits,
                                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &imem_idx)) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }
    VkMemoryAllocateInfo imai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = ireq.size,
        .memoryTypeIndex = imem_idx,
    };
    if (vkAllocateMemory(vk->device, &imai, NULL, &t->atlas_mem) != VK_SUCCESS ||
        vkBindImageMemory(vk->device, t->atlas_img, t->atlas_mem, 0) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkImageViewCreateInfo ivci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t->atlas_img,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = VK_FORMAT_R8_UNORM,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .levelCount = 1,
            .layerCount = 1,
        },
    };
    if (vkCreateImageView(vk->device, &ivci, NULL, &t->atlas_view) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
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
    if (vkCreateSampler(vk->device, &sci, NULL, &t->atlas_sampler) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* 1b. Textura do Atlas de Color Emojis (R8G8B8A8_SRGB, 512x512) */
    VkImageCreateInfo cici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_SRGB,
        .extent = { FLANGE_COLOR_ATLAS_SIZE, FLANGE_COLOR_ATLAS_SIZE, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    if (vkCreateImage(vk->device, &cici, NULL, &t->color_atlas_img) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkMemoryRequirements cireq;
    vkGetImageMemoryRequirements(vk->device, t->color_atlas_img, &cireq);
    uint32_t cimem_idx = 0;
    if (!flange_vk_find_memory_type(vk->physical_device, cireq.memoryTypeBits,
                                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &cimem_idx)) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }
    VkMemoryAllocateInfo cimai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = cireq.size,
        .memoryTypeIndex = cimem_idx,
    };
    if (vkAllocateMemory(vk->device, &cimai, NULL, &t->color_atlas_mem) != VK_SUCCESS ||
        vkBindImageMemory(vk->device, t->color_atlas_img, t->color_atlas_mem, 0) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkImageViewCreateInfo civci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = t->color_atlas_img,
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_SRGB,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .levelCount = 1,
            .layerCount = 1,
        },
    };
    if (vkCreateImageView(vk->device, &civci, NULL, &t->color_atlas_view) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* 2. Staging buffers + SSBOs de glifos por frame-in-flight (crescem sob demanda) */
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (!flange_vk_create_mapped_buffer(vk, atlas_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                            &t->staging_bufs[i], &t->staging_mems[i], &t->staging_mapped[i]) ||
            !flange_vk_create_mapped_buffer(vk, color_atlas_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                            &t->color_staging_bufs[i], &t->color_staging_mems[i], &t->color_staging_mapped[i]) ||
            !flange_vk_create_mapped_buffer(vk, glyph_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                            &t->glyph_bufs[i], &t->glyph_mems[i], &t->glyph_mapped[i])) {
            flange_vk_text_destroy(vk);
            return FLANGE_ERR_VULKAN_INIT;
        }
        t->glyph_caps[i] = FLANGE_INITIAL_GLYPHS;
    }

    /* 3. Descriptor Set Layout:
     *    binding 0 = SSBO glifos (vertex)
     *    binding 1 = atlas R8 sampler2D (fragment)
     *    binding 2 = SSBO clip_rects (fragment)
     *    binding 3 = color atlas RGBA8 sampler2D (fragment) */
    VkDescriptorSetLayoutBinding binds[4] = {
        {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
        },
        {
            .binding = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
        {
            .binding = 2,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
        {
            .binding = 3,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        },
    };
    VkDescriptorSetLayoutCreateInfo dl_ci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 4,
        .pBindings = binds,
    };
    if (vkCreateDescriptorSetLayout(vk->device, &dl_ci, NULL, &t->desc_layout) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkDescriptorPoolSize sizes[2] = {
        { .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         .descriptorCount = FLANGE_MAX_FRAMES_IN_FLIGHT * 2u },
        { .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = FLANGE_MAX_FRAMES_IN_FLIGHT * 2u },
    };
    VkDescriptorPoolCreateInfo dp_ci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .flags = 0,
        .maxSets = FLANGE_MAX_FRAMES_IN_FLIGHT,
        .poolSizeCount = 2,
        .pPoolSizes = sizes,
    };
    if (vkCreateDescriptorPool(vk->device, &dp_ci, NULL, &t->desc_pool) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkDescriptorSetLayout layouts[FLANGE_MAX_FRAMES_IN_FLIGHT];
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        layouts[i] = t->desc_layout;
    }
    VkDescriptorSetAllocateInfo ds_ai = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = t->desc_pool,
        .descriptorSetCount = FLANGE_MAX_FRAMES_IN_FLIGHT,
        .pSetLayouts = layouts,
    };
    if (vkAllocateDescriptorSets(vk->device, &ds_ai, t->desc_sets) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        VkDescriptorBufferInfo glyph_dbi = {
            .buffer = t->glyph_bufs[i],
            .offset = 0,
            .range = glyph_bytes,
        };
        VkDescriptorImageInfo dii = {
            .sampler = t->atlas_sampler,
            .imageView = t->atlas_view,
            .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        };
        VkDescriptorBufferInfo clip_dbi = {
            .buffer = vk->clip_bufs[i],
            .offset = 0,
            .range = clip_bytes,
        };
        VkDescriptorImageInfo cdii = {
            .sampler = t->atlas_sampler,
            .imageView = t->color_atlas_view,
            .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        };
        VkWriteDescriptorSet writes[4] = {
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = t->desc_sets[i],
                .dstBinding = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pBufferInfo = &glyph_dbi,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = t->desc_sets[i],
                .dstBinding = 1,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &dii,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = t->desc_sets[i],
                .dstBinding = 2,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pBufferInfo = &clip_dbi,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = t->desc_sets[i],
                .dstBinding = 3,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .pImageInfo = &cdii,
            },
        };
        vkUpdateDescriptorSets(vk->device, 4, writes, 0, NULL);
    }

    /* 4. Pipeline Layout + Graphics Pipeline (Dynamic Rendering + premultiplied alpha) */
    VkPushConstantRange push = {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(TextPushConstants),
    };
    VkPipelineLayoutCreateInfo pl_ci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &t->desc_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push,
    };
    if (vkCreatePipelineLayout(vk->device, &pl_ci, NULL, &t->pipeline_layout) != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkShaderModule vert_mod = VK_NULL_HANDLE;
    VkShaderModule frag_mod = VK_NULL_HANDLE;
    if (!flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/text.vert.spv", &vert_mod) ||
        !flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/text.frag.spv", &frag_mod)) {
        if (vert_mod) vkDestroyShaderModule(vk->device, vert_mod, NULL);
        if (frag_mod) vkDestroyShaderModule(vk->device, frag_mod, NULL);
        flange_vk_text_destroy(vk);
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
        .layout = t->pipeline_layout,
        .renderPass = VK_NULL_HANDLE,
    };

    VkResult res = vkCreateGraphicsPipelines(vk->device, vk->pipeline_cache, 1, &gp_ci, NULL, &t->pipeline);
    vkDestroyShaderModule(vk->device, frag_mod, NULL);
    vkDestroyShaderModule(vk->device, vert_mod, NULL);

    if (res != VK_SUCCESS) {
        flange_vk_text_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    return FLANGE_OK;
}

static void upload_color_atlas_if_dirty(VkCommandBuffer cmd, FlangeVkText *t,
                                        uint32_t frame_idx, FlangeGlyphAtlas *color_atlas) {
    if (!t->color_atlas_img) {
        return;
    }

    if (!color_atlas || !color_atlas->pixels) {
        if (!t->color_atlas_initialized) {
            VkImageMemoryBarrier2 init_bar = {
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
                .srcAccessMask = 0,
                .dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                .dstAccessMask = VK_ACCESS_2_SHADER_READ_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = t->color_atlas_img,
                .subresourceRange = {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .levelCount = 1,
                    .layerCount = 1,
                },
            };
            VkDependencyInfo dep_init = {
                .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .imageMemoryBarrierCount = 1,
                .pImageMemoryBarriers = &init_bar,
            };
            vkCmdPipelineBarrier2(cmd, &dep_init);
            t->color_atlas_initialized = true;
        }
        return;
    }

    if (!color_atlas->dirty && t->color_atlas_initialized) {
        return;
    }

    uint32_t w = color_atlas->width;
    uint32_t h = color_atlas->height;
    if (w > FLANGE_COLOR_ATLAS_SIZE || h > FLANGE_COLOR_ATLAS_SIZE) {
        return;
    }

    uint32_t dx = 0, dy = 0, dw = w, dh = h;
    bool full_upload = !t->color_atlas_initialized;
    if (!full_upload) {
        if (!flange_atlas_get_dirty_rect(color_atlas, &dx, &dy, &dw, &dh)) {
            flange_atlas_clear_dirty(color_atlas);
            return;
        }
    }

    const size_t bpp = 4u;
    uint8_t *dst_base = (uint8_t *)t->color_staging_mapped[frame_idx];
    if (full_upload || (dx == 0 && dy == 0 && dw == w && dh == h)) {
        dx = 0;
        dy = 0;
        dw = w;
        dh = h;
        memcpy(dst_base, color_atlas->pixels, (size_t)w * (size_t)h * bpp);
    } else {
        for (uint32_t row = 0; row < dh; row++) {
            const uint8_t *src = color_atlas->pixels
                               + ((size_t)(dy + row) * (size_t)w + (size_t)dx) * bpp;
            uint8_t *dst = dst_base + (size_t)row * (size_t)dw * bpp;
            memcpy(dst, src, (size_t)dw * bpp);
        }
    }

    VkImageMemoryBarrier2 pre = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = t->color_atlas_initialized ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
                                                   : VK_PIPELINE_STAGE_2_NONE,
        .srcAccessMask = 0,
        .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout = t->color_atlas_initialized ? VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL
                                                : VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = t->color_atlas_img,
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
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .mipLevel = 0,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
        .imageOffset = { (int32_t)dx, (int32_t)dy, 0 },
        .imageExtent = { dw, dh, 1 },
    };
    vkCmdCopyBufferToImage(cmd, t->color_staging_bufs[frame_idx], t->color_atlas_img,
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
        .image = t->color_atlas_img,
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

    flange_atlas_clear_dirty(color_atlas);
    t->color_atlas_initialized = true;
}

void flange_vk_text_upload_if_dirty(FlangeVk *vk, VkCommandBuffer cmd,
                                    uint32_t frame_idx,
                                    FlangeGlyphAtlas *atlas,
                                    FlangeGlyphAtlas *color_atlas) {
    FlangeVkText *t = &vk->text;
    upload_color_atlas_if_dirty(cmd, t, frame_idx, color_atlas);
    if (!atlas || !atlas->pixels || !t->atlas_img) {
        return;
    }
    if (!atlas->dirty && t->atlas_initialized) {
        return;
    }

    uint32_t dx = 0, dy = 0, dw = atlas->width, dh = atlas->height;
    bool full_upload = !t->atlas_initialized;
    if (!full_upload) {
        if (!flange_atlas_get_dirty_rect(atlas, &dx, &dy, &dw, &dh)) {
            flange_atlas_clear_dirty(atlas);
            return;
        }
    }

    uint8_t *dst_base = (uint8_t *)t->staging_mapped[frame_idx];
    if (full_upload || (dx == 0 && dy == 0 && dw == atlas->width && dh == atlas->height)) {
        dx = 0;
        dy = 0;
        dw = atlas->width;
        dh = atlas->height;
        memcpy(dst_base, atlas->pixels, (size_t)atlas->width * (size_t)atlas->height);
    } else {
        for (uint32_t row = 0; row < dh; row++) {
            const uint8_t *src = atlas->pixels
                               + (size_t)(dy + row) * (size_t)atlas->width
                               + (size_t)dx;
            uint8_t *dst = dst_base + (size_t)row * (size_t)dw;
            memcpy(dst, src, (size_t)dw);
        }
    }

    /* 1. Pre-copy barrier (evita WAR hazard se ja foi amostrada antes) */
    VkImageMemoryBarrier2 pre = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = t->atlas_initialized ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
                                             : VK_PIPELINE_STAGE_2_NONE,
        .srcAccessMask = 0,
        .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .oldLayout = t->atlas_initialized ? VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL
                                          : VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = t->atlas_img,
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

    /* 2. Copia staging buffer -> VkImage (regiao dirty) */
    VkBufferImageCopy region = {
        .bufferOffset = 0,
        .bufferRowLength = 0,
        .bufferImageHeight = 0,
        .imageSubresource = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .mipLevel = 0,
            .baseArrayLayer = 0,
            .layerCount = 1,
        },
        .imageOffset = { (int32_t)dx, (int32_t)dy, 0 },
        .imageExtent = { dw, dh, 1 },
    };
    vkCmdCopyBufferToImage(cmd, t->staging_bufs[frame_idx], t->atlas_img,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    /* 3. Post-copy barrier: TRANSFER_DST -> READ_ONLY para Fragment Shader */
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
        .image = t->atlas_img,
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

    flange_atlas_clear_dirty(atlas);
    t->atlas_initialized = true;
}

static bool text_grow_glyph_buffer(FlangeVk *vk, uint32_t frame_idx, uint32_t needed_count) {
    FlangeVkText *t = &vk->text;
    uint32_t new_cap = (t->glyph_caps[frame_idx] > 0) ? t->glyph_caps[frame_idx] : FLANGE_INITIAL_GLYPHS;
    while (new_cap < needed_count && new_cap < FLANGE_MAX_GLYPHS) {
        if (new_cap > FLANGE_MAX_GLYPHS / 2u) {
            new_cap = FLANGE_MAX_GLYPHS;
        } else {
            new_cap *= 2u;
        }
    }
    if (new_cap <= t->glyph_caps[frame_idx]) {
        return true;
    }

    VkDeviceSize new_bytes = (VkDeviceSize)new_cap * sizeof(FlangeGlyph);
    VkBuffer new_buf = VK_NULL_HANDLE;
    VkDeviceMemory new_mem = VK_NULL_HANDLE;
    void *new_ptr = NULL;
    if (!flange_vk_create_mapped_buffer(vk, new_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                        &new_buf, &new_mem, &new_ptr)) {
        return false;
    }

    if (t->glyph_mapped[frame_idx] && t->glyph_mems[frame_idx]) {
        vkUnmapMemory(vk->device, t->glyph_mems[frame_idx]);
    }
    if (t->glyph_bufs[frame_idx] || t->glyph_mems[frame_idx]) {
        flange_vk_defer_push_buffer(&vk->defer, frame_idx,
                                    t->glyph_bufs[frame_idx], t->glyph_mems[frame_idx]);
    }

    t->glyph_bufs[frame_idx] = new_buf;
    t->glyph_mems[frame_idx] = new_mem;
    t->glyph_mapped[frame_idx] = new_ptr;
    t->glyph_caps[frame_idx] = new_cap;

    VkDescriptorBufferInfo glyph_dbi = {
        .buffer = new_buf,
        .offset = 0,
        .range = new_bytes,
    };
    VkWriteDescriptorSet write = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = t->desc_sets[frame_idx],
        .dstBinding = 0,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .pBufferInfo = &glyph_dbi,
    };
    vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
    return true;
}

uint32_t flange_vk_text_upload(FlangeVk *vk, uint32_t frame_idx, const FlangeFrameDesc *frame) {
    FlangeVkText *t = &vk->text;
    if (!frame || !frame->data || frame->glyph_count == 0) {
        return 0;
    }

    uint32_t count = frame->glyph_count;
    if (count > FLANGE_MAX_GLYPHS) {
        count = FLANGE_MAX_GLYPHS;
    }

    if (count > t->glyph_caps[frame_idx]) {
        if (!text_grow_glyph_buffer(vk, frame_idx, count)) {
            count = t->glyph_caps[frame_idx];
            if (count == 0) {
                return 0;
            }
        }
    }

    size_t count_sz = (size_t)count;
    if (count_sz > SIZE_MAX / sizeof(FlangeGlyph)) {
        return 0;
    }
    size_t offset = (size_t)frame->glyph_offset;
    size_t bytes = count_sz * sizeof(FlangeGlyph);
    size_t arena_size = (size_t)frame->size;
    if (offset > arena_size || bytes > (arena_size - offset)) {
        return 0;
    }

    const uint8_t *base = (const uint8_t *)frame->data;
    memcpy(t->glyph_mapped[frame_idx], base + offset, bytes);
    return count;
}

void flange_vk_text_draw_range(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                               uint32_t first, uint32_t count, uint32_t clip_id) {
    FlangeVkText *t = &vk->text;
    if (!t->pipeline || !t->atlas_initialized || count == 0 || first >= FLANGE_MAX_GLYPHS) {
        return;
    }
    if (count > FLANGE_MAX_GLYPHS - first) {
        count = FLANGE_MAX_GLYPHS - first;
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
    TextPushConstants pc = {
        .viewport_w = vp_w,
        .viewport_h = vp_h,
        .clip_count = vk->clip_count[frame_idx],
        .is_srgb = vk->is_srgb_swapchain ? 1u : 0u,
        .clip_id = clip_id,
        ._pad = 0,
    };

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, t->pipeline);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            t->pipeline_layout, 0, 1, &t->desc_sets[frame_idx], 0, NULL);
    vkCmdPushConstants(cmd, t->pipeline_layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 6, count, 0, first);
}

void flange_vk_text_draw(FlangeVk *vk, VkCommandBuffer cmd,
                         uint32_t frame_idx, const FlangeFrameDesc *frame) {
    uint32_t count = flange_vk_text_upload(vk, frame_idx, frame);
    if (count > 0) {
        flange_vk_text_draw_range(vk, cmd, frame_idx, 0, count, 0);
    }
}

void flange_vk_text_destroy(FlangeVk *vk) {
    if (!vk->device) {
        return;
    }
    FlangeVkText *t = &vk->text;

    if (t->pipeline) {
        vkDestroyPipeline(vk->device, t->pipeline, NULL);
        t->pipeline = VK_NULL_HANDLE;
    }
    if (t->pipeline_layout) {
        vkDestroyPipelineLayout(vk->device, t->pipeline_layout, NULL);
        t->pipeline_layout = VK_NULL_HANDLE;
    }
    if (t->desc_pool) {
        vkDestroyDescriptorPool(vk->device, t->desc_pool, NULL);
        t->desc_pool = VK_NULL_HANDLE;
    }
    if (t->desc_layout) {
        vkDestroyDescriptorSetLayout(vk->device, t->desc_layout, NULL);
        t->desc_layout = VK_NULL_HANDLE;
    }
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        t->desc_sets[i] = VK_NULL_HANDLE;
        if (t->glyph_mapped[i] && t->glyph_mems[i]) {
            vkUnmapMemory(vk->device, t->glyph_mems[i]);
            t->glyph_mapped[i] = NULL;
        }
        if (t->glyph_bufs[i]) {
            vkDestroyBuffer(vk->device, t->glyph_bufs[i], NULL);
            t->glyph_bufs[i] = VK_NULL_HANDLE;
        }
        if (t->glyph_mems[i]) {
            vkFreeMemory(vk->device, t->glyph_mems[i], NULL);
            t->glyph_mems[i] = VK_NULL_HANDLE;
        }
        t->glyph_caps[i] = 0;
        if (t->staging_mapped[i] && t->staging_mems[i]) {
            vkUnmapMemory(vk->device, t->staging_mems[i]);
            t->staging_mapped[i] = NULL;
        }
        if (t->staging_bufs[i]) {
            vkDestroyBuffer(vk->device, t->staging_bufs[i], NULL);
            t->staging_bufs[i] = VK_NULL_HANDLE;
        }
        if (t->staging_mems[i]) {
            vkFreeMemory(vk->device, t->staging_mems[i], NULL);
            t->staging_mems[i] = VK_NULL_HANDLE;
        }
        if (t->color_staging_mapped[i] && t->color_staging_mems[i]) {
            vkUnmapMemory(vk->device, t->color_staging_mems[i]);
            t->color_staging_mapped[i] = NULL;
        }
        if (t->color_staging_bufs[i]) {
            vkDestroyBuffer(vk->device, t->color_staging_bufs[i], NULL);
            t->color_staging_bufs[i] = VK_NULL_HANDLE;
        }
        if (t->color_staging_mems[i]) {
            vkFreeMemory(vk->device, t->color_staging_mems[i], NULL);
            t->color_staging_mems[i] = VK_NULL_HANDLE;
        }
    }
    if (t->color_atlas_view) {
        vkDestroyImageView(vk->device, t->color_atlas_view, NULL);
        t->color_atlas_view = VK_NULL_HANDLE;
    }
    if (t->color_atlas_img) {
        vkDestroyImage(vk->device, t->color_atlas_img, NULL);
        t->color_atlas_img = VK_NULL_HANDLE;
    }
    if (t->color_atlas_mem) {
        vkFreeMemory(vk->device, t->color_atlas_mem, NULL);
        t->color_atlas_mem = VK_NULL_HANDLE;
    }
    t->color_atlas_initialized = false;
    if (t->atlas_sampler) {
        vkDestroySampler(vk->device, t->atlas_sampler, NULL);
        t->atlas_sampler = VK_NULL_HANDLE;
    }
    if (t->atlas_view) {
        vkDestroyImageView(vk->device, t->atlas_view, NULL);
        t->atlas_view = VK_NULL_HANDLE;
    }
    if (t->atlas_img) {
        vkDestroyImage(vk->device, t->atlas_img, NULL);
        t->atlas_img = VK_NULL_HANDLE;
    }
    if (t->atlas_mem) {
        vkFreeMemory(vk->device, t->atlas_mem, NULL);
        t->atlas_mem = VK_NULL_HANDLE;
    }
    t->atlas_initialized = false;
}
