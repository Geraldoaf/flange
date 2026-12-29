#include "vk_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FLANGE_SPV_DIR
#define FLANGE_SPV_DIR "build/shaders/spv"
#endif

typedef struct PostPushConstants {
    float viewport_w;
    float viewport_h;
    float time_sec;
    float opacity;
    float cursor[4];
    float prev_cursor[4];
    float mouse[4];
    float area_bounds[4];
    float cursor_time;
    float password_mode;
    float area_active;
    float _pad;
} PostPushConstants;

FLANGE_STATIC_ASSERT(sizeof(PostPushConstants) == 96, "PostPushConstants must be 96 bytes");

FlangeResult flange_vk_post_init(FlangeVk *vk) {
    if (!vk) {
        return FLANGE_ERR_INVALID_ARG;
    }
    memset(&vk->post, 0, sizeof(vk->post));
    vk->post.uniforms.opacity = 1.0f;
    return FLANGE_OK;
}

FlangeResult flange_vk_post_set_uniforms(FlangeVk *vk, const FlangePostUniforms *uniforms) {
    if (!vk || !uniforms) {
        return FLANGE_ERR_INVALID_ARG;
    }
    vk->post.uniforms = *uniforms;
    return FLANGE_OK;
}

bool flange_vk_post_is_active(const FlangeVk *vk) {
    return vk && vk->post.active && vk->post.pass_count > 0 &&
           vk->post.pipelines[0] != VK_NULL_HANDLE;
}

static void post_destroy_ping(FlangeVk *vk, bool defer) {
    FlangeVkPost *p = &vk->post;
    uint32_t retire_frame = flange_vk_defer_retire_frame(vk);
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (!p->ping_img[i] && !p->ping_view[i] && !p->ping_mem[i]) {
            continue;
        }
        if (defer) {
            flange_vk_defer_push_image(&vk->defer, retire_frame,
                                       p->ping_img[i], p->ping_view[i], p->ping_mem[i]);
        } else {
            if (p->ping_view[i]) vkDestroyImageView(vk->device, p->ping_view[i], NULL);
            if (p->ping_img[i]) vkDestroyImage(vk->device, p->ping_img[i], NULL);
            if (p->ping_mem[i]) vkFreeMemory(vk->device, p->ping_mem[i], NULL);
        }
        p->ping_view[i] = VK_NULL_HANDLE;
        p->ping_img[i] = VK_NULL_HANDLE;
        p->ping_mem[i] = VK_NULL_HANDLE;
    }
    p->ping_extent.width = 0;
    p->ping_extent.height = 0;
}

static void post_destroy_target(FlangeVk *vk, bool defer) {
    FlangeVkPost *p = &vk->post;
    uint32_t retire_frame = flange_vk_defer_retire_frame(vk);
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (!p->target_img[i] && !p->target_view[i] && !p->target_mem[i]) {
            continue;
        }
        if (defer) {
            flange_vk_defer_push_image(&vk->defer, retire_frame,
                                       p->target_img[i], p->target_view[i], p->target_mem[i]);
        } else {
            if (p->target_view[i]) vkDestroyImageView(vk->device, p->target_view[i], NULL);
            if (p->target_img[i]) vkDestroyImage(vk->device, p->target_img[i], NULL);
            if (p->target_mem[i]) vkFreeMemory(vk->device, p->target_mem[i], NULL);
        }
        p->target_view[i] = VK_NULL_HANDLE;
        p->target_img[i] = VK_NULL_HANDLE;
        p->target_mem[i] = VK_NULL_HANDLE;
    }
    p->target_extent.width = 0;
    p->target_extent.height = 0;
}

static bool post_ensure_descriptors(FlangeVk *vk) {
    FlangeVkPost *p = &vk->post;
    if (!p->sampler) {
        VkSamplerCreateInfo sci = {
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR,
            .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        };
        if (vkCreateSampler(vk->device, &sci, NULL, &p->sampler) != VK_SUCCESS) {
            return false;
        }
    }
    if (!p->desc_layout) {
        VkDescriptorSetLayoutBinding bind = {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        };
        VkDescriptorSetLayoutCreateInfo dl_ci = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = 1,
            .pBindings = &bind,
        };
        if (vkCreateDescriptorSetLayout(vk->device, &dl_ci, NULL, &p->desc_layout) != VK_SUCCESS) {
            return false;
        }
    }
    if (!p->desc_pool) {
        uint32_t total_sets = FLANGE_MAX_FRAMES_IN_FLIGHT * 2u * (1u + FLANGE_VK_MAX_POST_REGIONS);
        VkDescriptorPoolSize pool_size = {
            .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = total_sets,
        };
        VkDescriptorPoolCreateInfo dp_ci = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = total_sets,
            .poolSizeCount = 1,
            .pPoolSizes = &pool_size,
        };
        if (vkCreateDescriptorPool(vk->device, &dp_ci, NULL, &p->desc_pool) != VK_SUCCESS) {
            return false;
        }
    }
    if (!p->desc_set[0]) {
        VkDescriptorSetLayout layouts[FLANGE_MAX_FRAMES_IN_FLIGHT];
        for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
            layouts[i] = p->desc_layout;
        }
        VkDescriptorSetAllocateInfo ds_ai = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = p->desc_pool,
            .descriptorSetCount = FLANGE_MAX_FRAMES_IN_FLIGHT,
            .pSetLayouts = layouts,
        };
        if (vkAllocateDescriptorSets(vk->device, &ds_ai, p->desc_set) != VK_SUCCESS) {
            return false;
        }
        if (vkAllocateDescriptorSets(vk->device, &ds_ai, p->ping_desc_set) != VK_SUCCESS) {
            return false;
        }
        for (uint32_t r = 0; r < FLANGE_VK_MAX_POST_REGIONS; r++) {
            if (vkAllocateDescriptorSets(vk->device, &ds_ai, p->regions[r].desc_set) != VK_SUCCESS) {
                return false;
            }
            if (vkAllocateDescriptorSets(vk->device, &ds_ai, p->regions[r].ping_desc_set) != VK_SUCCESS) {
                return false;
            }
        }
    }
    if (!p->pipeline_layout) {
        VkPushConstantRange push = {
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            .offset = 0,
            .size = sizeof(PostPushConstants),
        };
        VkPipelineLayoutCreateInfo pl_ci = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &p->desc_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push,
        };
        if (vkCreatePipelineLayout(vk->device, &pl_ci, NULL, &p->pipeline_layout) != VK_SUCCESS) {
            return false;
        }
    }
    return true;
}

FlangeResult flange_vk_post_ensure_target_extent(FlangeVk *vk, VkExtent2D extent) {
    FlangeVkPost *p = &vk->post;
    if ((!p->active && !p->blur.active) ||
        extent.width == 0 || extent.height == 0) {
        return FLANGE_OK;
    }
    if (p->target_img[0] &&
        p->target_extent.width == extent.width &&
        p->target_extent.height == extent.height) {
        goto ensure_ping;
    }

    if (!post_ensure_descriptors(vk)) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    post_destroy_target(vk, true);

    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = vk->swapchain_format,
        .extent = { extent.width, extent.height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (vkCreateImage(vk->device, &ici, NULL, &p->target_img[i]) != VK_SUCCESS) {
            post_destroy_target(vk, false);
            return FLANGE_ERR_VULKAN_INIT;
        }

        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(vk->device, p->target_img[i], &req);
        uint32_t mem_idx = 0;
        if (!flange_vk_find_memory_type(vk->physical_device, req.memoryTypeBits,
                                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mem_idx)) {
            post_destroy_target(vk, false);
            return FLANGE_ERR_VULKAN_INIT;
        }
        VkMemoryAllocateInfo mai = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = req.size,
            .memoryTypeIndex = mem_idx,
        };
        if (vkAllocateMemory(vk->device, &mai, NULL, &p->target_mem[i]) != VK_SUCCESS ||
            vkBindImageMemory(vk->device, p->target_img[i], p->target_mem[i], 0) != VK_SUCCESS) {
            post_destroy_target(vk, false);
            return FLANGE_ERR_VULKAN_INIT;
        }

        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = p->target_img[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = vk->swapchain_format,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        if (vkCreateImageView(vk->device, &ivci, NULL, &p->target_view[i]) != VK_SUCCESS) {
            post_destroy_target(vk, false);
            return FLANGE_ERR_VULKAN_INIT;
        }

        VkDescriptorImageInfo dii = {
            .sampler = p->sampler,
            .imageView = p->target_view[i],
            .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        };
        VkWriteDescriptorSet write = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = p->desc_set[i],
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &dii,
        };
        vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
    }

    p->target_extent = extent;

ensure_ping:
    if (p->pass_count <= 1) {
        return FLANGE_OK;
    }
    if (p->ping_img[0] &&
        p->ping_extent.width == extent.width &&
        p->ping_extent.height == extent.height) {
        return FLANGE_OK;
    }
    if (!post_ensure_descriptors(vk)) {
        return FLANGE_ERR_VULKAN_INIT;
    }
    post_destroy_ping(vk, true);

    VkImageCreateInfo pici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = vk->swapchain_format,
        .extent = { extent.width, extent.height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (vkCreateImage(vk->device, &pici, NULL, &p->ping_img[i]) != VK_SUCCESS) {
            post_destroy_ping(vk, false);
            return FLANGE_ERR_VULKAN_INIT;
        }
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(vk->device, p->ping_img[i], &req);
        uint32_t mem_idx = 0;
        if (!flange_vk_find_memory_type(vk->physical_device, req.memoryTypeBits,
                                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mem_idx)) {
            post_destroy_ping(vk, false);
            return FLANGE_ERR_VULKAN_INIT;
        }
        VkMemoryAllocateInfo mai = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = req.size,
            .memoryTypeIndex = mem_idx,
        };
        if (vkAllocateMemory(vk->device, &mai, NULL, &p->ping_mem[i]) != VK_SUCCESS ||
            vkBindImageMemory(vk->device, p->ping_img[i], p->ping_mem[i], 0) != VK_SUCCESS) {
            post_destroy_ping(vk, false);
            return FLANGE_ERR_VULKAN_INIT;
        }
        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = p->ping_img[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = vk->swapchain_format,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        if (vkCreateImageView(vk->device, &ivci, NULL, &p->ping_view[i]) != VK_SUCCESS) {
            post_destroy_ping(vk, false);
            return FLANGE_ERR_VULKAN_INIT;
        }
        VkDescriptorImageInfo dii = {
            .sampler = p->sampler,
            .imageView = p->ping_view[i],
            .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        };
        VkWriteDescriptorSet write = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = p->ping_desc_set[i],
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &dii,
        };
        vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
    }

    p->ping_extent = extent;
    return FLANGE_OK;
}

FlangeResult flange_vk_post_ensure_target(FlangeVk *vk) {
    return flange_vk_post_ensure_target_extent(vk, vk->swapchain_extent);
}

static FlangeResult post_build_pipeline(FlangeVk *vk, const uint32_t *spv_code,
                                        size_t spv_bytes, bool enable_blend,
                                        VkPipeline *out_pipe) {
    if (!vk || !vk->device || !spv_code || spv_bytes == 0 || (spv_bytes % 4u) != 0) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (!post_ensure_descriptors(vk)) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkShaderModule vert_mod = VK_NULL_HANDLE;
    if (!flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/fullscreen.vert.spv", &vert_mod)) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkShaderModuleCreateInfo fci = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = spv_bytes,
        .pCode = spv_code,
    };
    VkShaderModule frag_mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(vk->device, &fci, NULL, &frag_mod) != VK_SUCCESS) {
        vkDestroyShaderModule(vk->device, vert_mod, NULL);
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
        .blendEnable = enable_blend ? VK_TRUE : VK_FALSE,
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
        .layout = vk->post.pipeline_layout,
        .renderPass = VK_NULL_HANDLE,
    };

    VkResult res = vkCreateGraphicsPipelines(vk->device, vk->pipeline_cache, 1, &gp_ci, NULL, out_pipe);
    vkDestroyShaderModule(vk->device, frag_mod, NULL);
    vkDestroyShaderModule(vk->device, vert_mod, NULL);

    return (res == VK_SUCCESS) ? FLANGE_OK : FLANGE_ERR_VULKAN_INIT;
}

FlangeResult flange_vk_post_set_shader_spv(FlangeVk *vk, const uint32_t *spv_code,
                                           size_t spv_bytes) {
    VkPipeline new_pipe = VK_NULL_HANDLE;
    FlangeResult res = post_build_pipeline(vk, spv_code, spv_bytes, false, &new_pipe);
    if (res != FLANGE_OK) {
        return res;
    }
    VkPipeline new_blend_pipe = VK_NULL_HANDLE;
    res = post_build_pipeline(vk, spv_code, spv_bytes, true, &new_blend_pipe);
    if (res != FLANGE_OK) {
        vkDestroyPipeline(vk->device, new_pipe, NULL);
        return res;
    }

    for (uint32_t i = 0; i < vk->post.pass_count; i++) {
        if (vk->post.pipelines[i]) {
            flange_vk_defer_push_pipeline(&vk->defer, flange_vk_defer_retire_frame(vk),
                                          vk->post.pipelines[i]);
            vk->post.pipelines[i] = VK_NULL_HANDLE;
        }
        if (vk->post.blend_pipelines[i]) {
            flange_vk_defer_push_pipeline(&vk->defer, flange_vk_defer_retire_frame(vk),
                                          vk->post.blend_pipelines[i]);
            vk->post.blend_pipelines[i] = VK_NULL_HANDLE;
        }
    }
    vk->post.pipelines[0] = new_pipe;
    vk->post.blend_pipelines[0] = new_blend_pipe;
    vk->post.pass_count = 1;
    vk->post.active = true;

    return flange_vk_post_ensure_target(vk);
}

FlangeResult flange_vk_post_add_shader_spv(FlangeVk *vk, const uint32_t *spv_code,
                                           size_t spv_bytes) {
    if (!vk || !vk->device) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (vk->post.pass_count >= FLANGE_VK_MAX_POST_PASSES) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    VkPipeline new_pipe = VK_NULL_HANDLE;
    FlangeResult res = post_build_pipeline(vk, spv_code, spv_bytes, false, &new_pipe);
    if (res != FLANGE_OK) {
        return res;
    }
    VkPipeline new_blend_pipe = VK_NULL_HANDLE;
    res = post_build_pipeline(vk, spv_code, spv_bytes, true, &new_blend_pipe);
    if (res != FLANGE_OK) {
        vkDestroyPipeline(vk->device, new_pipe, NULL);
        return res;
    }
    uint32_t idx = vk->post.pass_count++;
    vk->post.pipelines[idx] = new_pipe;
    vk->post.blend_pipelines[idx] = new_blend_pipe;
    vk->post.active = true;
    return flange_vk_post_ensure_target(vk);
}

uint32_t flange_vk_post_pass_count(const FlangeVk *vk) {
    return vk ? vk->post.pass_count : 0;
}

static PostPushConstants post_build_push_constants(const FlangeVk *vk, float time_sec) {
    const FlangePostUniforms *u = &vk->post.uniforms;
    bool has_area = (u->area_bounds.w > 0.0f && u->area_bounds.h > 0.0f);
    return (PostPushConstants){
        .viewport_w = (float)vk->swapchain_extent.width,
        .viewport_h = (float)vk->swapchain_extent.height,
        .time_sec = time_sec,
        .opacity = u->opacity,
        .cursor = { u->cursor[0], u->cursor[1], u->cursor[2], u->cursor[3] },
        .prev_cursor = { u->prev_cursor[0], u->prev_cursor[1], u->prev_cursor[2], u->prev_cursor[3] },
        .mouse = { u->mouse[0], u->mouse[1], u->mouse[2], u->mouse[3] },
        .area_bounds = { u->area_bounds.x, u->area_bounds.y, u->area_bounds.w, u->area_bounds.h },
        .cursor_time = u->cursor_time,
        .password_mode = u->password_mode,
        .area_active = has_area ? 1.0f : 0.0f,
        ._pad = 0.0f,
    };
}

static void post_transition(VkCommandBuffer cmd, VkImage img,
                            VkImageLayout old_l, VkImageLayout new_l,
                            VkPipelineStageFlags2 src_s, VkAccessFlags2 src_a,
                            VkPipelineStageFlags2 dst_s, VkAccessFlags2 dst_a) {
    VkImageMemoryBarrier2 b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = src_s,
        .srcAccessMask = src_a,
        .dstStageMask = dst_s,
        .dstAccessMask = dst_a,
        .oldLayout = old_l,
        .newLayout = new_l,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .levelCount = 1,
            .layerCount = 1,
        },
    };
    VkDependencyInfo dep = {
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &b,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
}

void flange_vk_post_record_intermediate_passes_extent(FlangeVk *vk, VkCommandBuffer cmd,
                                                      uint32_t frame_idx, float time_sec,
                                                      VkExtent2D extent) {
    FlangeVkPost *p = &vk->post;
    if (!p->active || p->pass_count <= 1 || !p->ping_img[frame_idx] ||
        extent.width == 0 || extent.height == 0) {
        return;
    }

    VkViewport vp = {
        .x = 0.0f,
        .y = 0.0f,
        .width = (float)extent.width,
        .height = (float)extent.height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    VkRect2D scissor = {
        .offset = { 0, 0 },
        .extent = extent,
    };
    PostPushConstants pc = post_build_push_constants(vk, time_sec);
    pc.viewport_w = (float)extent.width;
    pc.viewport_h = (float)extent.height;

    for (uint32_t i = 0; i + 1 < p->pass_count; i++) {
        VkDescriptorSet src_set = (i % 2u == 0u) ? p->desc_set[frame_idx] : p->ping_desc_set[frame_idx];
        VkImage dst_img         = (i % 2u == 0u) ? p->ping_img[frame_idx] : p->target_img[frame_idx];
        VkImageView dst_view    = (i % 2u == 0u) ? p->ping_view[frame_idx] : p->target_view[frame_idx];

        post_transition(cmd, dst_img,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

        VkRenderingAttachmentInfo att = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = dst_view,
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };
        VkRenderingInfo ri = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = { .extent = extent },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &att,
        };
        vkCmdBeginRendering(cmd, &ri);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->pipelines[i]);
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                p->pipeline_layout, 0, 1, &src_set, 0, NULL);
        vkCmdPushConstants(cmd, p->pipeline_layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);

        post_transition(cmd, dst_img,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_2_SHADER_READ_BIT);
    }
}

void flange_vk_post_record_intermediate_passes(FlangeVk *vk, VkCommandBuffer cmd,
                                               uint32_t frame_idx, float time_sec) {
    flange_vk_post_record_intermediate_passes_extent(vk, cmd, frame_idx, time_sec,
                                                     vk->swapchain_extent);
}

FlangeResult flange_vk_post_set_shader_file(FlangeVk *vk, const char *spv_path) {
    if (!vk || !spv_path) {
        return FLANGE_ERR_INVALID_ARG;
    }
    FILE *f = fopen(spv_path, "rb");
    if (!f) {
        fprintf(stderr, "flange: nao foi possivel abrir post shader: %s\n", spv_path);
        return FLANGE_ERR_INVALID_ARG;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return FLANGE_ERR_INVALID_ARG;
    }
    long sz = ftell(f);
    if (sz <= 0 || (sz % 4) != 0) {
        fclose(f);
        return FLANGE_ERR_INVALID_ARG;
    }
    rewind(f);

    uint32_t *code = malloc((size_t)sz);
    if (!code) {
        fclose(f);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    bool ok = (fread(code, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    if (!ok) {
        free(code);
        return FLANGE_ERR_INVALID_ARG;
    }

    FlangeResult res = flange_vk_post_set_shader_spv(vk, code, (size_t)sz);
    free(code);
    return res;
}

void flange_vk_post_clear_shader(FlangeVk *vk) {
    if (!vk || !vk->device) {
        return;
    }
    FlangeVkPost *p = &vk->post;
    p->active = false;
    for (uint32_t i = 0; i < p->pass_count; i++) {
        if (p->pipelines[i]) {
            flange_vk_defer_push_pipeline(&vk->defer, flange_vk_defer_retire_frame(vk),
                                          p->pipelines[i]);
            p->pipelines[i] = VK_NULL_HANDLE;
        }
        if (p->blend_pipelines[i]) {
            flange_vk_defer_push_pipeline(&vk->defer, flange_vk_defer_retire_frame(vk),
                                          p->blend_pipelines[i]);
            p->blend_pipelines[i] = VK_NULL_HANDLE;
        }
    }
    p->pass_count = 0;
    if (!vk->device_lost) {
        vkDeviceWaitIdle(vk->device);
    }
    post_destroy_ping(vk, true);
    if (!vk->device_lost) {
        vkDeviceWaitIdle(vk->device);
    }
    post_destroy_target(vk, true);
}

void flange_vk_post_draw_rect(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                              float time_sec, VkViewport vp, VkRect2D scissor,
                              VkExtent2D region_extent, bool use_blend) {
    FlangeVkPost *p = &vk->post;
    if (!p->active || p->pass_count == 0) {
        return;
    }
    uint32_t last_idx = p->pass_count - 1u;
    VkPipeline last_pipe = use_blend ? p->blend_pipelines[last_idx] : p->pipelines[last_idx];
    VkDescriptorSet src_set = (last_idx % 2u == 0u) ? p->desc_set[frame_idx]
                                                    : p->ping_desc_set[frame_idx];
    if (!last_pipe || !src_set) {
        return;
    }

    PostPushConstants pc = post_build_push_constants(vk, time_sec);
    pc.viewport_w = (float)region_extent.width;
    pc.viewport_h = (float)region_extent.height;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, last_pipe);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            p->pipeline_layout, 0, 1, &src_set, 0, NULL);
    vkCmdPushConstants(cmd, p->pipeline_layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

void flange_vk_post_draw(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                         float time_sec) {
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
    flange_vk_post_draw_rect(vk, cmd, frame_idx, time_sec, vp, scissor,
                             vk->swapchain_extent, false);
}

static void post_region_destroy_img_slot(FlangeVk *vk, FlangeVkPostRegionTarget *rt,
                                         uint32_t slot, bool is_ping, bool defer) {
    VkImage *imgs = is_ping ? rt->ping_img : rt->target_img;
    VkImageView *views = is_ping ? rt->ping_view : rt->target_view;
    VkDeviceMemory *mems = is_ping ? rt->ping_mem : rt->target_mem;
    VkExtent2D *extents = is_ping ? rt->ping_extent : rt->target_extent;

    if (imgs[slot] || views[slot] || mems[slot]) {
        if (defer) {
            flange_vk_defer_push_image(&vk->defer, flange_vk_defer_retire_frame(vk),
                                       imgs[slot], views[slot], mems[slot]);
        } else {
            if (views[slot]) vkDestroyImageView(vk->device, views[slot], NULL);
            if (imgs[slot]) vkDestroyImage(vk->device, imgs[slot], NULL);
            if (mems[slot]) vkFreeMemory(vk->device, mems[slot], NULL);
        }
        views[slot] = VK_NULL_HANDLE;
        imgs[slot] = VK_NULL_HANDLE;
        mems[slot] = VK_NULL_HANDLE;
    }
    extents[slot] = (VkExtent2D){ 0, 0 };
}

static void post_region_destroy_imgs(FlangeVk *vk, FlangeVkPostRegionTarget *rt,
                                     bool is_ping, bool defer) {
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        post_region_destroy_img_slot(vk, rt, i, is_ping, defer);
    }
}

static bool post_region_alloc_img_slot(FlangeVk *vk, FlangeVkPostRegionTarget *rt,
                                       uint32_t slot, VkExtent2D extent, bool is_ping) {
    VkImage *imgs = is_ping ? rt->ping_img : rt->target_img;
    VkImageView *views = is_ping ? rt->ping_view : rt->target_view;
    VkDeviceMemory *mems = is_ping ? rt->ping_mem : rt->target_mem;
    VkExtent2D *extents = is_ping ? rt->ping_extent : rt->target_extent;
    VkDescriptorSet *sets = is_ping ? rt->ping_desc_set : rt->desc_set;

    VkImageCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = vk->swapchain_format,
        .extent = { extent.width, extent.height, 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };

    if (vkCreateImage(vk->device, &ici, NULL, &imgs[slot]) != VK_SUCCESS) {
        post_region_destroy_img_slot(vk, rt, slot, is_ping, false);
        return false;
    }
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(vk->device, imgs[slot], &req);
    uint32_t mem_idx = 0;
    if (!flange_vk_find_memory_type(vk->physical_device, req.memoryTypeBits,
                                    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mem_idx)) {
        post_region_destroy_img_slot(vk, rt, slot, is_ping, false);
        return false;
    }
    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = mem_idx,
    };
    if (vkAllocateMemory(vk->device, &mai, NULL, &mems[slot]) != VK_SUCCESS ||
        vkBindImageMemory(vk->device, imgs[slot], mems[slot], 0) != VK_SUCCESS) {
        post_region_destroy_img_slot(vk, rt, slot, is_ping, false);
        return false;
    }
    VkImageViewCreateInfo ivci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = imgs[slot],
        .viewType = VK_IMAGE_VIEW_TYPE_2D,
        .format = vk->swapchain_format,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .levelCount = 1,
            .layerCount = 1,
        },
    };
    if (vkCreateImageView(vk->device, &ivci, NULL, &views[slot]) != VK_SUCCESS) {
        post_region_destroy_img_slot(vk, rt, slot, is_ping, false);
        return false;
    }
    VkDescriptorImageInfo dii = {
        .sampler = vk->post.sampler,
        .imageView = views[slot],
        .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
    };
    VkWriteDescriptorSet write = {
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = sets[slot],
        .dstBinding = 0,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &dii,
    };
    vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
    extents[slot] = extent;
    return true;
}

FlangeResult flange_vk_post_region_ensure_target(FlangeVk *vk, uint32_t frame_idx,
                                                 uint32_t region_idx, VkExtent2D extent,
                                                 bool need_ping) {
    if (!vk || frame_idx >= FLANGE_MAX_FRAMES_IN_FLIGHT ||
        region_idx >= FLANGE_VK_MAX_POST_REGIONS ||
        extent.width == 0 || extent.height == 0) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (!post_ensure_descriptors(vk)) {
        return FLANGE_ERR_VULKAN_INIT;
    }
    FlangeVkPostRegionTarget *rt = &vk->post.regions[region_idx];
    if (!rt->target_img[frame_idx] ||
        rt->target_extent[frame_idx].width != extent.width ||
        rt->target_extent[frame_idx].height != extent.height) {
        post_region_destroy_img_slot(vk, rt, frame_idx, false, true);
        if (!post_region_alloc_img_slot(vk, rt, frame_idx, extent, false)) {
            return FLANGE_ERR_VULKAN_INIT;
        }
    }
    if (need_ping && (!rt->ping_img[frame_idx] ||
                      rt->ping_extent[frame_idx].width != extent.width ||
                      rt->ping_extent[frame_idx].height != extent.height)) {
        post_region_destroy_img_slot(vk, rt, frame_idx, true, true);
        if (!post_region_alloc_img_slot(vk, rt, frame_idx, extent, true)) {
            return FLANGE_ERR_VULKAN_INIT;
        }
    }
    return FLANGE_OK;
}

FlangeResult flange_vk_post_effect_create_spv(FlangeVk *vk, const uint32_t *spv_code,
                                              size_t spv_bytes, FlangeHandle *out_handle) {
    if (!vk || !vk->device || !out_handle || !spv_code || spv_bytes == 0) {
        return FLANGE_ERR_INVALID_ARG;
    }
    *out_handle = (FlangeHandle){ 0, 0 };

    uint32_t slot = UINT32_MAX;
    for (uint32_t i = 0; i < FLANGE_VK_MAX_POST_EFFECTS; i++) {
        if (!vk->post.effects[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot == UINT32_MAX) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    VkPipeline pipe = VK_NULL_HANDLE;
    FlangeResult res = post_build_pipeline(vk, spv_code, spv_bytes, false, &pipe);
    if (res != FLANGE_OK) {
        return res;
    }
    VkPipeline blend_pipe = VK_NULL_HANDLE;
    res = post_build_pipeline(vk, spv_code, spv_bytes, true, &blend_pipe);
    if (res != FLANGE_OK) {
        vkDestroyPipeline(vk->device, pipe, NULL);
        return res;
    }

    FlangeVkPostEffect *eff = &vk->post.effects[slot];
    uint32_t next_gen = eff->generation + 1u;
    if (next_gen == 0u) next_gen = 1u;
    memset(eff, 0, sizeof(*eff));
    eff->pipelines[0] = pipe;
    eff->blend_pipelines[0] = blend_pipe;
    eff->pass_count = 1;
    eff->generation = next_gen;
    eff->alive = true;

    *out_handle = (FlangeHandle){ .index = slot, .generation = next_gen };
    return FLANGE_OK;
}

FlangeResult flange_vk_post_effect_add_pass_spv(FlangeVk *vk, FlangeHandle handle,
                                                const uint32_t *spv_code, size_t spv_bytes) {
    if (!vk || !vk->device || handle.index >= FLANGE_VK_MAX_POST_EFFECTS || handle.generation == 0u) {
        return FLANGE_ERR_INVALID_ARG;
    }
    FlangeVkPostEffect *eff = &vk->post.effects[handle.index];
    if (!eff->alive || eff->generation != handle.generation) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (eff->pass_count >= FLANGE_VK_MAX_POST_PASSES) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    VkPipeline pipe = VK_NULL_HANDLE;
    FlangeResult res = post_build_pipeline(vk, spv_code, spv_bytes, false, &pipe);
    if (res != FLANGE_OK) {
        return res;
    }
    VkPipeline blend_pipe = VK_NULL_HANDLE;
    res = post_build_pipeline(vk, spv_code, spv_bytes, true, &blend_pipe);
    if (res != FLANGE_OK) {
        vkDestroyPipeline(vk->device, pipe, NULL);
        return res;
    }
    uint32_t idx = eff->pass_count++;
    eff->pipelines[idx] = pipe;
    eff->blend_pipelines[idx] = blend_pipe;
    return FLANGE_OK;
}

FlangeResult flange_vk_post_effect_create_file(FlangeVk *vk, const char *spv_path,
                                               FlangeHandle *out_handle) {
    if (!vk || !spv_path || !out_handle) {
        return FLANGE_ERR_INVALID_ARG;
    }
    FILE *f = fopen(spv_path, "rb");
    if (!f) {
        fprintf(stderr, "flange: nao foi possivel abrir post shader: %s\n", spv_path);
        return FLANGE_ERR_INVALID_ARG;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return FLANGE_ERR_INVALID_ARG;
    }
    long sz = ftell(f);
    if (sz <= 0 || (sz % 4) != 0) {
        fclose(f);
        return FLANGE_ERR_INVALID_ARG;
    }
    rewind(f);

    uint32_t *code = malloc((size_t)sz);
    if (!code) {
        fclose(f);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    bool ok = (fread(code, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    if (!ok) {
        free(code);
        return FLANGE_ERR_INVALID_ARG;
    }
    FlangeResult res = flange_vk_post_effect_create_spv(vk, code, (size_t)sz, out_handle);
    free(code);
    return res;
}

void flange_vk_post_effect_destroy(FlangeVk *vk, FlangeHandle handle) {
    if (!vk || !vk->device || handle.index >= FLANGE_VK_MAX_POST_EFFECTS || handle.generation == 0u) {
        return;
    }
    FlangeVkPostEffect *eff = &vk->post.effects[handle.index];
    if (!eff->alive || eff->generation != handle.generation) {
        return;
    }
    uint32_t retire_frame = flange_vk_defer_retire_frame(vk);
    for (uint32_t i = 0; i < eff->pass_count; i++) {
        if (eff->pipelines[i]) {
            flange_vk_defer_push_pipeline(&vk->defer, retire_frame, eff->pipelines[i]);
            eff->pipelines[i] = VK_NULL_HANDLE;
        }
        if (eff->blend_pipelines[i]) {
            flange_vk_defer_push_pipeline(&vk->defer, retire_frame, eff->blend_pipelines[i]);
            eff->blend_pipelines[i] = VK_NULL_HANDLE;
        }
    }
    eff->pass_count = 0;
    eff->alive = false;
}

bool flange_vk_post_region_resolve_effect(const FlangeVk *vk, FlangeHandle handle,
                                          const VkPipeline **out_pipes,
                                          const VkPipeline **out_blend_pipes,
                                          uint32_t *out_pass_count) {
    if (!vk || !out_pipes || !out_blend_pipes || !out_pass_count) {
        return false;
    }
    *out_pipes = NULL;
    *out_blend_pipes = NULL;
    *out_pass_count = 0;

    if (handle.index == 0u && handle.generation == 0u) {
        if (!flange_vk_post_is_active(vk)) {
            return false;
        }
        *out_pipes = vk->post.pipelines;
        *out_blend_pipes = vk->post.blend_pipelines;
        *out_pass_count = vk->post.pass_count;
        return true;
    }

    if (handle.index >= FLANGE_VK_MAX_POST_EFFECTS) {
        return false;
    }
    const FlangeVkPostEffect *eff = &vk->post.effects[handle.index];
    if (!eff->alive || eff->generation != handle.generation || eff->pass_count == 0u) {
        return false;
    }
    *out_pipes = eff->pipelines;
    *out_blend_pipes = eff->blend_pipelines;
    *out_pass_count = eff->pass_count;
    return true;
}

void flange_vk_post_region_record_intermediate(FlangeVk *vk, VkCommandBuffer cmd,
                                               uint32_t frame_idx, uint32_t region_idx,
                                               const VkPipeline *pipes, uint32_t pass_count,
                                               float time_sec, VkExtent2D extent) {
    if (!vk || region_idx >= FLANGE_VK_MAX_POST_REGIONS || !pipes || pass_count <= 1 ||
        extent.width == 0 || extent.height == 0) {
        return;
    }
    FlangeVkPost *p = &vk->post;
    FlangeVkPostRegionTarget *rt = &p->regions[region_idx];
    if (!rt->ping_img[frame_idx]) {
        return;
    }

    VkViewport vp = {
        .x = 0.0f,
        .y = 0.0f,
        .width = (float)extent.width,
        .height = (float)extent.height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    VkRect2D scissor = {
        .offset = { 0, 0 },
        .extent = extent,
    };
    PostPushConstants pc = post_build_push_constants(vk, time_sec);
    pc.viewport_w = (float)extent.width;
    pc.viewport_h = (float)extent.height;

    for (uint32_t i = 0; i + 1 < pass_count; i++) {
        VkDescriptorSet src_set = (i % 2u == 0u) ? rt->desc_set[frame_idx] : rt->ping_desc_set[frame_idx];
        VkImage dst_img         = (i % 2u == 0u) ? rt->ping_img[frame_idx] : rt->target_img[frame_idx];
        VkImageView dst_view    = (i % 2u == 0u) ? rt->ping_view[frame_idx] : rt->target_view[frame_idx];

        post_transition(cmd, dst_img,
                        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

        VkRenderingAttachmentInfo att = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = dst_view,
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };
        VkRenderingInfo ri = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = { .extent = extent },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &att,
        };
        vkCmdBeginRendering(cmd, &ri);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes[i]);
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                p->pipeline_layout, 0, 1, &src_set, 0, NULL);
        vkCmdPushConstants(cmd, p->pipeline_layout,
                           VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);

        post_transition(cmd, dst_img,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_2_SHADER_READ_BIT);
    }
}

void flange_vk_post_region_draw(FlangeVk *vk, VkCommandBuffer cmd,
                                uint32_t frame_idx, uint32_t region_idx,
                                const VkPipeline *blend_pipes, uint32_t pass_count,
                                float time_sec, VkViewport vp, VkRect2D scissor,
                                VkExtent2D region_extent) {
    if (!vk || region_idx >= FLANGE_VK_MAX_POST_REGIONS || !blend_pipes || pass_count == 0) {
        return;
    }
    FlangeVkPost *p = &vk->post;
    FlangeVkPostRegionTarget *rt = &p->regions[region_idx];
    uint32_t last_idx = pass_count - 1u;
    VkPipeline last_pipe = blend_pipes[last_idx];
    VkDescriptorSet src_set = (last_idx % 2u == 0u) ? rt->desc_set[frame_idx]
                                                    : rt->ping_desc_set[frame_idx];
    if (!last_pipe || !src_set) {
        return;
    }

    PostPushConstants pc = post_build_push_constants(vk, time_sec);
    pc.viewport_w = (float)region_extent.width;
    pc.viewport_h = (float)region_extent.height;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, last_pipe);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            p->pipeline_layout, 0, 1, &src_set, 0, NULL);
    vkCmdPushConstants(cmd, p->pipeline_layout,
                       VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

void flange_vk_post_destroy(FlangeVk *vk) {
    if (!vk || !vk->device) {
        return;
    }
    FlangeVkPost *p = &vk->post;

    for (uint32_t e = 0; e < FLANGE_VK_MAX_POST_EFFECTS; e++) {
        FlangeVkPostEffect *eff = &p->effects[e];
        for (uint32_t i = 0; i < FLANGE_VK_MAX_POST_PASSES; i++) {
            if (eff->pipelines[i]) {
                vkDestroyPipeline(vk->device, eff->pipelines[i], NULL);
                eff->pipelines[i] = VK_NULL_HANDLE;
            }
            if (eff->blend_pipelines[i]) {
                vkDestroyPipeline(vk->device, eff->blend_pipelines[i], NULL);
                eff->blend_pipelines[i] = VK_NULL_HANDLE;
            }
        }
        eff->pass_count = 0;
        eff->alive = false;
    }
    for (uint32_t r = 0; r < FLANGE_VK_MAX_POST_REGIONS; r++) {
        post_region_destroy_imgs(vk, &p->regions[r], false, false);
        post_region_destroy_imgs(vk, &p->regions[r], true, false);
        for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
            p->regions[r].desc_set[i] = VK_NULL_HANDLE;
            p->regions[r].ping_desc_set[i] = VK_NULL_HANDLE;
        }
    }

    for (uint32_t i = 0; i < FLANGE_VK_MAX_POST_PASSES; i++) {
        if (p->pipelines[i]) {
            vkDestroyPipeline(vk->device, p->pipelines[i], NULL);
            p->pipelines[i] = VK_NULL_HANDLE;
        }
        if (p->blend_pipelines[i]) {
            vkDestroyPipeline(vk->device, p->blend_pipelines[i], NULL);
            p->blend_pipelines[i] = VK_NULL_HANDLE;
        }
    }
    p->pass_count = 0;
    if (p->pipeline_layout) {
        vkDestroyPipelineLayout(vk->device, p->pipeline_layout, NULL);
        p->pipeline_layout = VK_NULL_HANDLE;
    }
    if (p->desc_pool) {
        vkDestroyDescriptorPool(vk->device, p->desc_pool, NULL);
        p->desc_pool = VK_NULL_HANDLE;
    }
    if (p->desc_layout) {
        vkDestroyDescriptorSetLayout(vk->device, p->desc_layout, NULL);
        p->desc_layout = VK_NULL_HANDLE;
    }
    if (p->sampler) {
        vkDestroySampler(vk->device, p->sampler, NULL);
        p->sampler = VK_NULL_HANDLE;
    }
    post_destroy_ping(vk, false);
    post_destroy_target(vk, false);
    free(p->frag_spv);
    p->frag_spv = NULL;
    p->frag_spv_bytes = 0;
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        p->desc_set[i] = VK_NULL_HANDLE;
        p->ping_desc_set[i] = VK_NULL_HANDLE;
    }
    p->active = false;

    FlangeVkBlur *b = &p->blur;
    if (b->down_pipeline) {
        vkDestroyPipeline(vk->device, b->down_pipeline, NULL);
        b->down_pipeline = VK_NULL_HANDLE;
    }
    if (b->up_pipeline) {
        vkDestroyPipeline(vk->device, b->up_pipeline, NULL);
        b->up_pipeline = VK_NULL_HANDLE;
    }
    if (b->pipeline_layout) {
        vkDestroyPipelineLayout(vk->device, b->pipeline_layout, NULL);
        b->pipeline_layout = VK_NULL_HANDLE;
    }
    if (b->desc_pool) {
        vkDestroyDescriptorPool(vk->device, b->desc_pool, NULL);
        b->desc_pool = VK_NULL_HANDLE;
    }
    if (b->desc_layout) {
        vkDestroyDescriptorSetLayout(vk->device, b->desc_layout, NULL);
        b->desc_layout = VK_NULL_HANDLE;
    }
    if (b->sampler) {
        vkDestroySampler(vk->device, b->sampler, NULL);
        b->sampler = VK_NULL_HANDLE;
    }
    for (uint32_t i = 0; i < 2; i++) {
        if (b->views[i]) {
            vkDestroyImageView(vk->device, b->views[i], NULL);
            b->views[i] = VK_NULL_HANDLE;
        }
        if (b->imgs[i]) {
            vkDestroyImage(vk->device, b->imgs[i], NULL);
            b->imgs[i] = VK_NULL_HANDLE;
        }
        if (b->mems[i]) {
            vkFreeMemory(vk->device, b->mems[i], NULL);
            b->mems[i] = VK_NULL_HANDLE;
        }
    }
    memset(b, 0, sizeof(*b));
}

typedef struct BlurPushConstants {
    float halfpixel_x;
    float halfpixel_y;
    float offset;
    float _pad;
} BlurPushConstants;

FLANGE_STATIC_ASSERT(sizeof(BlurPushConstants) == 16, "BlurPushConstants must be 16 bytes");

bool flange_vk_post_blur_is_active(const FlangeVk *vk) {
    return vk && vk->post.blur.active &&
           vk->post.blur.down_pipeline != VK_NULL_HANDLE &&
           vk->post.blur.up_pipeline != VK_NULL_HANDLE;
}

static bool blur_ensure_pipelines(FlangeVk *vk) {
    FlangeVkBlur *b = &vk->post.blur;
    if (b->down_pipeline && b->up_pipeline) {
        return true;
    }

    if (!b->sampler) {
        VkSamplerCreateInfo sci = {
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR,
            .minFilter = VK_FILTER_LINEAR,
            .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        };
        if (vkCreateSampler(vk->device, &sci, NULL, &b->sampler) != VK_SUCCESS) {
            return false;
        }
    }
    if (!b->desc_layout) {
        VkDescriptorSetLayoutBinding bind = {
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
        };
        VkDescriptorSetLayoutCreateInfo dl_ci = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = 1,
            .pBindings = &bind,
        };
        if (vkCreateDescriptorSetLayout(vk->device, &dl_ci, NULL, &b->desc_layout) != VK_SUCCESS) {
            return false;
        }
    }
    if (!b->desc_pool) {
        VkDescriptorPoolSize pool_size = {
            .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 3u + FLANGE_MAX_FRAMES_IN_FLIGHT,
        };
        VkDescriptorPoolCreateInfo dp_ci = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 3u + FLANGE_MAX_FRAMES_IN_FLIGHT,
            .poolSizeCount = 1,
            .pPoolSizes = &pool_size,
        };
        if (vkCreateDescriptorPool(vk->device, &dp_ci, NULL, &b->desc_pool) != VK_SUCCESS) {
            return false;
        }
    }
    if (!b->sets[0]) {
        VkDescriptorSetLayout layouts[3] = { b->desc_layout, b->desc_layout, b->desc_layout };
        VkDescriptorSetAllocateInfo ds_ai = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = b->desc_pool,
            .descriptorSetCount = 3,
            .pSetLayouts = layouts,
        };
        if (vkAllocateDescriptorSets(vk->device, &ds_ai, b->sets) != VK_SUCCESS) {
            return false;
        }
        VkDescriptorSetLayout src_layouts[FLANGE_MAX_FRAMES_IN_FLIGHT];
        for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
            src_layouts[i] = b->desc_layout;
        }
        VkDescriptorSetAllocateInfo src_ai = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = b->desc_pool,
            .descriptorSetCount = FLANGE_MAX_FRAMES_IN_FLIGHT,
            .pSetLayouts = src_layouts,
        };
        if (vkAllocateDescriptorSets(vk->device, &src_ai, b->src_sets) != VK_SUCCESS) {
            return false;
        }
    }
    if (!b->pipeline_layout) {
        VkPushConstantRange push = {
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .offset = 0,
            .size = sizeof(BlurPushConstants),
        };
        VkPipelineLayoutCreateInfo pl_ci = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &b->desc_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &push,
        };
        if (vkCreatePipelineLayout(vk->device, &pl_ci, NULL, &b->pipeline_layout) != VK_SUCCESS) {
            return false;
        }
    }

    VkShaderModule vert_mod = VK_NULL_HANDLE;
    VkShaderModule down_mod = VK_NULL_HANDLE;
    VkShaderModule up_mod   = VK_NULL_HANDLE;
    if (!flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/fullscreen.vert.spv", &vert_mod) ||
        !flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/blur_down.frag.spv", &down_mod) ||
        !flange_vk_load_spv(vk->device, FLANGE_SPV_DIR "/blur_up.frag.spv", &up_mod)) {
        if (vert_mod) vkDestroyShaderModule(vk->device, vert_mod, NULL);
        if (down_mod) vkDestroyShaderModule(vk->device, down_mod, NULL);
        if (up_mod)   vkDestroyShaderModule(vk->device, up_mod, NULL);
        return false;
    }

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
        .blendEnable = VK_FALSE,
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

    VkPipelineShaderStageCreateInfo down_stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert_mod, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = down_mod, .pName = "main" },
    };
    VkPipelineShaderStageCreateInfo up_stages[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert_mod, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
          .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = up_mod, .pName = "main" },
    };

    VkGraphicsPipelineCreateInfo gp_ci = {
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .pNext = &rendering_ci,
        .stageCount = 2,
        .pStages = down_stages,
        .pVertexInputState = &vertex_input,
        .pInputAssemblyState = &input_asm,
        .pViewportState = &viewport_state,
        .pRasterizationState = &raster,
        .pMultisampleState = &msaa,
        .pColorBlendState = &blend,
        .pDynamicState = &dyn,
        .layout = b->pipeline_layout,
        .renderPass = VK_NULL_HANDLE,
    };

    VkResult r0 = vkCreateGraphicsPipelines(vk->device, vk->pipeline_cache, 1, &gp_ci, NULL, &b->down_pipeline);
    gp_ci.pStages = up_stages;
    VkResult r1 = vkCreateGraphicsPipelines(vk->device, vk->pipeline_cache, 1, &gp_ci, NULL, &b->up_pipeline);

    vkDestroyShaderModule(vk->device, up_mod, NULL);
    vkDestroyShaderModule(vk->device, down_mod, NULL);
    vkDestroyShaderModule(vk->device, vert_mod, NULL);

    return (r0 == VK_SUCCESS && r1 == VK_SUCCESS);
}

static bool blur_ensure_targets(FlangeVk *vk, VkImageView src_view, VkExtent2D src_extent) {
    FlangeVkBlur *b = &vk->post.blur;
    if (src_extent.width == 0 || src_extent.height == 0) {
        return false;
    }
    if (b->imgs[0] && b->imgs[1] &&
        b->base_extent.width == src_extent.width &&
        b->base_extent.height == src_extent.height) {
        return true;
    }

    if (!vk->device_lost) {
        vkDeviceWaitIdle(vk->device);
    }

    for (uint32_t i = 0; i < 2; i++) {
        if (b->imgs[i] || b->views[i] || b->mems[i]) {
            flange_vk_defer_push_image(&vk->defer, flange_vk_defer_retire_frame(vk),
                                       b->imgs[i], b->views[i], b->mems[i]);
            b->imgs[i] = VK_NULL_HANDLE;
            b->views[i] = VK_NULL_HANDLE;
            b->mems[i] = VK_NULL_HANDLE;
        }
    }

    VkExtent2D exts[2] = {
        { (src_extent.width + 1u) / 2u, (src_extent.height + 1u) / 2u },
        { (src_extent.width + 3u) / 4u, (src_extent.height + 3u) / 4u },
    };
    for (uint32_t i = 0; i < 2; i++) {
        if (exts[i].width == 0)  exts[i].width = 1;
        if (exts[i].height == 0) exts[i].height = 1;

        VkImageCreateInfo ici = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = vk->swapchain_format,
            .extent = { exts[i].width, exts[i].height, 1 },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                   | VK_IMAGE_USAGE_SAMPLED_BIT
                   | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };
        if (vkCreateImage(vk->device, &ici, NULL, &b->imgs[i]) != VK_SUCCESS) {
            return false;
        }
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(vk->device, b->imgs[i], &req);
        uint32_t mem_idx = 0;
        if (!flange_vk_find_memory_type(vk->physical_device, req.memoryTypeBits,
                                        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mem_idx)) {
            return false;
        }
        VkMemoryAllocateInfo mai = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = req.size,
            .memoryTypeIndex = mem_idx,
        };
        if (vkAllocateMemory(vk->device, &mai, NULL, &b->mems[i]) != VK_SUCCESS ||
            vkBindImageMemory(vk->device, b->imgs[i], b->mems[i], 0) != VK_SUCCESS) {
            return false;
        }
        VkImageViewCreateInfo ivci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = b->imgs[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = vk->swapchain_format,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        if (vkCreateImageView(vk->device, &ivci, NULL, &b->views[i]) != VK_SUCCESS) {
            return false;
        }
        b->extents[i] = exts[i];
    }

    VkImageView src_views[3] = { src_view, b->views[0], b->views[1] };
    for (uint32_t i = 0; i < 3; i++) {
        VkDescriptorImageInfo dii = {
            .sampler = b->sampler,
            .imageView = src_views[i],
            .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        };
        VkWriteDescriptorSet write = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = b->sets[i],
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &dii,
        };
        vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
    }
    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        VkImageView sv = vk->post.target_view[i] ? vk->post.target_view[i] : src_view;
        VkDescriptorImageInfo dii = {
            .sampler = b->sampler,
            .imageView = sv,
            .imageLayout = VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
        };
        VkWriteDescriptorSet write = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = b->src_sets[i],
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &dii,
        };
        vkUpdateDescriptorSets(vk->device, 1, &write, 0, NULL);
    }

    b->base_extent = src_extent;
    return true;
}

static void blur_transition(VkCommandBuffer cmd, VkImage img,
                            VkImageLayout old_layout, VkImageLayout new_layout,
                            VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                            VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 barrier = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = src_stage,
        .srcAccessMask = src_access,
        .dstStageMask = dst_stage,
        .dstAccessMask = dst_access,
        .oldLayout = old_layout,
        .newLayout = new_layout,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .levelCount = 1,
            .layerCount = 1,
        },
    };
    VkDependencyInfo dep = {
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &barrier,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
}

static void blur_pass(FlangeVk *vk, VkCommandBuffer cmd, VkPipeline pipe,
                      VkDescriptorSet set, VkImageView dst_view, VkExtent2D dst_ext,
                      VkExtent2D sample_ext, float offset) {
    VkRenderingAttachmentInfo att = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = dst_view,
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
    };
    VkRenderingInfo ri = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = { .extent = dst_ext },
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &att,
    };
    VkViewport vp = {
        .x = 0.0f, .y = 0.0f,
        .width = (float)dst_ext.width, .height = (float)dst_ext.height,
        .minDepth = 0.0f, .maxDepth = 1.0f,
    };
    VkRect2D scissor = { .offset = { 0, 0 }, .extent = dst_ext };
    BlurPushConstants pc = {
        .halfpixel_x = 0.5f / (float)sample_ext.width,
        .halfpixel_y = 0.5f / (float)sample_ext.height,
        .offset = offset,
        ._pad = 0.0f,
    };

    vkCmdBeginRendering(cmd, &ri);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            vk->post.blur.pipeline_layout, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cmd, vk->post.blur.pipeline_layout,
                       VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
}

FlangeResult flange_vk_post_set_blur(FlangeVk *vk, bool enabled, float offset) {
    if (!vk || !vk->device) {
        return FLANGE_ERR_INVALID_ARG;
    }
    FlangeVkBlur *b = &vk->post.blur;
    if (!enabled) {
        b->active = false;
        return FLANGE_OK;
    }
    if (!blur_ensure_pipelines(vk)) {
        return FLANGE_ERR_VULKAN_INIT;
    }
    b->offset = (offset > 0.0f) ? offset : 1.5f;
    b->active = true;
    return FLANGE_OK;
}

void flange_vk_post_record_blur(FlangeVk *vk, VkCommandBuffer cmd,
                                uint32_t frame_idx,
                                VkImage src_img, VkImageView src_view,
                                VkExtent2D src_extent) {
    if (!flange_vk_post_blur_is_active(vk) || !src_img || !src_view) {
        return;
    }
    FlangeVkBlur *b = &vk->post.blur;
    if (!blur_ensure_targets(vk, src_view, src_extent)) {
        return;
    }

    uint32_t fi = frame_idx % FLANGE_MAX_FRAMES_IN_FLIGHT;
    blur_transition(cmd, b->imgs[0],
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, 0,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    blur_pass(vk, cmd, b->down_pipeline, b->src_sets[fi], b->views[0],
              b->extents[0], b->extents[0], b->offset);
    blur_transition(cmd, b->imgs[0],
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT);

    blur_transition(cmd, b->imgs[1],
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_NONE, 0,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    blur_pass(vk, cmd, b->down_pipeline, b->sets[1], b->views[1],
              b->extents[1], b->extents[1], b->offset);
    blur_transition(cmd, b->imgs[1],
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT);

    /* Upsample: 1/4 -> 1/2 (resultado borrado fica em b->imgs[0] / b->views[0] READ_ONLY) */
    blur_transition(cmd, b->imgs[0],
                    VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    blur_pass(vk, cmd, b->up_pipeline, b->sets[2], b->views[0],
              b->extents[0], b->extents[1], b->offset);
    blur_transition(cmd, b->imgs[0],
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT);
}
