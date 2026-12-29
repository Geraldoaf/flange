# Changelog

All notable changes to `libflange` will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.1.5] - 2026-12-28

### Fixed
- Per-frame-in-flight regional post-processing target and ping-pong tracking (`target_extent[FLANGE_MAX_FRAMES_IN_FLIGHT]`, `ping_extent[FLANGE_MAX_FRAMES_IN_FLIGHT]`, `flange_vk_post_region_ensure_target(vk, frame_idx, ...)`) so resizing a post region only reallocates and updates the current frame's image and descriptor set without touching in-flight frames.
- Guarded GPU timestamp query writes (`post_ts_written`) in multi-region post-processing frames so query slots 6/7 are written at most once per frame.

## [0.1.4] - 2026-12-28

### Added
- Regional post-processing draw commands `FLANGE_DRAW_CMD_POST_REGION_BEGIN` and `FLANGE_DRAW_CMD_POST_REGION_END` in `include/flange.h` to apply shaders only inside specific logical regions `{x, y, w, h}` while keeping surrounding UI and overlays crisp.
- Multi-shader handle-based post effect API (`flange_post_effect_create_spv`, `flange_post_effect_add_pass_spv`, `flange_post_effect_create_file`, `flange_post_effect_destroy`) allowing up to 16 independent shader chains and 8 offscreen regions per frame.
- Per-region Vulkan 1.3 offscreen target pool (`target_img` + `ping_img` per frame-in-flight with deferred image retirement) and premultiplied `SRC_OVER` blend pipelines (`blend_pipelines[]`) for transparent swapchain compositing.
- Viewport/scissor override helper (`flange_vk_get_draw_viewport_scissor`) across quad, text, and image pipelines so regional offscreen rendering requires zero shader edits.
- Go CGO bindings: `DrawCmdPostRegionBegin`, `DrawCmdPostRegionEnd`, `BeginPostRegionCmd`, `BeginPostRegionWithEffectCmd`, `EndPostRegionCmd`, `CreatePostEffectSPV`, `AddPostEffectPassSPV`, `CreatePostEffectFile`, and `DestroyPostEffect`.
- Example `13_post_region` and demo fragment shaders (`shaders/post_crt_demo.frag`, `shaders/post_wave_demo.frag`) showing two independent shader regions side-by-side in the same frame.

### Changed
- Routed GPU selection and primary font loading info messages through `flange_log_emit` (`FLANGE_LOG_LEVEL_INFO`) instead of direct `printf`.

## [0.1.3] - 2026-12-28

### Added
- `flange_window_set_backdrop_blur_ex(ctx, enabled, corner_radius)` C API and Go CGO helper `(*Context).SetBackdropBlurEx(enabled, cornerRadius)` to specify rounded corner radius for native backdrop blur.

### Fixed
- Wayland (`ext_background_effect_manager_v1` / `org_kde_kwin_blur_manager`) and X11 (`_KDE_NET_WM_BLUR_BEHIND_REGION`) backdrop blur regions now approximate rounded corners with horizontal 1 px strips (`ceilf(r - sqrtf(r^2 - dy^2))`) so blur does not bleed outside rounded transparent windows.
- Cached `wl_compositor` proxy to avoid Wayland registry roundtrips and automatically update the rounded blur region on window resize (auto-disabling corner radius in fullscreen).

## [0.1.2] - 2026-12-28

### Added
- `flange_window_set_csd_hit_test` C API for zero-callback native CSD window dragging and edge resizing (auto-disabled in fullscreen).
- Go CGO helpers `(*Context).SetCSDHitTest` and `(*Context).ClearCSDHitTest` in `bindings/go/flange.go`.
- GitHub Actions workflow (`.github/workflows/release.yml`) to automatically create/update GitHub Releases from `CHANGELOG.md` on `v*` tag pushes.

### Fixed
- Added `build/generated/include` to `#cgo CFLAGS` in `bindings/go/flange.go` so `flange_version.h` is found during Go builds.

## [0.1.1] - 2026-12-28

### Added
- Single-source-of-truth versioning via `VERSION`, generated `flange_version.h`, ELF `VERSION`/`SOVERSION`, and runtime API (`flange_version_string()`, `flange_version_numbers()`).
- Lock-free swapchain recreation using `oldSwapchain` + deferred retirement with `VK_EXT_swapchain_maintenance1` (`VkSwapchainPresentFenceInfoEXT`) and unextended fallback.
- Resize event coalescing in SDL3 event queue (`queue_push`).
- `VK_PRESENT_MODE_MAILBOX_KHR` preference (with `FIFO_KHR` fallback) and avoiding unnecessary 4th swapchain image when `minImageCount >= 3`.
- Automatic monitor refresh rate detection via SDL3 when `FlangeConfig.max_fps == 0`.
- Example `12_smooth_resize` to visualize frame times and resize smoothness.

### Changed
- `recreate_swapchain` and `win_recreate_swapchain` no longer block with `vkDeviceWaitIdle` and recreate at most once per frame via `swapchain_dirty`.

## [0.1.0] - 2026-12-26

### Added
- Initial C17 + SDL3 + Vulkan 1.3 core library (`libflange.so`).
- Uber-Quad SDF renderer, HarfBuzz/FreeType2/Fontconfig text engine with Color Emoji atlas, image subsystem, Dual Kawase blur, post-processing pipeline, and GPU timestamps.
- Core arena-based Flexbox 2D layout engine (`flange_layout.h`).
- Multi-window (`FlangeWindow*`), borderless CSD, IME, clipboard, native cursors, drag & drop, and XDG file dialogs.
- Optional on-demand modules (`modules/tex`, `modules/media`), Go CGO and `purego` bindings, and smoke tests.
