#include "vk_internal.h"
#include <SDL3/SDL_vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t clamp_u32(uint32_t v, uint32_t lo, uint32_t hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static VkCompositeAlphaFlagBitsKHR pick_composite_alpha(VkCompositeAlphaFlagsKHR supported,
                                                        bool transparent) {
    if (transparent) {
        if (supported & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR)
            return VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
        if (supported & VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR)
            return VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR;
    }
    return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
}

static VkPresentModeKHR pick_present_mode(VkPhysicalDevice phys, VkSurfaceKHR surface) {
    uint32_t count = 0;
    if (vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &count, NULL) != VK_SUCCESS ||
        count == 0) {
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    VkPresentModeKHR *modes = malloc((size_t)count * sizeof(*modes));
    if (!modes) {
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    VkPresentModeKHR chosen = VK_PRESENT_MODE_FIFO_KHR;
    if (vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &count, modes) == VK_SUCCESS) {
        for (uint32_t i = 0; i < count; i++) {
            if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) {
                chosen = VK_PRESENT_MODE_MAILBOX_KHR;
                break;
            }
        }
    }
    free(modes);
    return chosen;
}

static void transition_image(VkCommandBuffer cmd, VkImage img,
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

static void destroy_swapchain_bundle(VkDevice device, VkSwapchainKHR sc,
                                     uint32_t count, VkImageView *views,
                                     VkSemaphore *sems, VkFence *fences) {
    if (fences) {
        for (uint32_t i = 0; i < count; i++) {
            if (fences[i]) {
                vkDestroyFence(device, fences[i], NULL);
                fences[i] = VK_NULL_HANDLE;
            }
        }
        free(fences);
    }
    if (sems) {
        for (uint32_t i = 0; i < count; i++) {
            if (sems[i]) {
                vkDestroySemaphore(device, sems[i], NULL);
                sems[i] = VK_NULL_HANDLE;
            }
        }
        free(sems);
    }
    if (views) {
        for (uint32_t i = 0; i < count; i++) {
            if (views[i]) {
                vkDestroyImageView(device, views[i], NULL);
                views[i] = VK_NULL_HANDLE;
            }
        }
        free(views);
    }
    if (sc != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device, sc, NULL);
    }
}

static bool retire_swapchain(VkDevice device,
                             FlangeVkRetiredSwapchain **retired,
                             uint32_t *retired_count,
                             uint32_t *retired_cap,
                             VkSwapchainKHR sc,
                             uint32_t image_count,
                             VkImageView *image_views,
                             VkSemaphore *render_finished,
                             VkFence *present_fences,
                             uint32_t *presents_since_recreate) {
    *presents_since_recreate = 0;
    if (sc == VK_NULL_HANDLE) {
        destroy_swapchain_bundle(device, VK_NULL_HANDLE, image_count,
                                 image_views, render_finished, present_fences);
        return true;
    }

    if (*retired_count >= *retired_cap) {
        uint32_t new_cap = (*retired_cap == 0) ? 4u : (*retired_cap * 2u);
        FlangeVkRetiredSwapchain *next = realloc(*retired, (size_t)new_cap * sizeof(*next));
        if (!next) {
            /* Fallback extremo de OOM: nao ha como guardar a entrada aposentada */
            destroy_swapchain_bundle(device, sc, image_count,
                                     image_views, render_finished, present_fences);
            return false;
        }
        *retired = next;
        *retired_cap = new_cap;
    }

    FlangeVkRetiredSwapchain *r = &(*retired)[(*retired_count)++];
    r->swapchain = sc;
    r->image_count = image_count;
    r->image_views = image_views;
    r->render_finished = render_finished;
    r->present_fences = present_fences;
    r->frames_remaining = FLANGE_MAX_FRAMES_IN_FLIGHT + 1u;
    return true;
}

static void collect_retired_swapchains(VkDevice device,
                                       bool device_lost,
                                       bool has_maint1,
                                       FlangeVkRetiredSwapchain *retired,
                                       uint32_t *retired_count,
                                       uint32_t presents_since_recreate,
                                       uint32_t current_image_count,
                                       bool force_wait) {
    if (!device || !retired || !retired_count || *retired_count == 0) {
        return;
    }

    uint32_t write = 0;
    for (uint32_t i = 0; i < *retired_count; i++) {
        FlangeVkRetiredSwapchain *r = &retired[i];
        bool ready = false;

        if (force_wait) {
            if (!device_lost && has_maint1 && r->present_fences && r->image_count > 0) {
                (void)vkWaitForFences(device, r->image_count, r->present_fences,
                                      VK_TRUE, UINT64_MAX);
            }
            ready = true;
        } else {
            if (r->frames_remaining > 0) {
                r->frames_remaining--;
            }
            if (r->frames_remaining == 0) {
                if (has_maint1 && r->present_fences) {
                    ready = true;
                    for (uint32_t j = 0; j < r->image_count; j++) {
                        if (r->present_fences[j] &&
                            vkGetFenceStatus(device, r->present_fences[j]) != VK_SUCCESS) {
                            ready = false;
                            break;
                        }
                    }
                } else {
                    ready = (presents_since_recreate > current_image_count);
                }
            }
        }

        if (ready) {
            destroy_swapchain_bundle(device, r->swapchain, r->image_count,
                                     r->image_views, r->render_finished, r->present_fences);
        } else {
            retired[write++] = *r;
        }
    }
    *retired_count = write;
}

static void swapchain_cleanup_views_and_sems(FlangeVk *vk) {
    destroy_swapchain_bundle(vk->device, VK_NULL_HANDLE, vk->image_count,
                             vk->image_views, vk->render_finished, vk->present_fences);
    vk->present_fences = NULL;
    vk->render_finished = NULL;
    vk->image_views = NULL;
    free(vk->images);
    vk->images = NULL;
    vk->image_count = 0;
    vk->has_presented_image = false;
}

FlangeResult flange_vk_frame_resources_create(FlangeVk *vk) {
    VkCommandPoolCreateInfo pool_ci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = 0,
        .queueFamilyIndex = vk->graphics_family,
    };
    VkSemaphoreCreateInfo sem_ci = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    };
    VkFenceCreateInfo fence_ci = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };

    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (vkCreateCommandPool(vk->device, &pool_ci, NULL, &vk->cmd_pools[i]) != VK_SUCCESS) {
            return FLANGE_ERR_VULKAN_INIT;
        }
        VkCommandBufferAllocateInfo alloc_ci = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = vk->cmd_pools[i],
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        if (vkAllocateCommandBuffers(vk->device, &alloc_ci, &vk->cmds[i]) != VK_SUCCESS) {
            return FLANGE_ERR_VULKAN_INIT;
        }
        if (vkCreateSemaphore(vk->device, &sem_ci, NULL, &vk->img_available[i]) != VK_SUCCESS) {
            return FLANGE_ERR_VULKAN_INIT;
        }
        if (vkCreateFence(vk->device, &fence_ci, NULL, &vk->in_flight[i]) != VK_SUCCESS) {
            return FLANGE_ERR_VULKAN_INIT;
        }
    }

    vk->current_frame = 0;
    return FLANGE_OK;
}

void flange_vk_frame_resources_destroy(FlangeVk *vk) {
    if (!vk->device) return;

    for (uint32_t i = 0; i < FLANGE_MAX_FRAMES_IN_FLIGHT; i++) {
        if (vk->in_flight[i]) {
            vkDestroyFence(vk->device, vk->in_flight[i], NULL);
            vk->in_flight[i] = VK_NULL_HANDLE;
        }
        if (vk->img_available[i]) {
            vkDestroySemaphore(vk->device, vk->img_available[i], NULL);
            vk->img_available[i] = VK_NULL_HANDLE;
        }
        if (vk->cmd_pools[i]) {
            vkDestroyCommandPool(vk->device, vk->cmd_pools[i], NULL);
            vk->cmd_pools[i] = VK_NULL_HANDLE;
        }
        vk->cmds[i] = VK_NULL_HANDLE;
    }
    vk->current_frame = 0;
}

FlangeResult flange_vk_swapchain_create(FlangeVk *vk) {
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk->physical_device, vk->surface, &caps) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(vk->window, &pw, &ph);
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        uint32_t w = (uint32_t)(pw > 0 ? pw : 1);
        uint32_t h = (uint32_t)(ph > 0 ? ph : 1);
        extent.width  = clamp_u32(w, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = clamp_u32(h, caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    if (extent.width == 0 || extent.height == 0) {
        return FLANGE_OK;
    }

    uint32_t fmt_count = 0;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical_device, vk->surface, &fmt_count, NULL) != VK_SUCCESS ||
        fmt_count == 0) {
        return FLANGE_ERR_VULKAN_INIT;
    }
    VkSurfaceFormatKHR *fmts = malloc(fmt_count * sizeof(*fmts));
    if (!fmts) return FLANGE_ERR_OUT_OF_MEMORY;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical_device, vk->surface, &fmt_count, fmts) != VK_SUCCESS) {
        free(fmts);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkSurfaceFormatKHR chosen = fmts[0];
    for (uint32_t i = 0; i < fmt_count; i++) {
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_SRGB &&
            fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = fmts[i];
            break;
        }
    }
    free(fmts);

    uint32_t img_count = (caps.minImageCount >= 3u) ? caps.minImageCount : (caps.minImageCount + 1u);
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) {
        img_count = caps.maxImageCount;
    }

    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    vk->swapchain_supports_transfer_src =
        (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    if (vk->swapchain_supports_transfer_src) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if ((caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0) {
        usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    VkSwapchainKHR old_sc = vk->swapchain;
    VkSwapchainCreateInfoKHR sc_ci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = vk->surface,
        .minImageCount = img_count,
        .imageFormat = chosen.format,
        .imageColorSpace = chosen.colorSpace,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = usage,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = pick_composite_alpha(caps.supportedCompositeAlpha, vk->transparent),
        .presentMode = pick_present_mode(vk->physical_device, vk->surface),
        .clipped = VK_TRUE,
        .oldSwapchain = old_sc,
    };

    VkSwapchainKHR new_sc = VK_NULL_HANDLE;
    if (vkCreateSwapchainKHR(vk->device, &sc_ci, NULL, &new_sc) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* Aposenta o swapchain antigo sem bloquear a GPU (oldSwapchain + retirada diferida) */
    if (old_sc != VK_NULL_HANDLE) {
        (void)retire_swapchain(vk->device, &vk->retired, &vk->retired_count, &vk->retired_cap,
                               old_sc, vk->image_count, vk->image_views,
                               vk->render_finished, vk->present_fences,
                               &vk->presents_since_recreate);
        vk->image_views = NULL;
        vk->render_finished = NULL;
        vk->present_fences = NULL;
        free(vk->images);
        vk->images = NULL;
        vk->image_count = 0;
        vk->has_presented_image = false;
    } else {
        swapchain_cleanup_views_and_sems(vk);
        vk->presents_since_recreate = 0;
    }

    vk->swapchain = new_sc;
    vk->swapchain_format = chosen.format;
    vk->is_srgb_swapchain = flange_vk_is_format_srgb(chosen.format);
    vk->swapchain_extent = extent;

    if (vkGetSwapchainImagesKHR(vk->device, vk->swapchain, &vk->image_count, NULL) != VK_SUCCESS ||
        vk->image_count == 0) {
        vk->image_count = 0;
        return FLANGE_ERR_VULKAN_INIT;
    }

    vk->images = calloc(vk->image_count, sizeof(VkImage));
    vk->image_views = calloc(vk->image_count, sizeof(VkImageView));
    vk->render_finished = calloc(vk->image_count, sizeof(VkSemaphore));
    if (vk->has_swapchain_maintenance1) {
        vk->present_fences = calloc(vk->image_count, sizeof(VkFence));
    }
    if (!vk->images || !vk->image_views || !vk->render_finished ||
        (vk->has_swapchain_maintenance1 && !vk->present_fences)) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    if (vkGetSwapchainImagesKHR(vk->device, vk->swapchain, &vk->image_count, vk->images) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkSemaphoreCreateInfo sem_ci = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    };
    VkFenceCreateInfo fence_ci = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    for (uint32_t i = 0; i < vk->image_count; i++) {
        VkImageViewCreateInfo iv_ci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = vk->images[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = vk->swapchain_format,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        if (vkCreateImageView(vk->device, &iv_ci, NULL, &vk->image_views[i]) != VK_SUCCESS) {
            return FLANGE_ERR_VULKAN_INIT;
        }
        if (vkCreateSemaphore(vk->device, &sem_ci, NULL, &vk->render_finished[i]) != VK_SUCCESS) {
            return FLANGE_ERR_VULKAN_INIT;
        }
        if (vk->present_fences &&
            vkCreateFence(vk->device, &fence_ci, NULL, &vk->present_fences[i]) != VK_SUCCESS) {
            return FLANGE_ERR_VULKAN_INIT;
        }
    }

    return FLANGE_OK;
}

void flange_vk_swapchain_destroy(FlangeVk *vk) {
    if (!vk->device) return;
    if (!vk->device_lost && vk->has_swapchain_maintenance1 && vk->present_fences && vk->image_count > 0) {
        (void)vkWaitForFences(vk->device, vk->image_count, vk->present_fences,
                              VK_TRUE, UINT64_MAX);
    }
    collect_retired_swapchains(vk->device, vk->device_lost, vk->has_swapchain_maintenance1,
                               vk->retired, &vk->retired_count,
                               vk->presents_since_recreate, vk->image_count, true);
    free(vk->retired);
    vk->retired = NULL;
    vk->retired_cap = 0;
    vk->retired_count = 0;

    if (!vk->device_lost && !vk->has_swapchain_maintenance1) {
        vkDeviceWaitIdle(vk->device);
    }

    swapchain_cleanup_views_and_sems(vk);

    if (vk->swapchain) {
        vkDestroySwapchainKHR(vk->device, vk->swapchain, NULL);
        vk->swapchain = VK_NULL_HANDLE;
    }
    vk->swapchain_extent.width = 0;
    vk->swapchain_extent.height = 0;
    vk->presents_since_recreate = 0;
}

static FlangeResult recreate_swapchain(FlangeVk *vk) {
    if (vk->device_lost) {
        return FLANGE_ERR_VULKAN_INIT;
    }
    FlangeResult res = flange_vk_swapchain_create(vk);
    if (res == FLANGE_OK && flange_vk_post_is_active(vk)) {
        res = flange_vk_post_ensure_target(vk);
    }
    return res;
}

static void record_ts(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx, uint32_t slot,
                      VkPipelineStageFlagBits2 stage) {
    if (!vk->ts_supported || !vk->ts_pool) {
        return;
    }
    uint32_t q = frame_idx * FLANGE_VK_TS_PER_FRAME + slot;
    vkCmdWriteTimestamp2(cmd, stage, vk->ts_pool, q);
}

static void draw_scene_commands(FlangeVk *vk, VkCommandBuffer cmd, uint32_t f,
                                const FlangeFrameDesc *frame,
                                const FlangeVkDrawCmd *cmds, uint32_t cmd_count) {
    (void)flange_vk_upload_clips(vk, f, frame);
    uint32_t uploaded_quads = flange_vk_quad_upload(vk, f, frame);
    uint32_t uploaded_glyphs = flange_vk_text_upload(vk, f, frame);

    if (cmds && cmd_count > 0) {
        for (uint32_t i = 0; i < cmd_count; i++) {
            const FlangeVkDrawCmd *dc = &cmds[i];
            switch (dc->kind) {
                case FLANGE_VK_CMD_QUADS:
                    flange_vk_quad_draw_range(vk, cmd, f, dc->first, dc->count);
                    break;
                case FLANGE_VK_CMD_GLYPHS:
                    flange_vk_text_draw_range(vk, cmd, f, dc->first, dc->count, dc->clip_id);
                    break;
                case FLANGE_VK_CMD_IMAGES:
                    flange_vk_image_draw(vk, cmd, f, dc->image_handle, dc->bounds,
                                         dc->uv, dc->corner_radii, dc->tint, dc->clip_id);
                    break;
                case FLANGE_VK_CMD_POST_REGION_BEGIN:
                case FLANGE_VK_CMD_POST_REGION_END:
                    break;
            }
        }
    } else {
        record_ts(vk, cmd, f, 2, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT);
        if (uploaded_quads > 0) {
            flange_vk_quad_draw_range(vk, cmd, f, 0, uploaded_quads);
        }
        record_ts(vk, cmd, f, 3, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);

        record_ts(vk, cmd, f, 4, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT);
        if (uploaded_glyphs > 0) {
            flange_vk_text_draw_range(vk, cmd, f, 0, uploaded_glyphs, 0);
        }
        record_ts(vk, cmd, f, 5, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
    }
}

FlangeResult flange_vk_draw_frame_ordered(FlangeVk *vk, const FlangeFrameDesc *frame,
                                          const FlangeVkDrawCmd *cmds, uint32_t cmd_count,
                                          FlangeGlyphAtlas *atlas,
                                          FlangeGlyphAtlas *color_atlas,
                                          float time_sec) {
    if (vk->device_lost) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    if (!vk->swapchain || vk->swapchain_dirty) {
        FlangeResult res = recreate_swapchain(vk);
        if (res != FLANGE_OK || !vk->swapchain) {
            return res;
        }
        vk->swapchain_dirty = false;
    } else if (vk->window) {
        /* Wayland nao garante OUT_OF_DATE/SUBOPTIMAL no resize/maximize */
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(vk->window, &pw, &ph);
        if (pw > 0 && ph > 0 &&
            ((uint32_t)pw != vk->swapchain_extent.width ||
             (uint32_t)ph != vk->swapchain_extent.height)) {
            FlangeResult res = recreate_swapchain(vk);
            if (res != FLANGE_OK || !vk->swapchain) {
                return res;
            }
            vk->swapchain_dirty = false;
        }
    }

    uint32_t f = vk->current_frame;

    VkResult wait_res = vkWaitForFences(vk->device, 1, &vk->in_flight[f], VK_TRUE, UINT64_MAX);
    if (wait_res == VK_ERROR_DEVICE_LOST) {
        vk->device_lost = true;
        fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em vkWaitForFences\n");
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* Seguro destruir recursos adiados, swapchains aposentadas e ler timestamps deste frame-in-flight */
    flange_vk_defer_flush_frame(&vk->defer, vk->device, f);
    collect_retired_swapchains(vk->device, vk->device_lost, vk->has_swapchain_maintenance1,
                               vk->retired, &vk->retired_count,
                               vk->presents_since_recreate, vk->image_count, false);
    flange_vk_read_timestamps_for_frame(vk, f);

    uint32_t img_idx = 0;
    VkResult acq = vkAcquireNextImageKHR(vk->device, vk->swapchain, UINT64_MAX,
                                         vk->img_available[f], VK_NULL_HANDLE, &img_idx);
    if (acq == VK_ERROR_DEVICE_LOST) {
        vk->device_lost = true;
        fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em vkAcquireNextImageKHR\n");
        return FLANGE_ERR_VULKAN_INIT;
    }
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        /* NÃO reseta in_flight[f] aqui: evita deadlock na próxima chamada! */
        return recreate_swapchain(vk);
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* Só reseta fence e command pool quando temos certeza de que vamos submeter */
    vkResetFences(vk->device, 1, &vk->in_flight[f]);
    vkResetCommandPool(vk->device, vk->cmd_pools[f], 0);

    VkCommandBuffer cmd = vk->cmds[f];
    VkCommandBufferBeginInfo begin_ci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    if (vkBeginCommandBuffer(cmd, &begin_ci) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    if (vk->ts_supported && vk->ts_pool) {
        vkCmdResetQueryPool(cmd, vk->ts_pool, f * FLANGE_VK_TS_PER_FRAME, FLANGE_VK_TS_PER_FRAME);
        record_ts(vk, cmd, f, 0, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT);
    }

    /* 0. Upload do atlas de glifos + color emoji (OBRIGATORIAMENTE fora de vkCmdBeginRendering) */
    flange_vk_text_upload_if_dirty(vk, cmd, f, atlas, color_atlas);

    bool use_post = flange_vk_post_is_active(vk);
    bool use_blur = flange_vk_post_blur_is_active(vk);

    bool has_post_region = false;
    if (cmds && cmd_count > 0) {
        for (uint32_t i = 0; i < cmd_count; i++) {
            if (cmds[i].kind == FLANGE_VK_CMD_POST_REGION_BEGIN) {
                has_post_region = true;
                break;
            }
        }
    }

    if (has_post_region) {
        (void)flange_vk_upload_clips(vk, f, frame);
        (void)flange_vk_quad_upload(vk, f, frame);
        (void)flange_vk_text_upload(vk, f, frame);

        transition_image(cmd, vk->images[img_idx],
                         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                         VK_PIPELINE_STAGE_2_NONE, 0,
                         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

        VkRenderingAttachmentInfo color_att = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = vk->image_views[img_idx],
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = { .color = { .float32 = {
                vk->transparent ? 0.0f : 0.08f,
                vk->transparent ? 0.0f : 0.12f,
                vk->transparent ? 0.0f : 0.18f,
                vk->transparent ? 0.0f : 1.0f
            } } },
        };
        VkRenderingInfo render_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = { .extent = vk->swapchain_extent },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &color_att,
        };
        vkCmdBeginRendering(cmd, &render_info);

        float logical_w = 0.0f, logical_h = 0.0f;
        flange_vk_logical_viewport(vk, &logical_w, &logical_h);
        float scale_x = (logical_w > 0.0f) ? ((float)vk->swapchain_extent.width / logical_w) : 1.0f;
        float scale_y = (logical_h > 0.0f) ? ((float)vk->swapchain_extent.height / logical_h) : 1.0f;
        uint32_t region_idx = 0;
        bool post_ts_written = false;

        for (uint32_t i = 0; i < cmd_count; i++) {
            const FlangeVkDrawCmd *dc = &cmds[i];
            if (dc->kind == FLANGE_VK_CMD_QUADS) {
                flange_vk_quad_draw_range(vk, cmd, f, dc->first, dc->count);
            } else if (dc->kind == FLANGE_VK_CMD_GLYPHS) {
                flange_vk_text_draw_range(vk, cmd, f, dc->first, dc->count, dc->clip_id);
            } else if (dc->kind == FLANGE_VK_CMD_IMAGES) {
                flange_vk_image_draw(vk, cmd, f, dc->image_handle, dc->bounds,
                                     dc->uv, dc->corner_radii, dc->tint, dc->clip_id);
            } else if (dc->kind == FLANGE_VK_CMD_POST_REGION_BEGIN) {
                uint32_t end_i = cmd_count;
                for (uint32_t j = i + 1; j < cmd_count; j++) {
                    if (cmds[j].kind == FLANGE_VK_CMD_POST_REGION_END) {
                        end_i = j;
                        break;
                    }
                }

                const VkPipeline *eff_pipes = NULL;
                const VkPipeline *eff_blend_pipes = NULL;
                uint32_t eff_passes = 0;
                bool has_eff = flange_vk_post_region_resolve_effect(
                    vk, dc->image_handle, &eff_pipes, &eff_blend_pipes, &eff_passes);

                if (!has_eff || region_idx >= FLANGE_VK_MAX_POST_REGIONS) {
                    for (uint32_t j = i + 1; j < end_i; j++) {
                        const FlangeVkDrawCmd *ic = &cmds[j];
                        if (ic->kind == FLANGE_VK_CMD_QUADS) {
                            flange_vk_quad_draw_range(vk, cmd, f, ic->first, ic->count);
                        } else if (ic->kind == FLANGE_VK_CMD_GLYPHS) {
                            flange_vk_text_draw_range(vk, cmd, f, ic->first, ic->count, ic->clip_id);
                        } else if (ic->kind == FLANGE_VK_CMD_IMAGES) {
                            flange_vk_image_draw(vk, cmd, f, ic->image_handle, ic->bounds,
                                                 ic->uv, ic->corner_radii, ic->tint, ic->clip_id);
                        }
                    }
                    i = end_i;
                    continue;
                }

                float rx = dc->bounds.x;
                float ry = dc->bounds.y;
                float rw = dc->bounds.w;
                float rh = dc->bounds.h;
                int32_t px0 = (int32_t)(rx * scale_x);
                int32_t py0 = (int32_t)(ry * scale_y);
                int32_t px1 = (int32_t)((rx + rw) * scale_x + 0.5f);
                int32_t py1 = (int32_t)((ry + rh) * scale_y + 0.5f);
                if (px0 < 0) px0 = 0;
                if (py0 < 0) py0 = 0;
                if (px1 > (int32_t)vk->swapchain_extent.width) px1 = (int32_t)vk->swapchain_extent.width;
                if (py1 > (int32_t)vk->swapchain_extent.height) py1 = (int32_t)vk->swapchain_extent.height;
                if (px1 <= px0 || py1 <= py0) {
                    i = end_i;
                    continue;
                }
                VkExtent2D reg_ext = { (uint32_t)(px1 - px0), (uint32_t)(py1 - py0) };
                uint32_t cur_region = region_idx++;

                if (flange_vk_post_region_ensure_target(vk, f, cur_region, reg_ext, eff_passes > 1) != FLANGE_OK ||
                    vk->post.regions[cur_region].target_img[f] == VK_NULL_HANDLE) {
                    i = end_i;
                    continue;
                }
                FlangeVkPostRegionTarget *rt = &vk->post.regions[cur_region];

                /* Encerra pass principal antes de renderizar a regiao offscreen */
                vkCmdEndRendering(cmd);

                transition_image(cmd, rt->target_img[f],
                                 VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_NONE, 0,
                                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

                VkRenderingAttachmentInfo off_att = {
                    .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                    .imageView = rt->target_view[f],
                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                    .clearValue = { .color = { .float32 = { 0.0f, 0.0f, 0.0f, 0.0f } } },
                };
                VkRenderingInfo off_info = {
                    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                    .renderArea = { .offset = { 0, 0 }, .extent = reg_ext },
                    .layerCount = 1,
                    .colorAttachmentCount = 1,
                    .pColorAttachments = &off_att,
                };
                vkCmdBeginRendering(cmd, &off_info);

                vk->use_viewport_override = true;
                vk->override_viewport = (VkViewport){
                    .x = -(float)px0,
                    .y = -(float)py0,
                    .width = (float)vk->swapchain_extent.width,
                    .height = (float)vk->swapchain_extent.height,
                    .minDepth = 0.0f,
                    .maxDepth = 1.0f,
                };
                vk->override_scissor = (VkRect2D){
                    .offset = { 0, 0 },
                    .extent = reg_ext,
                };

                for (uint32_t j = i + 1; j < end_i; j++) {
                    const FlangeVkDrawCmd *ic = &cmds[j];
                    if (ic->kind == FLANGE_VK_CMD_QUADS) {
                        flange_vk_quad_draw_range(vk, cmd, f, ic->first, ic->count);
                    } else if (ic->kind == FLANGE_VK_CMD_GLYPHS) {
                        flange_vk_text_draw_range(vk, cmd, f, ic->first, ic->count, ic->clip_id);
                    } else if (ic->kind == FLANGE_VK_CMD_IMAGES) {
                        flange_vk_image_draw(vk, cmd, f, ic->image_handle, ic->bounds,
                                             ic->uv, ic->corner_radii, ic->tint, ic->clip_id);
                    }
                }

                vk->use_viewport_override = false;
                vkCmdEndRendering(cmd);

                transition_image(cmd, rt->target_img[f],
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                 VK_ACCESS_2_SHADER_READ_BIT);

                if (eff_passes > 1) {
                    flange_vk_post_region_record_intermediate(vk, cmd, f, cur_region,
                                                              eff_pipes, eff_passes,
                                                              time_sec, reg_ext);
                }

                /* Barreira explicita entre dois dynamic render passes na swapchain */
                transition_image(cmd, vk->images[img_idx],
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

                VkRenderingAttachmentInfo resume_att = {
                    .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                    .imageView = vk->image_views[img_idx],
                    .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                };
                VkRenderingInfo resume_info = {
                    .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                    .renderArea = { .extent = vk->swapchain_extent },
                    .layerCount = 1,
                    .colorAttachmentCount = 1,
                    .pColorAttachments = &resume_att,
                };
                vkCmdBeginRendering(cmd, &resume_info);

                VkViewport dst_vp = {
                    .x = (float)px0,
                    .y = (float)py0,
                    .width = (float)reg_ext.width,
                    .height = (float)reg_ext.height,
                    .minDepth = 0.0f,
                    .maxDepth = 1.0f,
                };
                VkRect2D dst_scissor = {
                    .offset = { px0, py0 },
                    .extent = reg_ext,
                };
                if (!post_ts_written) {
                    record_ts(vk, cmd, f, 6, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT);
                }
                flange_vk_post_region_draw(vk, cmd, f, cur_region, eff_blend_pipes, eff_passes,
                                           time_sec, dst_vp, dst_scissor, reg_ext);
                if (!post_ts_written) {
                    record_ts(vk, cmd, f, 7, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
                    post_ts_written = true;
                }

                i = end_i;
            }
        }

        vkCmdEndRendering(cmd);

        transition_image(cmd, vk->images[img_idx],
                         VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                         VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                         VK_PIPELINE_STAGE_2_NONE, 0);
    } else {
        bool use_offscreen = (use_post || use_blur) &&
                             flange_vk_post_ensure_target(vk) == FLANGE_OK &&
                             vk->post.target_img[f] != VK_NULL_HANDLE;

        if (use_offscreen) {
            transition_image(cmd, vk->post.target_img[f],
                             VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                             VK_PIPELINE_STAGE_2_NONE, 0,
                             VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

            VkRenderingAttachmentInfo off_att = {
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = vk->post.target_view[f],
                .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                .clearValue = { .color = { .float32 = {
                    vk->transparent ? 0.0f : 0.08f,
                    vk->transparent ? 0.0f : 0.12f,
                    vk->transparent ? 0.0f : 0.18f,
                    vk->transparent ? 0.0f : 1.0f
                } } },
            };
            VkRenderingInfo off_info = {
                .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea = { .extent = vk->swapchain_extent },
                .layerCount = 1,
                .colorAttachmentCount = 1,
                .pColorAttachments = &off_att,
            };
            vkCmdBeginRendering(cmd, &off_info);
            draw_scene_commands(vk, cmd, f, frame, cmds, cmd_count);
            vkCmdEndRendering(cmd);

            transition_image(cmd, vk->post.target_img[f],
                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                             VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                             VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                             VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                             VK_ACCESS_2_SHADER_READ_BIT);
        }

        if (use_offscreen && use_blur) {
            record_ts(vk, cmd, f, 6, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT);
            flange_vk_post_record_blur(vk, cmd, f,
                                       vk->post.target_img[f],
                                       vk->post.target_view[f],
                                       vk->swapchain_extent);

            if (vk->post.blur.imgs[0] != VK_NULL_HANDLE) {
                transition_image(cmd, vk->post.blur.imgs[0],
                                 VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                 VK_ACCESS_2_SHADER_READ_BIT,
                                 VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                 VK_ACCESS_2_TRANSFER_READ_BIT);
                transition_image(cmd, vk->images[img_idx],
                                 VK_IMAGE_LAYOUT_UNDEFINED,
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_PIPELINE_STAGE_2_NONE, 0,
                                 VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                 VK_ACCESS_2_TRANSFER_WRITE_BIT);

                VkImageBlit blit = {
                    .srcSubresource = {
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .layerCount = 1,
                    },
                    .srcOffsets = {
                        { 0, 0, 0 },
                        { (int32_t)vk->post.blur.extents[0].width,
                          (int32_t)vk->post.blur.extents[0].height, 1 },
                    },
                    .dstSubresource = {
                        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                        .layerCount = 1,
                    },
                    .dstOffsets = {
                        { 0, 0, 0 },
                        { (int32_t)vk->swapchain_extent.width,
                          (int32_t)vk->swapchain_extent.height, 1 },
                    },
                };
                vkCmdBlitImage(cmd,
                               vk->post.blur.imgs[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               vk->images[img_idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               1, &blit, VK_FILTER_LINEAR);

                transition_image(cmd, vk->images[img_idx],
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                                 VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                                 VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                 VK_PIPELINE_STAGE_2_NONE, 0);
            }
            record_ts(vk, cmd, f, 7, VK_PIPELINE_STAGE_2_TRANSFER_BIT);
        } else {
            if (use_offscreen && use_post && flange_vk_post_pass_count(vk) > 1) {
                flange_vk_post_record_intermediate_passes(vk, cmd, f, time_sec);
            }

            transition_image(cmd, vk->images[img_idx],
                             VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                             VK_PIPELINE_STAGE_2_NONE, 0,
                             VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

            VkRenderingAttachmentInfo color_att = {
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = vk->image_views[img_idx],
                .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                .clearValue = { .color = { .float32 = {
                    vk->transparent ? 0.0f : 0.08f,
                    vk->transparent ? 0.0f : 0.12f,
                    vk->transparent ? 0.0f : 0.18f,
                    vk->transparent ? 0.0f : 1.0f
                } } },
            };
            VkRenderingInfo render_info = {
                .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea = { .extent = vk->swapchain_extent },
                .layerCount = 1,
                .colorAttachmentCount = 1,
                .pColorAttachments = &color_att,
            };
            vkCmdBeginRendering(cmd, &render_info);
            if (use_offscreen && use_post) {
                record_ts(vk, cmd, f, 6, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT);
                flange_vk_post_draw(vk, cmd, f, time_sec);
                record_ts(vk, cmd, f, 7, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT);
            } else {
                draw_scene_commands(vk, cmd, f, frame, cmds, cmd_count);
            }
            vkCmdEndRendering(cmd);

            transition_image(cmd, vk->images[img_idx],
                             VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                             VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                             VK_PIPELINE_STAGE_2_NONE, 0);
        }
    }

    record_ts(vk, cmd, f, 1, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT);

    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkSemaphoreSubmitInfo wait_sem = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = vk->img_available[f],
        .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    };
    VkCommandBufferSubmitInfo cmd_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = cmd,
    };
    VkSemaphoreSubmitInfo signal_sem = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = vk->render_finished[img_idx],
        .stageMask = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
    };
    VkSubmitInfo2 submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = 1,
        .pWaitSemaphoreInfos = &wait_sem,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmd_info,
        .signalSemaphoreInfoCount = 1,
        .pSignalSemaphoreInfos = &signal_sem,
    };
    VkResult sub = vkQueueSubmit2(vk->graphics_queue, 1, &submit, vk->in_flight[f]);
    if (sub == VK_ERROR_DEVICE_LOST) {
        vk->device_lost = true;
        fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em vkQueueSubmit2\n");
        return FLANGE_ERR_VULKAN_INIT;
    }
    if (sub != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    vk->ts_frame_submitted[f] = vk->ts_supported;
    vk->last_img_idx = img_idx;
    vk->has_presented_image = true;

    VkPresentInfoKHR present = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &vk->render_finished[img_idx],
        .swapchainCount = 1,
        .pSwapchains = &vk->swapchain,
        .pImageIndices = &img_idx,
    };
#ifdef VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME
    VkSwapchainPresentFenceInfoEXT present_fence_info = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT,
        .swapchainCount = 1,
    };
    if (vk->has_swapchain_maintenance1 && vk->present_fences && vk->present_fences[img_idx]) {
        VkResult pf_wait = vkWaitForFences(vk->device, 1, &vk->present_fences[img_idx],
                                           VK_TRUE, UINT64_MAX);
        if (pf_wait == VK_ERROR_DEVICE_LOST) {
            vk->device_lost = true;
            fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em present_fence\n");
            return FLANGE_ERR_VULKAN_INIT;
        }
        vkResetFences(vk->device, 1, &vk->present_fences[img_idx]);
        present_fence_info.pFences = &vk->present_fences[img_idx];
        present.pNext = &present_fence_info;
    }
#endif
    VkResult pres = vkQueuePresentKHR(vk->graphics_queue, &present);
    if (pres == VK_ERROR_DEVICE_LOST) {
        vk->device_lost = true;
        fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em vkQueuePresentKHR\n");
        return FLANGE_ERR_VULKAN_INIT;
    }
    if (pres == VK_SUCCESS || pres == VK_SUBOPTIMAL_KHR) {
        vk->presents_since_recreate++;
    }
    if (pres == VK_ERROR_OUT_OF_DATE_KHR || pres == VK_SUBOPTIMAL_KHR || acq == VK_SUBOPTIMAL_KHR) {
        vk->current_frame = (f + 1) % FLANGE_MAX_FRAMES_IN_FLIGHT;
        vk->swapchain_dirty = true;
        return FLANGE_OK;
    }
    if (pres != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    vk->current_frame = (f + 1) % FLANGE_MAX_FRAMES_IN_FLIGHT;
    return FLANGE_OK;
}

FlangeResult flange_vk_draw_frame(FlangeVk *vk, const FlangeFrameDesc *frame,
                                  FlangeGlyphAtlas *atlas,
                                  FlangeGlyphAtlas *color_atlas) {
    return flange_vk_draw_frame_ordered(vk, frame, NULL, 0, atlas, color_atlas, 0.0f);
}

static void win_cleanup_views_and_sems(VkDevice device, FlangeVkWindow *win) {
    destroy_swapchain_bundle(device, VK_NULL_HANDLE, win->image_count,
                             win->image_views, win->render_finished, win->present_fences);
    win->present_fences = NULL;
    win->render_finished = NULL;
    win->image_views = NULL;
    free(win->images);
    win->images = NULL;
    win->image_count = 0;
}

static FlangeResult win_create_swapchain(FlangeVk *vk, FlangeVkWindow *win) {
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk->physical_device, win->surface, &caps) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(win->window, &pw, &ph);
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        uint32_t w = (uint32_t)(pw > 0 ? pw : 1);
        uint32_t h = (uint32_t)(ph > 0 ? ph : 1);
        extent.width  = clamp_u32(w, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = clamp_u32(h, caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    if (extent.width == 0 || extent.height == 0) {
        return FLANGE_OK;
    }

    uint32_t fmt_count = 0;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical_device, win->surface, &fmt_count, NULL) != VK_SUCCESS ||
        fmt_count == 0) {
        return FLANGE_ERR_VULKAN_INIT;
    }
    VkSurfaceFormatKHR *fmts = malloc(fmt_count * sizeof(*fmts));
    if (!fmts) {
        return FLANGE_ERR_OUT_OF_MEMORY;
    }
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(vk->physical_device, win->surface, &fmt_count, fmts) != VK_SUCCESS) {
        free(fmts);
        return FLANGE_ERR_VULKAN_INIT;
    }

    /* Prefere o mesmo formato dos pipelines compartilhados do VkDevice */
    VkSurfaceFormatKHR chosen = fmts[0];
    bool matched_shared = false;
    for (uint32_t i = 0; i < fmt_count; i++) {
        if (fmts[i].format == vk->swapchain_format &&
            fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = fmts[i];
            matched_shared = true;
            break;
        }
    }
    if (!matched_shared) {
        for (uint32_t i = 0; i < fmt_count; i++) {
            if (fmts[i].format == VK_FORMAT_B8G8R8A8_SRGB &&
                fmts[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                chosen = fmts[i];
                break;
            }
        }
    }
    free(fmts);

    uint32_t img_count = (caps.minImageCount >= 3u) ? caps.minImageCount : (caps.minImageCount + 1u);
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) {
        img_count = caps.maxImageCount;
    }

    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    win->can_transfer_src = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    win->can_transfer_dst = (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0;
    if (win->can_transfer_src) {
        usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    }
    if (win->can_transfer_dst) {
        usage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    VkSwapchainKHR old_sc = win->swapchain;
    VkSwapchainCreateInfoKHR sc_ci = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = win->surface,
        .minImageCount = img_count,
        .imageFormat = chosen.format,
        .imageColorSpace = chosen.colorSpace,
        .imageExtent = extent,
        .imageArrayLayers = 1,
        .imageUsage = usage,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform = caps.currentTransform,
        .compositeAlpha = pick_composite_alpha(caps.supportedCompositeAlpha, win->transparent),
        .presentMode = pick_present_mode(vk->physical_device, win->surface),
        .clipped = VK_TRUE,
        .oldSwapchain = old_sc,
    };

    VkSwapchainKHR new_sc = VK_NULL_HANDLE;
    if (vkCreateSwapchainKHR(vk->device, &sc_ci, NULL, &new_sc) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    if (old_sc != VK_NULL_HANDLE) {
        (void)retire_swapchain(vk->device, &win->retired, &win->retired_count, &win->retired_cap,
                               old_sc, win->image_count, win->image_views,
                               win->render_finished, win->present_fences,
                               &win->presents_since_recreate);
        win->image_views = NULL;
        win->render_finished = NULL;
        win->present_fences = NULL;
        free(win->images);
        win->images = NULL;
        win->image_count = 0;
    } else {
        win_cleanup_views_and_sems(vk->device, win);
        win->presents_since_recreate = 0;
    }

    win->swapchain = new_sc;
    win->swapchain_format = chosen.format;
    win->swapchain_extent = extent;

    if (vkGetSwapchainImagesKHR(vk->device, win->swapchain, &win->image_count, NULL) != VK_SUCCESS ||
        win->image_count == 0) {
        win->image_count = 0;
        return FLANGE_ERR_VULKAN_INIT;
    }

    win->images = calloc(win->image_count, sizeof(VkImage));
    win->image_views = calloc(win->image_count, sizeof(VkImageView));
    win->render_finished = calloc(win->image_count, sizeof(VkSemaphore));
    if (vk->has_swapchain_maintenance1) {
        win->present_fences = calloc(win->image_count, sizeof(VkFence));
    }
    if (!win->images || !win->image_views || !win->render_finished ||
        (vk->has_swapchain_maintenance1 && !win->present_fences)) {
        win_cleanup_views_and_sems(vk->device, win);
        return FLANGE_ERR_OUT_OF_MEMORY;
    }

    if (vkGetSwapchainImagesKHR(vk->device, win->swapchain, &win->image_count, win->images) != VK_SUCCESS) {
        win_cleanup_views_and_sems(vk->device, win);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkSemaphoreCreateInfo sem_ci = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    };
    VkFenceCreateInfo fence_ci = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    for (uint32_t i = 0; i < win->image_count; i++) {
        VkImageViewCreateInfo iv_ci = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = win->images[i],
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = win->swapchain_format,
            .subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };
        if (vkCreateImageView(vk->device, &iv_ci, NULL, &win->image_views[i]) != VK_SUCCESS ||
            vkCreateSemaphore(vk->device, &sem_ci, NULL, &win->render_finished[i]) != VK_SUCCESS ||
            (win->present_fences &&
             vkCreateFence(vk->device, &fence_ci, NULL, &win->present_fences[i]) != VK_SUCCESS)) {
            win_cleanup_views_and_sems(vk->device, win);
            return FLANGE_ERR_VULKAN_INIT;
        }
    }

    return FLANGE_OK;
}

static FlangeResult win_recreate_swapchain(FlangeVk *vk, FlangeVkWindow *win) {
    if (vk->device_lost) {
        return FLANGE_ERR_VULKAN_INIT;
    }
    return win_create_swapchain(vk, win);
}

FlangeResult flange_vk_window_create(FlangeVk *vk, SDL_Window *window, bool transparent,
                                     FlangeVkWindow *out_win) {
    if (!vk || !vk->instance || !vk->device || !window || !out_win) {
        return FLANGE_ERR_INVALID_ARG;
    }
    memset(out_win, 0, sizeof(*out_win));
    out_win->window = window;
    out_win->transparent = transparent;

    if (!SDL_Vulkan_CreateSurface(window, vk->instance, NULL, &out_win->surface)) {
        fprintf(stderr, "flange: SDL_Vulkan_CreateSurface (secondary) falhou: %s\n", SDL_GetError());
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkBool32 supported = VK_FALSE;
    if (vkGetPhysicalDeviceSurfaceSupportKHR(vk->physical_device, vk->graphics_family,
                                             out_win->surface, &supported) != VK_SUCCESS ||
        !supported) {
        fprintf(stderr, "flange: graphics_family nao suporta surface secundaria\n");
        vkDestroySurfaceKHR(vk->instance, out_win->surface, NULL);
        out_win->surface = VK_NULL_HANDLE;
        return FLANGE_ERR_VULKAN_INIT;
    }

    FlangeResult res = win_create_swapchain(vk, out_win);
    if (res != FLANGE_OK) {
        flange_vk_window_destroy(vk, out_win);
        return res;
    }
    return FLANGE_OK;
}

void flange_vk_window_destroy(FlangeVk *vk, FlangeVkWindow *win) {
    if (!vk || !win) {
        return;
    }
    if (vk->device) {
        if (!vk->device_lost && vk->has_swapchain_maintenance1 &&
            win->present_fences && win->image_count > 0) {
            (void)vkWaitForFences(vk->device, win->image_count, win->present_fences,
                                  VK_TRUE, UINT64_MAX);
        }
        collect_retired_swapchains(vk->device, vk->device_lost, vk->has_swapchain_maintenance1,
                                   win->retired, &win->retired_count,
                                   win->presents_since_recreate, win->image_count, true);
        free(win->retired);
        win->retired = NULL;
        win->retired_cap = 0;
        win->retired_count = 0;

        if (!vk->device_lost && !vk->has_swapchain_maintenance1) {
            vkDeviceWaitIdle(vk->device);
        }
        win_cleanup_views_and_sems(vk->device, win);
        if (win->swapchain) {
            vkDestroySwapchainKHR(vk->device, win->swapchain, NULL);
            win->swapchain = VK_NULL_HANDLE;
        }
    }
    if (vk->instance && win->surface) {
        vkDestroySurfaceKHR(vk->instance, win->surface, NULL);
        win->surface = VK_NULL_HANDLE;
    }
    win->swapchain_extent.width = 0;
    win->swapchain_extent.height = 0;
    win->window = NULL;
    win->transparent = false;
    win->can_transfer_src = false;
    win->can_transfer_dst = false;
}

FlangeResult flange_vk_window_draw_frame_ordered(FlangeVk *vk, FlangeVkWindow *win,
                                                 const FlangeFrameDesc *frame,
                                                 const FlangeVkDrawCmd *cmds, uint32_t cmd_count,
                                                 FlangeGlyphAtlas *atlas,
                                                 FlangeGlyphAtlas *color_atlas,
                                                 float time_sec) {
    (void)time_sec;
    if (!vk || !win || vk->device_lost || !win->window || !win->surface) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    if (!win->swapchain || win->swapchain_dirty) {
        FlangeResult res = win_recreate_swapchain(vk, win);
        if (res != FLANGE_OK || !win->swapchain) {
            return res;
        }
        win->swapchain_dirty = false;
    } else {
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(win->window, &pw, &ph);
        if (pw > 0 && ph > 0 &&
            ((uint32_t)pw != win->swapchain_extent.width ||
             (uint32_t)ph != win->swapchain_extent.height)) {
            FlangeResult res = win_recreate_swapchain(vk, win);
            if (res != FLANGE_OK || !win->swapchain) {
                return res;
            }
            win->swapchain_dirty = false;
        }
    }

    uint32_t f = vk->current_frame;

    VkResult wait_res = vkWaitForFences(vk->device, 1, &vk->in_flight[f], VK_TRUE, UINT64_MAX);
    if (wait_res == VK_ERROR_DEVICE_LOST) {
        vk->device_lost = true;
        fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em vkWaitForFences\n");
        return FLANGE_ERR_VULKAN_INIT;
    }

    flange_vk_defer_flush_frame(&vk->defer, vk->device, f);
    collect_retired_swapchains(vk->device, vk->device_lost, vk->has_swapchain_maintenance1,
                               win->retired, &win->retired_count,
                               win->presents_since_recreate, win->image_count, false);

    uint32_t img_idx = 0;
    VkResult acq = vkAcquireNextImageKHR(vk->device, win->swapchain, UINT64_MAX,
                                         vk->img_available[f], VK_NULL_HANDLE, &img_idx);
    if (acq == VK_ERROR_DEVICE_LOST) {
        vk->device_lost = true;
        fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em vkAcquireNextImageKHR\n");
        return FLANGE_ERR_VULKAN_INIT;
    }
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        return win_recreate_swapchain(vk, win);
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    vkResetFences(vk->device, 1, &vk->in_flight[f]);
    vkResetCommandPool(vk->device, vk->cmd_pools[f], 0);

    VkCommandBuffer cmd = vk->cmds[f];
    VkCommandBufferBeginInfo begin_ci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    if (vkBeginCommandBuffer(cmd, &begin_ci) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    flange_vk_text_upload_if_dirty(vk, cmd, f, atlas, color_atlas);

    transition_image(cmd, win->images[img_idx],
                     VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                     VK_PIPELINE_STAGE_2_NONE, 0,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    VkClearColorValue clear_color = win->transparent
        ? (VkClearColorValue){ .float32 = { 0.0f, 0.0f, 0.0f, 0.0f } }
        : (VkClearColorValue){ .float32 = { 0.08f, 0.12f, 0.18f, 1.0f } };

    VkRenderingAttachmentInfo color_att = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = win->image_views[img_idx],
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = { .color = clear_color },
    };
    VkRenderingInfo render_info = {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = { .extent = win->swapchain_extent },
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color_att,
    };

    /* Usa o viewport/extent da janela secundaria durante os draw calls compartilhados */
    SDL_Window *saved_win = vk->window;
    VkExtent2D  saved_ext = vk->swapchain_extent;
    vk->window = win->window;
    vk->swapchain_extent = win->swapchain_extent;

    vkCmdBeginRendering(cmd, &render_info);
    draw_scene_commands(vk, cmd, f, frame, cmds, cmd_count);
    vkCmdEndRendering(cmd);

    vk->window = saved_win;
    vk->swapchain_extent = saved_ext;

    transition_image(cmd, win->images[img_idx],
                     VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                     VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                     VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                     VK_PIPELINE_STAGE_2_NONE, 0);

    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkSemaphoreSubmitInfo wait_sem = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = vk->img_available[f],
        .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    };
    VkCommandBufferSubmitInfo cmd_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = cmd,
    };
    VkSemaphoreSubmitInfo signal_sem = {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = win->render_finished[img_idx],
        .stageMask = VK_PIPELINE_STAGE_2_ALL_GRAPHICS_BIT,
    };
    VkSubmitInfo2 submit = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = 1,
        .pWaitSemaphoreInfos = &wait_sem,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmd_info,
        .signalSemaphoreInfoCount = 1,
        .pSignalSemaphoreInfos = &signal_sem,
    };
    VkResult sub = vkQueueSubmit2(vk->graphics_queue, 1, &submit, vk->in_flight[f]);
    if (sub == VK_ERROR_DEVICE_LOST) {
        vk->device_lost = true;
        fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em vkQueueSubmit2\n");
        return FLANGE_ERR_VULKAN_INIT;
    }
    if (sub != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkPresentInfoKHR present = {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &win->render_finished[img_idx],
        .swapchainCount = 1,
        .pSwapchains = &win->swapchain,
        .pImageIndices = &img_idx,
    };
#ifdef VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME
    VkSwapchainPresentFenceInfoEXT present_fence_info = {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT,
        .swapchainCount = 1,
    };
    if (vk->has_swapchain_maintenance1 && win->present_fences && win->present_fences[img_idx]) {
        VkResult pf_wait = vkWaitForFences(vk->device, 1, &win->present_fences[img_idx],
                                           VK_TRUE, UINT64_MAX);
        if (pf_wait == VK_ERROR_DEVICE_LOST) {
            vk->device_lost = true;
            fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em present_fence (secondary)\n");
            return FLANGE_ERR_VULKAN_INIT;
        }
        vkResetFences(vk->device, 1, &win->present_fences[img_idx]);
        present_fence_info.pFences = &win->present_fences[img_idx];
        present.pNext = &present_fence_info;
    }
#endif
    VkResult pres = vkQueuePresentKHR(vk->graphics_queue, &present);
    if (pres == VK_ERROR_DEVICE_LOST) {
        vk->device_lost = true;
        fprintf(stderr, "flange: VK_ERROR_DEVICE_LOST em vkQueuePresentKHR\n");
        return FLANGE_ERR_VULKAN_INIT;
    }
    if (pres == VK_SUCCESS || pres == VK_SUBOPTIMAL_KHR) {
        win->presents_since_recreate++;
    }
    if (pres == VK_ERROR_OUT_OF_DATE_KHR || pres == VK_SUBOPTIMAL_KHR || acq == VK_SUBOPTIMAL_KHR) {
        vk->current_frame = (f + 1) % FLANGE_MAX_FRAMES_IN_FLIGHT;
        win->swapchain_dirty = true;
        return FLANGE_OK;
    }
    if (pres != VK_SUCCESS) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    vk->current_frame = (f + 1) % FLANGE_MAX_FRAMES_IN_FLIGHT;
    return FLANGE_OK;
}

FlangeResult flange_vk_capture_rgba(FlangeVk *vk, uint8_t *out_rgba,
                                    uint32_t *out_width, uint32_t *out_height,
                                    size_t out_cap_bytes) {
    if (!vk || !vk->device || !out_width || !out_height) {
        return FLANGE_ERR_INVALID_ARG;
    }
    if (vk->device_lost || !vk->swapchain || !vk->has_presented_image) {
        return FLANGE_ERR_VULKAN_INIT;
    }
    if (!vk->swapchain_supports_transfer_src) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    uint32_t w = vk->swapchain_extent.width;
    uint32_t h = vk->swapchain_extent.height;
    *out_width = w;
    *out_height = h;

    if (w == 0 || h == 0) {
        return FLANGE_ERR_INVALID_ARG;
    }
    size_t row_bytes = (size_t)w * 4u;
    if (row_bytes / 4u != (size_t)w || (size_t)h > SIZE_MAX / row_bytes) {
        return FLANGE_ERR_INVALID_ARG;
    }
    size_t total_bytes = row_bytes * (size_t)h;
    if (!out_rgba || out_cap_bytes < total_bytes) {
        return FLANGE_ERR_INVALID_ARG;
    }

    VkBuffer dst_buf = VK_NULL_HANDLE;
    VkDeviceMemory dst_mem = VK_NULL_HANDLE;
    void *dst_ptr = NULL;
    if (!flange_vk_create_mapped_buffer(vk, (VkDeviceSize)total_bytes,
                                        VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                        &dst_buf, &dst_mem, &dst_ptr)) {
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkCommandPoolCreateInfo pool_ci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
        .queueFamilyIndex = vk->graphics_family,
    };
    VkCommandPool pool = VK_NULL_HANDLE;
    if (vkCreateCommandPool(vk->device, &pool_ci, NULL, &pool) != VK_SUCCESS) {
        vkUnmapMemory(vk->device, dst_mem);
        vkDestroyBuffer(vk->device, dst_buf, NULL);
        vkFreeMemory(vk->device, dst_mem, NULL);
        return FLANGE_ERR_VULKAN_INIT;
    }

    VkCommandBufferAllocateInfo alloc_ci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkImage src_img = vk->images[vk->last_img_idx];
    bool ok = (vkAllocateCommandBuffers(vk->device, &alloc_ci, &cmd) == VK_SUCCESS);

    if (ok) {
        VkCommandBufferBeginInfo bi = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };
        ok = (vkBeginCommandBuffer(cmd, &bi) == VK_SUCCESS);
    }

    if (ok) {
        transition_image(cmd, src_img,
                         VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_PIPELINE_STAGE_2_NONE, 0,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                         VK_ACCESS_2_TRANSFER_READ_BIT);

        VkBufferImageCopy region = {
            .imageSubresource = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .layerCount = 1,
            },
            .imageExtent = { w, h, 1 },
        };
        vkCmdCopyImageToBuffer(cmd, src_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               dst_buf, 1, &region);

        transition_image(cmd, src_img,
                         VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                         VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                         VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                         VK_ACCESS_2_TRANSFER_READ_BIT,
                         VK_PIPELINE_STAGE_2_NONE, 0);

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
            VkResult sr = vkQueueSubmit2(vk->graphics_queue, 1, &submit, fence);
            if (sr == VK_ERROR_DEVICE_LOST) {
                vk->device_lost = true;
                ok = false;
            } else if (sr == VK_SUCCESS) {
                VkResult wr = vkWaitForFences(vk->device, 1, &fence, VK_TRUE, UINT64_MAX);
                if (wr == VK_ERROR_DEVICE_LOST) {
                    vk->device_lost = true;
                    ok = false;
                } else {
                    ok = (wr == VK_SUCCESS);
                }
            } else {
                ok = false;
            }
            vkDestroyFence(vk->device, fence, NULL);
        } else {
            ok = false;
        }
    }

    if (ok) {
        const uint8_t *src = (const uint8_t *)dst_ptr;
        bool is_bgra = (vk->swapchain_format == VK_FORMAT_B8G8R8A8_SRGB ||
                        vk->swapchain_format == VK_FORMAT_B8G8R8A8_UNORM);
        if (is_bgra) {
            for (size_t i = 0; i < total_bytes; i += 4) {
                out_rgba[i + 0] = src[i + 2];
                out_rgba[i + 1] = src[i + 1];
                out_rgba[i + 2] = src[i + 0];
                out_rgba[i + 3] = src[i + 3];
            }
        } else {
            memcpy(out_rgba, src, total_bytes);
        }
    }

    vkDestroyCommandPool(vk->device, pool, NULL);
    vkUnmapMemory(vk->device, dst_mem);
    vkDestroyBuffer(vk->device, dst_buf, NULL);
    vkFreeMemory(vk->device, dst_mem, NULL);

    return ok ? FLANGE_OK : FLANGE_ERR_VULKAN_INIT;
}
