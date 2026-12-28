cmake_minimum_required(VERSION 3.25)

add_library(flange_tex SHARED
  flange_tex.c
)

set_target_properties(flange_tex PROPERTIES
  C_STANDARD 17
  C_STANDARD_REQUIRED ON
  C_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON
  C_VISIBILITY_PRESET hidden
)

target_include_directories(flange_tex
  PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_BINARY_DIR}/generated/include
)

if(TARGET PkgConfig::FLANGE_TEXT)
  target_link_libraries(flange_tex PRIVATE PkgConfig::FLANGE_TEXT)
  target_compile_definitions(flange_tex PRIVATE FLANGE_HAS_HB_OT_MATH=1)
endif()

if(UNIX AND NOT APPLE)
  target_link_libraries(flange_tex PRIVATE m)
endif()

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(flange_tex PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS flange_tex
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
