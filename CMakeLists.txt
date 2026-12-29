cmake_minimum_required(VERSION 3.25)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" FLANGE_VERSION_RAW)
string(STRIP "${FLANGE_VERSION_RAW}" FLANGE_VERSION_RAW)

project(flange
  VERSION ${FLANGE_VERSION_RAW}
  DESCRIPTION "Independent 2D/UI library in C17 + SDL3 + Vulkan 1.3"
  LANGUAGES C CXX
)

set(FLANGE_ABI_VERSION 1)

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/include/flange_version.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/include/flange_version.h"
  @ONLY
)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(FLANGE_BUILD_SHARED "Build libflange as a shared library" ON)
option(FLANGE_BUILD_EXAMPLES "Build example executables" ON)
option(FLANGE_BUILD_TESTS "Build headless smoke tests" ON)
option(FLANGE_ENABLE_SANITIZERS "Enable ASan/UBSan in Debug builds" ON)
option(FLANGE_ENABLE_SHADER_HOTRELOAD "Enable runtime GLSL450-to-SPIRV compilation" OFF)
option(FLANGE_ENABLE_SVG "Enable native SVG rasterization via librsvg-2.0 + cairo" OFF)
option(FLANGE_BUILD_TEX "Build optional libflange_tex.so module" OFF)
option(FLANGE_BUILD_MEDIA "Build optional libflange_media.so module" OFF)
option(FLANGE_FETCH_SDL3 "Automatically fetch and build SDL3 if not found on the system" ON)

find_package(SDL3 QUIET CONFIG)
if(NOT SDL3_FOUND)
  if(FLANGE_FETCH_SDL3)
    message(STATUS "SDL3 not found on system; fetching SDL3 via FetchContent...")
    include(FetchContent)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
      SDL3
      GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
      GIT_TAG release-3.2.8
      GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(SDL3)
  else()
    message(FATAL_ERROR "SDL3 not found. Install libsdl3-dev (or SDL3-devel / sdl3) or enable -DFLANGE_FETCH_SDL3=ON.")
  endif()
endif()
find_package(Vulkan REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FLANGE_TEXT REQUIRED IMPORTED_TARGET freetype2 harfbuzz fontconfig)

if(FLANGE_ENABLE_SVG)
  pkg_check_modules(FLANGE_SVG IMPORTED_TARGET librsvg-2.0 cairo)
endif()

if(UNIX AND NOT APPLE)
  pkg_check_modules(FLANGE_WAYLAND IMPORTED_TARGET wayland-client)
  pkg_check_modules(FLANGE_X11 IMPORTED_TARGET x11)
endif()

set(FLANGE_SOURCES
  src/flange_api.c
  src/module_loader.c
  src/svg.c
  src/platform/sdl3_window.c
  src/vk/vk_ctx.c
  src/vk/vk_defer.c
  src/vk/vk_swapchain.c
  src/vk/vk_quad.c
  src/vk/vk_image.c
  src/vk/vk_post.c
  src/text/glyph_atlas.c
  src/text/font_mgr.c
  src/vk/vk_text.c
  src/layout/layout.c
)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/vk/vma_impl.cpp")
  list(APPEND FLANGE_SOURCES src/vk/vma_impl.cpp)
endif()

if(FLANGE_BUILD_SHARED)
  add_library(flange SHARED ${FLANGE_SOURCES})
else()
  add_library(flange STATIC ${FLANGE_SOURCES})
endif()

add_library(flange::flange ALIAS flange)

set_target_properties(flange PROPERTIES
  VERSION ${PROJECT_VERSION}
  SOVERSION ${FLANGE_ABI_VERSION}
)

target_include_directories(flange
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/generated/include>
    $<INSTALL_INTERFACE:include>
  PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

target_link_libraries(flange
  PRIVATE
    SDL3::SDL3
    Vulkan::Vulkan
    PkgConfig::FLANGE_TEXT
)

if(FLANGE_ENABLE_SVG AND FLANGE_SVG_FOUND)
  target_link_libraries(flange PRIVATE PkgConfig::FLANGE_SVG)
  target_compile_definitions(flange PRIVATE FLANGE_HAS_SVG=1)
endif()

if(UNIX AND NOT APPLE)
  if(FLANGE_WAYLAND_FOUND)
    target_link_libraries(flange PRIVATE PkgConfig::FLANGE_WAYLAND)
    target_compile_definitions(flange PRIVATE FLANGE_HAS_WAYLAND=1)
  endif()
  if(FLANGE_X11_FOUND)
    target_link_libraries(flange PRIVATE PkgConfig::FLANGE_X11)
    target_compile_definitions(flange PRIVATE FLANGE_HAS_X11=1)
  endif()
endif()

if(UNIX AND NOT APPLE)
  target_link_libraries(flange PRIVATE m)
endif()

if(FLANGE_ENABLE_SHADER_HOTRELOAD)
  target_compile_definitions(flange PUBLIC FLANGE_ENABLE_SHADER_HOTRELOAD=1)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(flange PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(flange PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Sanitizers no Debug (use com LSAN_OPTIONS=suppressions=.../lsan.supp)
if(FLANGE_ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  set(FLANGE_SANITIZER_FLAGS "-fsanitize=address,undefined -fno-omit-frame-pointer")
  target_compile_options(flange PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined -fno-omit-frame-pointer>)
  target_link_options(flange PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined>)
endif()

find_program(FLANGE_GLSLC glslc)
file(GLOB_RECURSE FLANGE_SHADER_SOURCES CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert"
  "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag"
  "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.comp"
)

if(FLANGE_SHADER_SOURCES)
  if(NOT FLANGE_GLSLC)
    message(FATAL_ERROR "Shaders encontrados em shaders/, mas 'glslc' nao foi encontrado no PATH.")
  endif()

  set(FLANGE_SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders/spv")
  file(MAKE_DIRECTORY "${FLANGE_SPV_DIR}")

  set(FLANGE_SPV_OUTPUTS "")
  foreach(shader_src IN LISTS FLANGE_SHADER_SOURCES)
    file(RELATIVE_PATH rel_path "${CMAKE_CURRENT_SOURCE_DIR}/shaders" "${shader_src}")
    set(spv_out "${FLANGE_SPV_DIR}/${rel_path}.spv")
    get_filename_component(spv_parent "${spv_out}" DIRECTORY)

    add_custom_command(
      OUTPUT "${spv_out}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${spv_parent}"
      COMMAND "${FLANGE_GLSLC}" --target-env=vulkan1.3 -O "${shader_src}" -o "${spv_out}"
      DEPENDS "${shader_src}"
      COMMENT "Compiling shader ${rel_path} -> SPIR-V"
      VERBATIM
    )
    list(APPEND FLANGE_SPV_OUTPUTS "${spv_out}")
  endforeach()

  add_custom_target(flange_shaders ALL DEPENDS ${FLANGE_SPV_OUTPUTS})
  add_dependencies(flange flange_shaders)
  target_compile_definitions(flange PRIVATE FLANGE_SPV_DIR="${FLANGE_SPV_DIR}")
endif()

if(FLANGE_BUILD_TEX)
  add_subdirectory(modules/tex)
endif()
if(FLANGE_BUILD_MEDIA)
  add_subdirectory(modules/media)
endif()

if(FLANGE_BUILD_EXAMPLES)
  foreach(ex IN ITEMS 01_window 02_quads 03_text 04_input 04_images 05_shaders 07_showcase 08_v2_features 09_borderless_csd 10_multi_window 11_backdrop_blur 12_smooth_resize 13_post_region)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/${ex}.c")
      add_executable(${ex} "examples/${ex}.c")
      target_link_libraries(${ex} PRIVATE flange::flange)
      if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${ex} PRIVATE -Wall -Wextra -Wpedantic)
      endif()

      if(FLANGE_ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${ex} PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined -fno-omit-frame-pointer>)
        target_link_options(${ex} PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined>)
      endif()
    endif()
  endforeach()
  if(TARGET 07_showcase AND UNIX AND NOT APPLE)
    target_link_libraries(07_showcase PRIVATE m)
  endif()
  if(TARGET 08_v2_features AND UNIX AND NOT APPLE)
    target_link_libraries(08_v2_features PRIVATE m)
  endif()
  if(TARGET 09_borderless_csd AND UNIX AND NOT APPLE)
    target_link_libraries(09_borderless_csd PRIVATE m)
  endif()
  if(TARGET 12_smooth_resize AND UNIX AND NOT APPLE)
    target_link_libraries(12_smooth_resize PRIVATE m)
  endif()
endif()

if(FLANGE_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden/test_smoke.c")
  enable_testing()
  add_executable(flange_smoke_test tests/golden/test_smoke.c)
  target_link_libraries(flange_smoke_test PRIVATE flange::flange)
  if(FLANGE_ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(flange_smoke_test PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined -fno-omit-frame-pointer>)
    target_link_options(flange_smoke_test PRIVATE $<$<CONFIG:Debug>:-fsanitize=address,undefined>)
  endif()
  add_test(NAME flange_smoke_test COMMAND flange_smoke_test)
endif()

include(GNUInstallDirs)

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/flange.pc.in"
  "${CMAKE_CURRENT_BINARY_DIR}/flange.pc"
  @ONLY
)

install(TARGETS flange
  EXPORT flangeTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/include/flange.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/include/flange_events.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/include/flange_layout.h"
  "${CMAKE_CURRENT_SOURCE_DIR}/include/flange_module.h"
  "${CMAKE_CURRENT_BINARY_DIR}/generated/include/flange_version.h"
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/flange.pc"
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig"
)
