cmake_minimum_required(VERSION 3.24)
project(VoxelCharacterStudio VERSION 0.5.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(STUDIO_STANDALONE "Build the Windows workstation" ${WIN32})
include(CTest)
include(FetchContent)
set(BUILD_SHARED_LIBS OFF)
if(MSVC)
    add_compile_options(/utf-8)
endif()

macro(studio_dependency dependency repository tag digest)
    FetchContent_Declare(${dependency}
        URL https://codeload.github.com/${repository}/tar.gz/${tag}
        URL_HASH SHA256=${digest}
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(${dependency})
endmacro()

set(JSON_BuildTests OFF CACHE BOOL "")
studio_dependency(nlohmann_json nlohmann/json v3.12.0
    4B92EB0C06D10683F7447CE9406CB97CD4B453BE18D7279320F7B2F025C10187)
studio_dependency(lz4_src lz4/lz4 v1.10.0
    537512904744B35E232912055CCF8EC66D768639FF3ABE5788D90D792EC5F48B)
add_library(StudioLz4 STATIC ${lz4_src_SOURCE_DIR}/lib/lz4.c)
target_include_directories(StudioLz4 PUBLIC ${lz4_src_SOURCE_DIR}/lib)
add_library(StudioCore STATIC src/core/equipment.cpp src/core/runtime.cpp src/core/lod.cpp src/core/rig.cpp src/core/history.cpp src/core/layers.cpp src/core/sculpt.cpp src/core/assembly.cpp src/core/project.cpp src/core/vox.cpp src/core/json.cpp)
target_include_directories(StudioCore PUBLIC include)
target_link_libraries(StudioCore PRIVATE StudioLz4 nlohmann_json::nlohmann_json)
if(BUILD_TESTING)
    add_executable(StudioCoreTests tests/core_tests.cpp)
    target_link_libraries(StudioCoreTests PRIVATE StudioCore StudioLz4 nlohmann_json::nlohmann_json)
    target_compile_definitions(StudioCoreTests PRIVATE STUDIO_PRESETS="${PROJECT_SOURCE_DIR}/data/materials_palette.json")
    add_test(NAME StudioCoreTests COMMAND StudioCoreTests)
endif()

if(NOT STUDIO_STANDALONE)
    return()
endif()

set(GLFW_BUILD_DOCS OFF CACHE BOOL "")
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "")
set(GLFW_BUILD_TESTS OFF CACHE BOOL "")
set(GLFW_INSTALL OFF CACHE BOOL "")
studio_dependency(glfw glfw/glfw 3.4
    C038D34200234D071FAE9345BC455E4A8F2F544AB60150765D7704E08F3DAC01)
set(GLM_BUILD_TESTS OFF CACHE BOOL "")
studio_dependency(glm g-truc/glm 1.0.1
    9F3174561FD26904B23F0DB5E560971CBF9B3CBDA0B280F04D5C379D03BF234C)
set(FT_DISABLE_ZLIB ON CACHE BOOL "")
set(FT_DISABLE_BZIP2 ON CACHE BOOL "")
set(FT_DISABLE_PNG ON CACHE BOOL "")
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "")
set(FT_DISABLE_BROTLI ON CACHE BOOL "")
studio_dependency(freetype freetype/freetype VER-2-13-3
    BC5C898E4756D373E0D991BAB053036C5EB2AA7C0D5C67E8662DDC6DA40C4103)
if(NOT TARGET Freetype::Freetype)
    add_library(Freetype::Freetype ALIAS freetype)
endif()
set(RMLUI_SAMPLES OFF CACHE BOOL "")
set(RMLUI_BACKEND GLFW_GL3 CACHE STRING "")
studio_dependency(rmlui mikke89/RmlUi 6.3
    D977298BB6147610E5984D5DB85DDF284020D655A8713913F6982074F1DBDEDE)
if(WIN32 AND NOT Python3_EXECUTABLE)
    # Also accept the standalone interpreter bundled with Blender on art workstations.
    file(GLOB interpreters "$ENV{ProgramFiles}/Blender Foundation/Blender */*/python/bin/python.exe")
    if(interpreters)
        list(GET interpreters -1 Python3_EXECUTABLE)
    endif()
endif()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
FetchContent_Declare(glad_src
    URL https://codeload.github.com/Dav1dde/glad/tar.gz/v0.1.36
    URL_HASH SHA256=8470ED1B0E9FBE88E10C34770505C8A1DC8CCB78CADCF673331AAF5224F963D2
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE SOURCE_SUBDIR generator_only)
FetchContent_MakeAvailable(glad_src)
set(gl_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_custom_command(OUTPUT "${gl_dir}/src/glad.c" "${gl_dir}/include/glad/glad.h"
    COMMAND "${Python3_EXECUTABLE}" -m glad --generator c --profile core --api gl=4.6
        --reproducible --extensions "" --out-path "${gl_dir}"
    WORKING_DIRECTORY "${glad_src_SOURCE_DIR}" VERBATIM)
add_library(glad STATIC "${gl_dir}/src/glad.c")
target_include_directories(glad PUBLIC "${gl_dir}/include")

add_library(StudioBackend STATIC
    ${rmlui_SOURCE_DIR}/Backends/RmlUi_Platform_GLFW.cpp
    ${rmlui_SOURCE_DIR}/Backends/RmlUi_Renderer_GL3.cpp)
target_include_directories(StudioBackend PUBLIC ${rmlui_SOURCE_DIR}/Backends)
target_compile_definitions(StudioBackend PRIVATE RMLUI_GL3_CUSTOM_LOADER="glad/glad.h" GLFW_INCLUDE_NONE)
target_link_libraries(StudioBackend PUBLIC RmlUi::Core glfw glad)
if(MSVC)
    target_compile_options(rmlui_core PRIVATE /MP6)
endif()

add_library(StudioViewport STATIC src/viewport.cpp)
target_link_libraries(StudioViewport PUBLIC StudioCore PRIVATE glm::glm-header-only glad)
add_library(StudioUI STATIC src/ui.cpp)
target_link_libraries(StudioUI PUBLIC StudioCore RmlUi::Core)
add_executable(StandaloneHost WIN32 src/main.cpp src/windows.cpp)
target_compile_definitions(StandaloneHost PRIVATE GLFW_INCLUDE_NONE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_link_libraries(StandaloneHost PRIVATE StudioViewport StudioUI StudioBackend
    comdlg32 comctl32 windowscodecs ole32 shell32)
set_target_properties(StandaloneHost PROPERTIES OUTPUT_NAME VoxelCharacterStudio
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
add_custom_target(StudioAssets
    COMMAND ${CMAKE_COMMAND} "-Ddest=${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/presets"
        "-Dlocal=${CMAKE_CURRENT_BINARY_DIR}/local-presets" -P "${PROJECT_SOURCE_DIR}/cmake/PackageHeroes.cmake"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/data"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${PROJECT_SOURCE_DIR}/data/materials_palette.json" "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/data/"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/ui" "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/ui"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/shaders" "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/shaders")
add_dependencies(StandaloneHost StudioAssets)
