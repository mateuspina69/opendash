# The app's dependencies outside Windows, where vcpkg is not assumed: NVRHI (its Vulkan backend; it fetches the
# Vulkan-Headers itself), Dear ImGui with its SDL3 backend, DirectXMath, stb, xxHash and NanoSVG are fetched at pinned
# versions and compiled in; SDL3 and DXC (directx-shader-compiler) come from the system's packages.
include(FetchContent)

# The release package (tools/linux/release.sh): SDL3 compiled in too (it loads the desktop's libraries at run time), and
# the C++ runtime linked in, so the exe asks the system only for glibc and the Vulkan loader
option(OD_PORTABLE "an exe that runs on other distributions: SDL3 and the C++ runtime linked in" OFF)
if(OD_PORTABLE)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_DEPS_SHARED ON CACHE BOOL "" FORCE)
    FetchContent_Declare(sdl3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.22
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL)
    FetchContent_MakeAvailable(sdl3)
else()
    find_package(SDL3 CONFIG REQUIRED)
endif()

set(NVRHI_WITH_VULKAN ON CACHE BOOL "" FORCE)
set(NVRHI_WITH_VALIDATION ON CACHE BOOL "" FORCE)
set(NVRHI_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(nvrhi
    GIT_REPOSITORY https://github.com/NVIDIA-RTX/NVRHI.git
    GIT_TAG 6b96fb03e07539f08327aea76c56d55f1de9d906
    GIT_SHALLOW FALSE
    EXCLUDE_FROM_ALL)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.92.9b
    GIT_SHALLOW TRUE)
FetchContent_Declare(directxmath
    GIT_REPOSITORY https://github.com/microsoft/DirectXMath.git
    GIT_TAG may2026
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR none) # header only: its own CMake project is not needed
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 2c980bb59875b0d32144a71867fbdebb2f77cd20
    SOURCE_SUBDIR none)
FetchContent_Declare(xxhash
    GIT_REPOSITORY https://github.com/Cyan4973/xxHash.git
    GIT_TAG v0.8.4
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR none) # header only: its own CMake project is not needed
FetchContent_Declare(nanosvg
    GIT_REPOSITORY https://github.com/memononen/nanosvg.git
    GIT_TAG 239e102ec2c691f2902e20ace2ed36ee4a35cfe6
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(nvrhi imgui directxmath stb xxhash nanosvg)
set(Stb_INCLUDE_DIR ${stb_SOURCE_DIR})
set(XXHASH_INCLUDE_DIR ${xxhash_SOURCE_DIR})

# NanoSVG is headers with their implementation behind a macro: one source file each. The code includes
# <nanosvg/nanosvg.h>, as vcpkg lays it out: the headers go into a folder of that name
file(COPY ${nanosvg_SOURCE_DIR}/src/nanosvg.h ${nanosvg_SOURCE_DIR}/src/nanosvgrast.h
     DESTINATION ${CMAKE_BINARY_DIR}/generated/nanosvg)
foreach(part nanosvg nanosvgrast)
    string(TOUPPER ${part} od_macro)
    file(CONFIGURE OUTPUT ${CMAKE_BINARY_DIR}/generated/${part}.cpp @ONLY CONTENT
"#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define @od_macro@_IMPLEMENTATION
#include <nanosvg/nanosvg.h>
#include <nanosvg/@part@.h>
")
    add_library(od_${part} STATIC ${CMAKE_BINARY_DIR}/generated/${part}.cpp)
    target_include_directories(od_${part} PUBLIC ${CMAKE_BINARY_DIR}/generated)
    add_library(NanoSVG::${part} ALIAS od_${part})
endforeach()

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3)
add_library(imgui::imgui ALIAS imgui)

# DirectXMath outside Windows needs sal.h: the annotations it uses, empty (cmake/sal/sal.h)
add_library(od_directxmath INTERFACE)
target_include_directories(od_directxmath INTERFACE ${directxmath_SOURCE_DIR}/Inc ${CMAKE_CURRENT_LIST_DIR}/sal)

find_library(OD_VULKAN_LOADER NAMES vulkan libvulkan.so.1 REQUIRED DOC "the Vulkan loader (vulkan-icd-loader)")
