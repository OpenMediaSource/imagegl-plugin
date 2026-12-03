cmake_minimum_required(VERSION 3.16)

project(imagegl-plugin LANGUAGES CXX)

# Standalone OpenGL acceleration library (ImageGL), moved out of ImageViewer.
# Consumes its own glad/glfw third-party copies and a small vendored slice of
# ImageViewLib core (imageformat / imagecolormatrix / perfstat / log).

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
)
list(REMOVE_ITEM OPENGL_SRC ${SHADER_STRING_SOURCE})

# Vendored ImageViewLib core slice must be compiled into ImageGL so the archive
# is self-contained (no ImageViewLib link required by consumers).
file(GLOB IMAGECORE_SRC CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imagecore/*.cpp
)

add_library(ImageGL STATIC ${OPENGL_SRC} ${IMAGECORE_SRC} ${SHADER_STRING_SOURCE})
target_include_directories(ImageGL PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imagecore
)
target_link_libraries(ImageGL PUBLIC glad glfw)

# Platform-specific: GLFW needs these on Linux
if(UNIX)
    target_link_libraries(ImageGL PUBLIC ${CMAKE_DL_LIBS})
endif()
