cmake_minimum_required(VERSION 3.25)

add_library(flange_media SHARED
  flange_media.c
)

set_target_properties(flange_media PROPERTIES
  C_STANDARD 17
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON
  C_VISIBILITY_PRESET hidden
)

target_include_directories(flange_media
  PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_BINARY_DIR}/generated/include
)

target_link_libraries(flange_media PRIVATE SDL3::SDL3)

pkg_check_modules(FLANGE_FFMPEG QUIET IMPORTED_TARGET libavcodec libavformat libavutil)
if(FLANGE_FFMPEG_FOUND)
  target_link_libraries(flange_media PRIVATE PkgConfig::FLANGE_FFMPEG)
  target_compile_definitions(flange_media PRIVATE FLANGE_MEDIA_HAS_FFMPEG=1)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(flange_media PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS flange_media
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
