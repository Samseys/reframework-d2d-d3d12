cmake_minimum_required(VERSION 3.25)
project(reframework-d2d-d3d12)

# Static CRT, so the plugin needs no runtime DLLs.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include (cmake/CPM.cmake)

CPMAddPackage("gh:nemtrif/utfcpp@4.0.5")
CPMAddPackage("gh:ThePhD/sol2@3.5.0")
CPMAddPackage(
    NAME lua
    GITHUB_REPOSITORY lua/lua
    VERSION 5.4.3
    DOWNLOAD_ONLY YES
)

if (lua_ADDED)
    FILE(GLOB lua_sources ${lua_SOURCE_DIR}/*.c)
    list(REMOVE_ITEM lua_sources "${lua_SOURCE_DIR}/lua.c" "${lua_SOURCE_DIR}/luac.c" "${lua_SOURCE_DIR}/onelua.c")
    add_library(lua STATIC ${lua_sources})

    target_include_directories(lua
        PUBLIC
        $<BUILD_INTERFACE:${lua_SOURCE_DIR}>
    )
endif()


add_library(reframework-d2d SHARED
    src/Factories.cpp
    src/Plugin.cpp
    src/d3d12/D3D12CommandContext.cpp
    src/d3d12/D3D12Renderer.cpp
    src/d3d12/GpuTextures.cpp
    src/draw/CpuTexture.cpp
    src/draw/D2DImage.cpp
    src/draw/D2DPainter.cpp
    src/draw/DrawList.cpp
    src/draw/Mesh.cpp
    src/draw/Tessellator.cpp
    src/text/D2DFont.cpp
    src/text/FontFallback.cpp
    src/text/GlyphCache.cpp
    src/text/ShapedText.cpp
)
target_include_directories(reframework-d2d PRIVATE 
    src
    deps/reframework/include
)
target_compile_features(reframework-d2d PRIVATE cxx_std_20)
target_link_libraries(reframework-d2d PRIVATE utf8cpp sol2::sol2 lua dwrite d3d12 dxgi d3dcompiler dxguid windowscodecs)
target_compile_definitions(reframework-d2d PRIVATE NOMINMAX)

# Measures src/text/WindowsTables.hpp on Windows; see tools/windows_tables/README.md.
add_executable(windows_tables EXCLUDE_FROM_ALL tools/windows_tables/windows_tables.cpp)
target_compile_features(windows_tables PRIVATE cxx_std_20)
target_compile_definitions(windows_tables PRIVATE NOMINMAX UNICODE)
target_link_libraries(windows_tables PRIVATE dwrite icu advapi32)

install(
    TARGETS reframework-d2d
    DESTINATION bin
    COMPONENT reframework-d2d
)
