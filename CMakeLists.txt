cmake_minimum_required(VERSION 3.16)

project(imagegl-plugin LANGUAGES C CXX)

# Standalone OpenGL acceleration library (ImageGL), moved out of ImageViewer.
# Consumes its own glad/glfw third-party copies. It is self-contained: no
# ImageViewLib dependency, and it defines its own pixel-format vocabulary
# (src/imageformat_internal.h) rather than sharing the application's enum.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # Match ImageViewer's static CRT so the archive can be linked into the
    # portable app without an app-local MSVCP/VCRUNTIME DLL.
    set(CMAKE_MSVC_RUNTIME_LIBRARY
        "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8 /W3)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
endif()

# --- glad ---
set(GLAD_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glad)
add_library(glad STATIC
    ${GLAD_DIR}/src/glad.c
)
target_include_directories(glad PUBLIC ${GLAD_DIR}/include)
if(MSVC)
    target_compile_options(glad PRIVATE /w)
endif()

# --- GLFW ---
set(GLFW_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glfw)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(${GLFW_DIR} ${CMAKE_CURRENT_BINARY_DIR}/glfw EXCLUDE_FROM_ALL)

# --- Shader generation ---
file(GLOB_RECURSE SHADER_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl
)

# Resolve a usable Python interpreter: "python3" is not a valid command on
# Windows (where the interpreter is usually "python"), so prefer CMake's own
# discovery and fall back to "python3" for Unix.
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    set(SHADER_PYTHON ${Python3_EXECUTABLE})
else()
    set(SHADER_PYTHON python3)
endif()

set(SHADER_STRING_HEADER ${CMAKE_CURRENT_SOURCE_DIR}/src/shaders_string.h)
set(SHADER_STRING_SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/src/shaders_string.cpp)

add_custom_command(
    OUTPUT ${SHADER_STRING_HEADER} ${SHADER_STRING_SOURCE}
    COMMAND ${SHADER_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tools/procshaders.py
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders
        ${SHADER_STRING_HEADER}
        ${SHADER_STRING_SOURCE}
    DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/tools/procshaders.py
        ${SHADER_SOURCES}
    COMMENT "Generating shader string table"
)

# --- ImageGL library ---
file(GLOB OPENGL_SRC CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/utils/*.h
)
list(REMOVE_ITEM OPENGL_SRC ${SHADER_STRING_SOURCE})
# The plugin entry point and its license gate are compiled only into the shared
# plugin target: the gate drags in the licchk single-header RSA code, which the
# plain ImageGL archive has no use for.
list(REMOVE_ITEM OPENGL_SRC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/imagegl_plugin_entry.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/license_check.cpp)

add_library(ImageGL STATIC ${OPENGL_SRC} ${SHADER_STRING_SOURCE})
target_include_directories(ImageGL PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/utils
)
target_link_libraries(ImageGL PUBLIC glad glfw)

# Platform-specific: GLFW needs these on Linux
if(UNIX)
    target_link_libraries(ImageGL PUBLIC ${CMAKE_DL_LIBS})
endif()

# --- Out-of-process plugin shared library (image-plugin-sdk ABI v2) ---
# The host loads this DLL through ivplugin-host. Point IMAGE_PLUGIN_SDK_DIR at a
# checkout of the image-plugin-sdk repository (sibling checkout by default).
set(IMAGE_PLUGIN_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../image-plugin-sdk"
    CACHE PATH "image-plugin-sdk checkout")

# Runtime license gate. On by default: every INVOKE requires a licchk-signed
# license next to the DLL (or at $IMAGEGL_LICENSE_FILE). Turn it off for local
# development builds, which compiles the whole check out of the binary.
option(IMAGEGL_LICENSE_ENFORCE
    "Require a valid licchk license before the plugin serves INVOKE calls" ON)

set(LICCHK_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/licchk)

add_library(imagegl_plugin SHARED
    src/imagegl_plugin_entry.cpp
    src/license_check.cpp
    src/licchk_bridge.c)
target_include_directories(imagegl_plugin PRIVATE
    ${IMAGE_PLUGIN_SDK_DIR}/include)
target_compile_definitions(imagegl_plugin PRIVATE IVP_PLUGIN_BUILD)
target_link_libraries(imagegl_plugin PRIVATE ImageGL glad glfw)

if(IMAGEGL_LICENSE_ENFORCE)
    target_include_directories(imagegl_plugin PRIVATE ${LICCHK_DIR})
    # third_party/licchk stays byte-identical to upstream, so the two build
    # accommodations live here instead of in the sources: the header is C++
    # incompatible and uses a GCC-only spelling, so the bridge is compiled as C
    # with __inline__ aliased, and its warnings are muted.
    if(MSVC)
        set_source_files_properties(src/licchk_bridge.c PROPERTIES
            COMPILE_DEFINITIONS "__inline__=inline"
            COMPILE_OPTIONS "/w")
    endif()
else()
    target_compile_definitions(imagegl_plugin PRIVATE IMAGEGL_LICENSE_ENFORCE=0)
endif()

if(WIN32)
    target_link_libraries(imagegl_plugin PRIVATE opengl32 gdi32 dwmapi)
elseif(UNIX)
    find_package(OpenGL REQUIRED)
    target_link_libraries(imagegl_plugin PRIVATE OpenGL::GL ${CMAKE_DL_LIBS})
endif()

set_target_properties(imagegl_plugin PROPERTIES OUTPUT_NAME "imagegl_plugin")
