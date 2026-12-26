#include "vk_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FLANGE_SPV_DIR
#define FLANGE_SPV_DIR "build/shaders/spv"
#endif

typedef struct QuadPushConstants {
    float    viewport_w;
    float    viewport_h;
    uint32_t clip_count;
    uint32_t is_srgb;
} QuadPushConstants;

FLANGE_STATIC_ASSERT(sizeof(QuadPushConstants) == 16, "QuadPushConstants must be 16 bytes");

FlangeResult flange_vk_quad_init(FlangeVk *vk) {
    FlangeVkQuad *q = &vk->quad;
    VkDeviceSize buf_size = (VkDeviceSize)FLANGE_INITIAL_QUADS * sizeof(FlangeQuad);
    VkDeviceSize clip_size = (VkDeviceSize)FLANGE_MAX_CLIPS * sizeof(FlangeClip);

    /* 1. 1 SSBO persistente por frame-in-flight (comeca pequeno e dobra sob demanda) */
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (!flange_vk_create_mapped_buffer(vk, buf_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                            &q->bufs[i], &q->mems[i], &q->mapped[i])) {
            flange_vk_quad_destroy(vk);
            return FLANGE_ERR_VULKAN_INIT;
        }
        q->caps[i] = FLANGE_INITIAL_QUADS;
    }

    /* 2. Descriptor Set Layout:
     *    binding 0 = QuadBuffer SSBO (vertex)
     *    binding 1 = ClipBuffer SSBO (fragment) */
    VkDescriptorSetLayoutBinding binds[2] = {
        {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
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
    if (vkCreateDescriptorSetLayout(vk->device, &dl_ci, NULL, &q->desc_layout) != VK_SUCCESS) {
        flange_vk_quad_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* 3. Descriptor Pool */
    VkDescriptorPoolSize pool_size = {
        .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .descriptorCount = FLANGE_MAX_FRAMES_IN_FLIGHT * 2u,
    };
    VkDescriptorPoolCreateInfo dp_ci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .flags = 0,
        .maxSets = FLANGE_MAX_FRAMES_IN_FLIGHT,
        .poolSizeCount = 1,
        .pPoolSizes = &pool_size,
    };
    if (vkCreateDescriptorPool(vk->device, &dp_ci, NULL, &q->desc_pool) != VK_SUCCESS) {
        flange_vk_quad_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* 4. Aloca e vincula 1 DescriptorSet por frame-in-flight */
    VkDescriptorSetLayout layouts[FLANGE_MAX_FRAMES_IN_FLIGHT];
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        layouts[i] = q->desc_layout;
    }
    VkDescriptorSetAllocateInfo ds_ai = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = q->desc_pool,
        .descriptorSetCount = FLANGE_MAX_FRAMES_IN_FLIGHT,
        .pSetLayouts = layouts,
    };
    if (vkAllocateDescriptorSets(vk->device, &ds_ai, q->desc_sets) != VK_SUCCESS) {
        flange_vk_quad_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        VkDescriptorBufferInfo quad_dbi = {
            .buffer = q->bufs[i],
            .offset = 0,
            .range = buf_size,
        };
        VkDescriptorBufferInfo clip_dbi = {
            .buffer = vk->clip_bufs[i],
            .offset = 0,
            .range = clip_size,
        };
        VkWriteDescriptorSet writes[2] = {
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = q->desc_sets[i],
                .dstBinding = 0,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pBufferInfo = &quad_dbi,
            },
            {
                .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .dstSet = q->desc_sets[i],
                .dstBinding = 1,
                .descriptorCount = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .pBufferInfo = &clip_dbi,
            },
        };
        vkUpdateDescriptorSets(vk->device, 2, writes, 0, NULL);
    }

    /* 5. Pipeline Layout (DescriptorSet + Push Constants 16 B) */
    VkPushConstantRange push = {
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        .offset = 0,
        .size = sizeof(QuadPushConstants),
    };
    VkPipelineLayoutCreateInfo pl_ci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &q->desc_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &push,
    };
    if (vkCreatePipelineLayout(vk->device, &pl_ci, NULL, &q->pipeline_layout) != VK_SUCCESS) {
        flange_vk_quad_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* 6. Carrega shaders SPIR-V */
    VkShaderModule vert_mod = VK_NULL_HANDLE;
    VkShaderModule frag_mod = VK_NULL_HANDLE;
    if (!flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/quad.vert.spv", &vert_mod) ||
        !flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/quad.frag.spv", &frag_mod)) {
        if (vert_mod) vkDestroyShaderModule(vk->device, vert_mod, NULL);
        if (frag_mod) vkDestroyShaderModule(vk->device, frag_mod, NULL);
        flange_vk_quad_destroy(vk);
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

    /* Alpha premultiplicado: ONE / ONE_MINUS_SRC_ALPHA */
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

    VkDynamicState dyn_states[2] = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
    };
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
        .layout = q->pipeline_layout,
        .renderPass = VK_NULL_HANDLE,
    };

    VkResult res = vkCreateGraphicsPipelines(vk->device, vk->pipeline_cache, 1, &gp_ci, NULL, &q->pipeline);
    vkDestroyShaderModule(vk->device, frag_mod, NULL);
    vkDestroyShaderModule(vk->device, vert_mod, NULL);

    if (res != VK_SUCCESS) {
        flange_vk_quad_destroy(vk);
        return FLANGE_ERR_VULKAN_INIT;
    }

    return FLANGE_OK;
}

static bool quad_grow_buffer(FlangeVk *vk, uint32_t frame_idx, uint32_t needed_count) {
    FlangeVkQuad *q = &vk->quad;
    uint32_t new_cap = (q->caps[frame_idx] > 0) ? q->caps[frame_idx] : FLANGE_INITIAL_QUADS;
    while (new_cap < needed_count && new_cap < FLANGE_MAX_QUADS) {
        if (new_cap > FLANGE_MAX_QUADS / 2u) {
            new_cap = FLANGE_MAX_QUADS;
        } else {
            new_cap *= 2u;
        }
    }
    if (new_cap <= q->caps[frame_idx]) {
        return true;
    }

    VkDeviceSize new_bytes = (VkDeviceSize)new_cap * sizeof(FlangeQuad);
    VkBuffer new_buf = VK_NULL_HANDLE;
    VkDeviceMemory new_mem = VK_NULL_HANDLE;
    void *new_ptr = NULL;
    if (!flange_vk_create_mapped_buffer(vk, new_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                        &new_buf, &new_mem, &new_ptr)) {
        return false;
    }

    if (q->mapped[frame_idx] && q->mems[frame_idx]) {
        vkUnmapMemory(vk->device, q->mems[frame_idx]);
    }
    if (q->bufs[frame_idx] || q->mems[frame_idx]) {
        flange_vk_defer_push_buffer(&vk->defer, frame_idx,
                                    q->bufs[frame_idx], q->mems[frame_idx]);
    }

    q->bufs[frame_idx] = new_buf;
    q->mems[frame_idx] = new_mem;
    q->mapped[frame_idx] = new_ptr;
    q->caps[frame_idx] = new_cap;

    VkDescriptorBufferInfo quad_dbi = {
        .buffer = new_buf,
        .offset = 0,
        .range = new_bytes,
    };
    VkWriteDescriptorSet write = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = q->desc_sets[frame_idx],
        .dstBinding = 0,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .pBufferInfo = &quad_dbi,
    };
    vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
    return true;
}

uint32_t flange_vk_quad_upload(FlangeVk *vk, uint32_t frame_idx, const FlangeFrameDesc *frame) {
    FlangeVkQuad *q = &vk->quad;
    if (!frame || !frame->data || frame->quad_count == 0) {
        return 0;
    }

    uint32_t count = frame->quad_count;
    if (count > FLANGE_MAX_QUADS) {
        count = FLANGE_MAX_QUADS;
    }

    if (count > q->caps[frame_idx]) {
        if (!quad_grow_buffer(vk, frame_idx, count)) {
            count = q->caps[frame_idx];
            if (count == 0) {
                return 0;
            }
        }
    }

    /* Validação overflow-safe em size_t contra buffer over-read na arena */
    size_t count_sz = (size_t)count;
    if (count_sz > SIZE_MAX / sizeof(FlangeQuad)) {
        return 0;
    }
    size_t offset = (size_t)frame->quad_offset;
    size_t bytes = count_sz * sizeof(FlangeQuad);
    size_t arena_size = (size_t)frame->size;
    if (offset > arena_size || bytes > (arena_size - offset)) {
        return 0;
    }

    const uint8_t *base = (const uint8_t *)frame->data;
    memcpy(q->mapped[frame_idx], base + offset, bytes);
    return count;
}

void flange_vk_quad_draw_range(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                               uint32_t first, uint32_t count) {
    FlangeVkQuad *q = &vk->quad;
    if (!q->pipeline || count == 0 || first >= FLANGE_MAX_QUADS) {
        return;
    }
    if (count > FLANGE_MAX_QUADS - first) {
        count = FLANGE_MAX_QUADS - first;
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
    QuadPushConstants pc = {
        .viewport_w = vp_w,
        .viewport_h = vp_h,
        .clip_count = vk->clip_count[frame_idx],
        .is_srgb = vk->is_srgb_swapchain ? 1u : 0u,
    };

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, q->pipeline);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            q->pipeline_layout, 0, 1, &q->desc_sets[frame_idx], 0, NULL);
    vkCmdPushConstants(cmd, q->pipeline_layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 6, count, 0, first);
}

void flange_vk_quad_draw(FlangeVk *vk, VkCommandBuffer cmd,
                         uint32_t frame_idx, const FlangeFrameDesc *frame) {
    (void)flange_vk_upload_clips(vk, frame_idx, frame);
    uint32_t count = flange_vk_quad_upload(vk, frame_idx, frame);
    if (count > 0) {
        flange_vk_quad_draw_range(vk, cmd, frame_idx, 0, count);
    }
}

void flange_vk_quad_destroy(FlangeVk *vk) {
    if (!vk->device) {
        return;
    }
    FlangeVkQuad *q = &vk->quad;

    if (q->pipeline) {
        vkDestroyPipeline(vk->device, q->pipeline, NULL);
        q->pipeline = VK_NULL_HANDLE;
    }
    if (q->pipeline_layout) {
        vkDestroyPipelineLayout(vk->device, q->pipeline_layout, NULL);
        q->pipeline_layout = VK_NULL_HANDLE;
    }
    if (q->desc_pool) {
        vkDestroyDescriptorPool(vk->device, q->desc_pool, NULL);
        q->desc_pool = VK_NULL_HANDLE;
    }
    if (q->desc_layout) {
        vkDestroyDescriptorSetLayout(vk->device, q->desc_layout, NULL);
        q->desc_layout = VK_NULL_HANDLE;
    }
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        q->desc_sets[i] = VK_NULL_HANDLE;
        if (q->mapped[i] && q->mems[i]) {
            vkUnmapMemory(vk->device, q->mems[i]);
            q->mapped[i] = NULL;
        }
        if (q->bufs[i]) {
            vkDestroyBuffer(vk->device, q->bufs[i], NULL);
            q->bufs[i] = VK_NULL_HANDLE;
        }
        if (q->mems[i]) {
            vkFreeMemory(vk->device, q->mems[i], NULL);
            q->mems[i] = VK_NULL_HANDLE;
        }
        q->caps[i] = 0;
    }
}
