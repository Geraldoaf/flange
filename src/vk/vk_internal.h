#ifndef FLANGE_VK_INTERNAL_H
#define FLANGE_VK_INTERNAL_H

#include "flange.h"
#include "text/text_internal.h"
#include "vk/vk_defer.h"
#include <SDL3/SDL.h>
#include <vulkan/vulkan.h>

#define FLANGE_MAX_FRAMES_IN_FLIGHT 2
#define FLANGE_INITIAL_QUADS  1024
#define FLANGE_INITIAL_GLYPHS 2048
#define FLANGE_MAX_QUADS  16384
#define FLANGE_MAX_GLYPHS 32768
#define FLANGE_MAX_CLIPS  1024
#define FLANGE_VK_MAX_IMAGES 256

/* Flags de FlangeQuad.flags (espelhados em shaders/quad.vert & quad.frag) */
#define FLANGE_VK_QUAD_FLAG_SHADOW    (1u << 0)
#define FLANGE_VK_QUAD_FLAG_GRADIENT  (1u << 1)
#define FLANGE_VK_QUAD_FLAG_UNDERCURL (1u << 2)
#define FLANGE_VK_QUAD_FLAG_ARC       (1u << 3)

typedef enum FlangeVkDrawCmdKind {
    FLANGE_VK_CMD_QUADS             = 0,
    FLANGE_VK_CMD_GLYPHS            = 1,
    FLANGE_VK_CMD_IMAGES            = 2,
    FLANGE_VK_CMD_POST_REGION_BEGIN = 3,
    FLANGE_VK_CMD_POST_REGION_END   = 4,
} FlangeVkDrawCmdKind;

typedef struct FlangeVkDrawCmd {
    FlangeVkDrawCmdKind kind;
    uint32_t            first;
    uint32_t            count;
    uint32_t            clip_id;
    FlangeHandle        image_handle;
    FlangeRect          bounds;
    FlangeRect          uv;
    float               corner_radii[4];
    FlangeColor         tint;
} FlangeVkDrawCmd;

typedef struct FlangeVkTimestamps {
    double quads_us;
    double text_us;
    double images_us;
    double post_us;
    double total_us;
    bool   valid;
} FlangeVkTimestamps;

/* 8 query slots por frame-in-flight:
 * [0,1] total, [2,3] quads, [4,5] text, [6,7] post */
#define FLANGE_VK_TS_PER_FRAME 8

typedef struct FlangeVkQuad {
    VkDescriptorSetLayout desc_layout;
    VkDescriptorPool      desc_pool;
    VkDescriptorSet       desc_sets[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkPipelineLayout      pipeline_layout;
    VkPipeline            pipeline;
    VkBuffer              bufs[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory        mems[FLANGE_MAX_FRAMES_IN_FLIGHT];
    void                 *mapped[FLANGE_MAX_FRAMES_IN_FLIGHT];
    uint32_t              caps[FLANGE_MAX_FRAMES_IN_FLIGHT];
} FlangeVkQuad;

typedef struct FlangeVkText {
    VkImage               atlas_img;
    VkDeviceMemory        atlas_mem;
    VkImageView           atlas_view;
    VkSampler             atlas_sampler;
    bool                  atlas_initialized;

    VkImage               color_atlas_img;
    VkDeviceMemory        color_atlas_mem;
    VkImageView           color_atlas_view;
    bool                  color_atlas_initialized;

    VkBuffer              staging_bufs[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory        staging_mems[FLANGE_MAX_FRAMES_IN_FLIGHT];
    void                 *staging_mapped[FLANGE_MAX_FRAMES_IN_FLIGHT];

    VkBuffer              color_staging_bufs[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory        color_staging_mems[FLANGE_MAX_FRAMES_IN_FLIGHT];
    void                 *color_staging_mapped[FLANGE_MAX_FRAMES_IN_FLIGHT];

    VkDescriptorSetLayout desc_layout;
    VkDescriptorPool      desc_pool;
    VkDescriptorSet       desc_sets[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkPipelineLayout      pipeline_layout;
    VkPipeline            pipeline;
    VkBuffer              glyph_bufs[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory        glyph_mems[FLANGE_MAX_FRAMES_IN_FLIGHT];
    void                 *glyph_mapped[FLANGE_MAX_FRAMES_IN_FLIGHT];
    uint32_t              glyph_caps[FLANGE_MAX_FRAMES_IN_FLIGHT];
} FlangeVkText;

typedef struct FlangeVkImageSlot {
    VkImage        image;
    VkDeviceMemory mem;
    VkImageView    view;
    VkDescriptorSet desc_sets[FLANGE_MAX_FRAMES_IN_FLIGHT];
    uint32_t       width;
    uint32_t       height;
    VkFormat       format;
    uint32_t       generation;
    bool           alive;
    bool           initialized;
} FlangeVkImageSlot;

typedef struct FlangeVkImageSys {
    VkSampler             sampler;
    VkDescriptorSetLayout desc_layout;
    VkDescriptorPool      desc_pool;
    VkPipelineLayout      pipeline_layout;
    VkPipeline            pipeline;
    FlangeVkImageSlot     slots[FLANGE_VK_MAX_IMAGES];
} FlangeVkImageSys;

typedef struct FlangeVkBlur {
    bool                  active;
    float                 offset;
    VkExtent2D            base_extent;
    VkExtent2D            extents[2]; /* [0] = 1/2, [1] = 1/4 */
    VkImage               imgs[2];
    VkDeviceMemory        mems[2];
    VkImageView           views[2];
    VkSampler             sampler;
    VkDescriptorSetLayout desc_layout;
    VkDescriptorPool      desc_pool;
    VkDescriptorSet       sets[3];    /* [0]=unused(compat), [1]=half->quarter, [2]=quarter->half */
    VkDescriptorSet       src_sets[FLANGE_MAX_FRAMES_IN_FLIGHT]; /* target_view[f] -> half */
    VkPipelineLayout      pipeline_layout;
    VkPipeline            down_pipeline;
    VkPipeline            up_pipeline;
} FlangeVkBlur;

#define FLANGE_VK_MAX_POST_PASSES  8
#define FLANGE_VK_MAX_POST_EFFECTS 16
#define FLANGE_VK_MAX_POST_REGIONS 8

typedef struct FlangeVkPostEffect {
    VkPipeline pipelines[FLANGE_VK_MAX_POST_PASSES];
    VkPipeline blend_pipelines[FLANGE_VK_MAX_POST_PASSES];
    uint32_t   pass_count;
    uint32_t   generation;
    bool       alive;
} FlangeVkPostEffect;

typedef struct FlangeVkPostRegionTarget {
    VkImage         target_img[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory  target_mem[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkImageView     target_view[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkImage         ping_img[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory  ping_mem[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkImageView     ping_view[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkExtent2D      target_extent[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkExtent2D      ping_extent[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDescriptorSet desc_set[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDescriptorSet ping_desc_set[FLANGE_MAX_FRAMES_IN_FLIGHT];
} FlangeVkPostRegionTarget;

typedef struct FlangeVkPost {
    bool                       active;
    VkImage                    target_img[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory             target_mem[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkImageView                target_view[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkImage                    ping_img[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory             ping_mem[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkImageView                ping_view[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkExtent2D                 target_extent;
    VkExtent2D                 ping_extent;
    VkSampler                  sampler;
    VkDescriptorSetLayout      desc_layout;
    VkDescriptorPool           desc_pool;
    VkDescriptorSet            desc_set[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDescriptorSet            ping_desc_set[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkPipelineLayout           pipeline_layout;
    VkPipeline                 pipelines[FLANGE_VK_MAX_POST_PASSES];
    VkPipeline                 blend_pipelines[FLANGE_VK_MAX_POST_PASSES];
    uint32_t                   pass_count;
    FlangeVkPostEffect         effects[FLANGE_VK_MAX_POST_EFFECTS];
    FlangeVkPostRegionTarget   regions[FLANGE_VK_MAX_POST_REGIONS];
    uint32_t                  *frag_spv;
    size_t                     frag_spv_bytes;
    FlangePostUniforms         uniforms;
    FlangeVkBlur               blur;
} FlangeVkPost;

typedef struct FlangeVkRetiredSwapchain {
    VkSwapchainKHR swapchain;
    uint32_t       image_count;
    VkImageView   *image_views;
    VkSemaphore   *render_finished;
    VkFence       *present_fences;
    uint32_t       frames_remaining;
} FlangeVkRetiredSwapchain;

typedef struct FlangeVkWindow {
    SDL_Window               *window;
    bool                      transparent;
    VkSurfaceKHR              surface;
    VkSwapchainKHR            swapchain;
    VkFormat                  swapchain_format;
    VkExtent2D                swapchain_extent;
    uint32_t                  image_count;
    VkImage                  *images;
    VkImageView              *image_views;
    VkSemaphore              *render_finished; /* alocado por imagem da swapchain (image_count) */
    VkFence                  *present_fences;  /* alocado por imagem quando swapchain_maintenance1 ativo */
    FlangeVkRetiredSwapchain *retired;
    uint32_t                  retired_count;
    uint32_t                  retired_cap;
    uint32_t                  presents_since_recreate;
    bool                      can_transfer_src;
    bool                      can_transfer_dst;
    bool                      swapchain_dirty;
} FlangeVkWindow;

typedef struct FlangeVk {
    SDL_Window      *window;
    bool             transparent;
    bool             device_lost;
    bool             is_srgb_swapchain;
    bool             swapchain_supports_transfer_src;
    bool             has_swapchain_maintenance1;
    bool             swapchain_dirty;

    bool             use_viewport_override;
    VkViewport       override_viewport;
    VkRect2D         override_scissor;

    VkInstance       instance;
    VkSurfaceKHR     surface;
    VkPhysicalDevice physical_device;
    VkDevice         device;
    VkQueue          graphics_queue;
    uint32_t         graphics_family;

    VkSwapchainKHR            swapchain;
    VkFormat                  swapchain_format;
    VkExtent2D                swapchain_extent;
    uint32_t                  image_count;
    VkImage                  *images;
    VkImageView              *image_views;
    VkSemaphore              *render_finished; /* alocado por imagem da swapchain (image_count) */
    VkFence                  *present_fences;  /* alocado por imagem quando swapchain_maintenance1 ativo */
    FlangeVkRetiredSwapchain *retired;
    uint32_t                  retired_count;
    uint32_t                  retired_cap;
    uint32_t                  presents_since_recreate;

    VkCommandPool    cmd_pools[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkCommandBuffer  cmds[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkSemaphore      img_available[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkFence          in_flight[FLANGE_MAX_FRAMES_IN_FLIGHT];
    uint32_t         current_frame;
    uint32_t         last_img_idx;
    bool             has_presented_image;

    VkBuffer         clip_bufs[FLANGE_MAX_FRAMES_IN_FLIGHT];
    VkDeviceMemory   clip_mems[FLANGE_MAX_FRAMES_IN_FLIGHT];
    void            *clip_mapped[FLANGE_MAX_FRAMES_IN_FLIGHT];
    uint32_t         clip_count[FLANGE_MAX_FRAMES_IN_FLIGHT];

    VkQueryPool      ts_pool;
    float            ts_period_ns;
    bool             ts_supported;
    bool             ts_frame_submitted[FLANGE_MAX_FRAMES_IN_FLIGHT];
    FlangeVkTimestamps last_timestamps;

    FlangeVkDefer    defer;

    VkPipelineCache  pipeline_cache;
    FlangeVkQuad     quad;
    FlangeVkText     text;
    FlangeVkImageSys image;
    FlangeVkPost     post;
} FlangeVk;

bool flange_vk_find_memory_type(VkPhysicalDevice phys, uint32_t type_bits,
                                VkMemoryPropertyFlags props, uint32_t *out_idx);
bool flange_vk_load_spv(VkDevice device, const char *path, VkShaderModule *out_mod);
bool flange_vk_create_mapped_buffer(FlangeVk *vk, VkDeviceSize size, VkBufferUsageFlags usage,
                                    VkBuffer *out_buf, VkDeviceMemory *out_mem, void **out_ptr);
bool flange_vk_is_format_srgb(VkFormat fmt);
void flange_vk_logical_viewport(const FlangeVk *vk, float *out_w, float *out_h);
uint32_t flange_vk_upload_clips(FlangeVk *vk, uint32_t frame_idx, const FlangeFrameDesc *frame);
FlangeResult flange_vk_get_gpu_timestamps(const FlangeVk *vk, FlangeVkTimestamps *out);
void flange_vk_read_timestamps_for_frame(FlangeVk *vk, uint32_t frame_idx);

FlangeResult flange_vk_init(FlangeVk *vk, SDL_Window *window, bool transparent,
                            bool prefer_discrete_gpu);
void         flange_vk_shutdown(FlangeVk *vk);

FlangeResult flange_vk_frame_resources_create(FlangeVk *vk);
void         flange_vk_frame_resources_destroy(FlangeVk *vk);
FlangeResult flange_vk_swapchain_create(FlangeVk *vk);
void         flange_vk_swapchain_destroy(FlangeVk *vk);
FlangeResult flange_vk_draw_frame(FlangeVk *vk, const FlangeFrameDesc *frame,
                                  FlangeGlyphAtlas *atlas,
                                  FlangeGlyphAtlas *color_atlas);
FlangeResult flange_vk_draw_frame_ordered(FlangeVk *vk, const FlangeFrameDesc *frame,
                                          const FlangeVkDrawCmd *cmds, uint32_t cmd_count,
                                          FlangeGlyphAtlas *atlas,
                                          FlangeGlyphAtlas *color_atlas,
                                          float time_sec);

FlangeResult flange_vk_window_create(FlangeVk *vk, SDL_Window *window, bool transparent,
                                     FlangeVkWindow *out_win);
void         flange_vk_window_destroy(FlangeVk *vk, FlangeVkWindow *win);
FlangeResult flange_vk_window_draw_frame_ordered(FlangeVk *vk, FlangeVkWindow *win,
                                                 const FlangeFrameDesc *frame,
                                                 const FlangeVkDrawCmd *cmds, uint32_t cmd_count,
                                                 FlangeGlyphAtlas *atlas,
                                                 FlangeGlyphAtlas *color_atlas,
                                                 float time_sec);
FlangeResult flange_vk_capture_rgba(FlangeVk *vk, uint8_t *out_rgba,
                                    uint32_t *out_width, uint32_t *out_height,
                                    size_t out_cap_bytes);

FlangeResult flange_vk_quad_init(FlangeVk *vk);
void         flange_vk_quad_destroy(FlangeVk *vk);
uint32_t     flange_vk_quad_upload(FlangeVk *vk, uint32_t frame_idx, const FlangeFrameDesc *frame);
void         flange_vk_quad_draw_range(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                                       uint32_t first, uint32_t count);
void         flange_vk_quad_draw(FlangeVk *vk, VkCommandBuffer cmd,
                                 uint32_t frame_idx, const FlangeFrameDesc *frame);

FlangeResult flange_vk_text_init(FlangeVk *vk);
void         flange_vk_text_destroy(FlangeVk *vk);
void         flange_vk_text_upload_if_dirty(FlangeVk *vk, VkCommandBuffer cmd,
                                            uint32_t frame_idx,
                                            FlangeGlyphAtlas *atlas,
                                            FlangeGlyphAtlas *color_atlas);
uint32_t     flange_vk_text_upload(FlangeVk *vk, uint32_t frame_idx, const FlangeFrameDesc *frame);
void         flange_vk_text_draw_range(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                                       uint32_t first, uint32_t count, uint32_t clip_id);
void         flange_vk_text_draw(FlangeVk *vk, VkCommandBuffer cmd,
                                 uint32_t frame_idx, const FlangeFrameDesc *frame);

FlangeResult flange_vk_image_sys_init(FlangeVk *vk);
void         flange_vk_image_sys_destroy(FlangeVk *vk);
FlangeResult flange_vk_image_create(FlangeVk *vk, uint32_t width, uint32_t height,
                                    const void *rgba8_pixels, FlangeHandle *out_handle);
FlangeResult flange_vk_image_update(FlangeVk *vk, FlangeHandle handle,
                                    uint32_t width, uint32_t height,
                                    const void *rgba8_pixels);
void         flange_vk_image_destroy(FlangeVk *vk, FlangeHandle handle);
void         flange_vk_image_draw(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                                  FlangeHandle handle, FlangeRect bounds, FlangeRect uv,
                                  const float corner_radii[4], FlangeColor tint,
                                  uint32_t clip_id);

static inline uint32_t flange_vk_defer_retire_frame(const FlangeVk *vk) {
    return (vk->current_frame + FLANGE_MAX_FRAMES_IN_FLIGHT - 1u) % FLANGE_MAX_FRAMES_IN_FLIGHT;
}

FlangeResult flange_vk_post_init(FlangeVk *vk);
void         flange_vk_post_destroy(FlangeVk *vk);
bool         flange_vk_post_is_active(const FlangeVk *vk);
FlangeResult flange_vk_post_set_shader_spv(FlangeVk *vk, const uint32_t *spv_code,
                                           size_t spv_bytes);
FlangeResult flange_vk_post_add_shader_spv(FlangeVk *vk, const uint32_t *spv_code,
                                           size_t spv_bytes);
uint32_t     flange_vk_post_pass_count(const FlangeVk *vk);
FlangeResult flange_vk_post_set_shader_file(FlangeVk *vk, const char *spv_path);
void         flange_vk_post_clear_shader(FlangeVk *vk);
FlangeResult flange_vk_post_set_uniforms(FlangeVk *vk, const FlangePostUniforms *uniforms);
static inline void flange_vk_get_draw_viewport_scissor(const FlangeVk *vk,
                                                       VkViewport *out_vp,
                                                       VkRect2D *out_scissor) {
    if (vk->use_viewport_override) {
        *out_vp = vk->override_viewport;
        *out_scissor = vk->override_scissor;
        return;
    }
    *out_vp = (VkViewport){
        .x = 0.0f,
        .y = 0.0f,
        .width = (float)vk->swapchain_extent.width,
        .height = (float)vk->swapchain_extent.height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    *out_scissor = (VkRect2D){
        .offset = { 0, 0 },
        .extent = vk->swapchain_extent,
    };
}

FlangeResult flange_vk_post_ensure_target(FlangeVk *vk);
FlangeResult flange_vk_post_ensure_target_extent(FlangeVk *vk, VkExtent2D extent);
void         flange_vk_post_record_intermediate_passes(FlangeVk *vk, VkCommandBuffer cmd,
                                                       uint32_t frame_idx, float time_sec);
void         flange_vk_post_record_intermediate_passes_extent(FlangeVk *vk, VkCommandBuffer cmd,
                                                              uint32_t frame_idx, float time_sec,
                                                              VkExtent2D extent);
void         flange_vk_post_draw(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                                 float time_sec);
void         flange_vk_post_draw_rect(FlangeVk *vk, VkCommandBuffer cmd, uint32_t frame_idx,
                                      float time_sec, VkViewport vp, VkRect2D scissor,
                                      VkExtent2D region_extent, bool use_blend);

FlangeResult flange_vk_post_effect_create_spv(FlangeVk *vk, const uint32_t *spv_code,
                                              size_t spv_bytes, FlangeHandle *out_handle);
FlangeResult flange_vk_post_effect_add_pass_spv(FlangeVk *vk, FlangeHandle handle,
                                                const uint32_t *spv_code, size_t spv_bytes);
FlangeResult flange_vk_post_effect_create_file(FlangeVk *vk, const char *spv_path,
                                               FlangeHandle *out_handle);
void         flange_vk_post_effect_destroy(FlangeVk *vk, FlangeHandle handle);
bool         flange_vk_post_region_resolve_effect(const FlangeVk *vk, FlangeHandle handle,
                                                  const VkPipeline **out_pipes,
                                                  const VkPipeline **out_blend_pipes,
                                                  uint32_t *out_pass_count);
FlangeResult flange_vk_post_region_ensure_target(FlangeVk *vk, uint32_t frame_idx,
                                                 uint32_t region_idx, VkExtent2D extent,
                                                 bool need_ping);
void         flange_vk_post_region_record_intermediate(FlangeVk *vk, VkCommandBuffer cmd,
                                                       uint32_t frame_idx, uint32_t region_idx,
                                                       const VkPipeline *pipes, uint32_t pass_count,
                                                       float time_sec, VkExtent2D extent);
void         flange_vk_post_region_draw(FlangeVk *vk, VkCommandBuffer cmd,
                                        uint32_t frame_idx, uint32_t region_idx,
                                        const VkPipeline *blend_pipes, uint32_t pass_count,
                                        float time_sec, VkViewport vp, VkRect2D scissor,
                                        VkExtent2D region_extent);

FlangeResult flange_vk_post_set_blur(FlangeVk *vk, bool enabled, float offset);
bool         flange_vk_post_blur_is_active(const FlangeVk *vk);
void         flange_vk_post_record_blur(FlangeVk *vk, VkCommandBuffer cmd,
                                        uint32_t frame_idx,
                                        VkImage src_img, VkImageView src_view,
                                        VkExtent2D src_extent);

#endif /* FLANGE_VK_INTERNAL_H */
