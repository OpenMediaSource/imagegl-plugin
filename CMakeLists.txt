cmake_minimum_required(VERSION 3.16)

project(imagegl-plugin VERSION 1.1.0 LANGUAGES C CXX)

# Standalone OpenGL acceleration library (ImageGL), moved out of ImageViewer.
# glad, GLFW, licchk and image-plugin-sdk are git submodules (see .gitmodules and
# third_party/README.md). image-plugin-sdk publishes the ImageGL stage API and
# the plugin ABI, so this repository implements the declarations instead of
# carrying a copy of them; licchk keeps its upstream configuration block and the
# plugin's license magic and public key are spliced in at configure time. The
# library is self-contained: no ImageViewLib dependency, and it defines its own
# pixel-format vocabulary (ImageGL::PixelFormat, from the SDK) rather than
# sharing the application's enum.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The plugin shared library links the static ImageGL, glad and glfw archives.
if(UNIX)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

if(MSVC)
    # Match ImageViewer's static CRT so the archive can be linked into the
    # portable app without an app-local MSVCP/VCRUNTIME DLL.
    set(CMAKE_MSVC_RUNTIME_LIBRARY
        "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_options(/utf-8 /W3)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
endif()

if(APPLE)
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING
            "Minimum macOS version for ImageGL plugin builds" FORCE)
    endif()
    # OpenGL is deprecated on macOS but still functional; keep build logs
    # focused on real diagnostics.
    add_compile_definitions(GL_SILENCE_DEPRECATION)
endif()

# --- Third-party submodules ---
# glfw, glad and licchk are git submodules. When they were never fetched the
# directory exists but is empty, and the failure would surface later as an
# empty add_subdirectory() or a missing header, so check for a marker file and
# name the command that fixes it.
set(IMAGEGL_THIRD_PARTY ${CMAKE_CURRENT_SOURCE_DIR}/third_party)

macro(imagegl_require_submodule name marker)
    if(NOT EXISTS "${IMAGEGL_THIRD_PARTY}/${name}/${marker}")
        message(FATAL_ERROR
            "third_party/${name} is empty: it is a git submodule that was not checked out.\n"
            "Run: git submodule update --init --recursive")
    endif()
endmacro()

# --- glad ---
imagegl_require_submodule(glad src/glad.c)
set(GLAD_DIR ${IMAGEGL_THIRD_PARTY}/glad)
add_library(glad STATIC
    ${GLAD_DIR}/src/glad.c
)
target_include_directories(glad PUBLIC ${GLAD_DIR}/include)
if(MSVC)
    target_compile_options(glad PRIVATE /w)
endif()

# --- GLFW ---
imagegl_require_submodule(glfw CMakeLists.txt)
set(GLFW_DIR ${IMAGEGL_THIRD_PARTY}/glfw)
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
target_link_libraries(ImageGL PUBLIC glad glfw ImagePluginSdk)

# Platform-specific: GLFW needs these on Linux
if(UNIX)
    target_link_libraries(ImageGL PUBLIC ${CMAKE_DL_LIBS})
endif()

# --- Out-of-process plugin shared library (ImagePluginSDK 1.1.0, ABI v1) ---
# The host loads this DLL through ivplugin-host. image-plugin-sdk is a submodule
# and is also the single declaration site for the ImageGL stage API, so it is
# consumed as a subdirectory: linking its INTERFACE target is what puts
# <imagegl/...> and <imageplugin/...> on the include path.
imagegl_require_submodule(image-plugin-sdk include/imageplugin/plugin.h)
add_subdirectory(${IMAGEGL_THIRD_PARTY}/image-plugin-sdk
    ${CMAKE_CURRENT_BINARY_DIR}/image-plugin-sdk EXCLUDE_FROM_ALL)

# Runtime license gate. On by default: every INVOKE requires a licchk-signed
# license next to the DLL (or at $IMAGEGL_LICENSE_FILE). Turn it off for local
# development builds, which compiles the whole check out of the binary.
option(IMAGEGL_LICENSE_ENFORCE
    "Require a valid licchk license before the plugin serves INVOKE calls" ON)

set(LICCHK_DIR ${IMAGEGL_THIRD_PARTY}/licchk)
# The submodule keeps the upstream placeholder configuration (empty LICMAGIC and
# an all-zero key). The plugin's own magic and public key live in
# license/licchk_key.inc and are spliced into a copy of the header under the
# build tree, so upgrading licchk never touches that material.
set(LICCHK_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/licchk)

# licchk_bridge.c is the only translation unit that needs the generated licchk
# header, so it is compiled only when the gate is on: with the gate off the
# plugin builds without licchk at all.
set(LICCHK_SOURCES)
if(IMAGEGL_LICENSE_ENFORCE)
    set(LICCHK_SOURCES src/licchk_bridge.c)
endif()

# perf_registry.cpp is the plugin-side half of IVP_OP_QUERY_PERF: it times
# invoke(), keeps the aggregates and serializes snapshots. It is GL-free on
# purpose so the same file can be unit tested headlessly below.
add_library(imagegl_plugin SHARED
    src/imagegl_plugin_entry.cpp
    src/license_check.cpp
    src/perf_registry.cpp
    ${LICCHK_SOURCES})
target_compile_definitions(imagegl_plugin PRIVATE IVP_PLUGIN_BUILD)
target_link_libraries(imagegl_plugin PRIVATE ImageGL glad glfw)

if(IMAGEGL_LICENSE_ENFORCE)
    imagegl_require_submodule(licchk licchk.h)
    add_custom_command(
        OUTPUT ${LICCHK_GEN_DIR}/licchk.h
        COMMAND ${CMAKE_COMMAND} -E make_directory ${LICCHK_GEN_DIR}
        COMMAND ${SHADER_PYTHON} ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_licchk_header.py
            ${LICCHK_DIR}/licchk.h
            ${CMAKE_CURRENT_SOURCE_DIR}/license/licchk_key.inc
            ${LICCHK_GEN_DIR}/licchk.h
        DEPENDS
            ${LICCHK_DIR}/licchk.h
            ${CMAKE_CURRENT_SOURCE_DIR}/license/licchk_key.inc
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_licchk_header.py
        COMMENT "Generating the configured licchk header"
    )
    add_custom_target(licchk_header DEPENDS ${LICCHK_GEN_DIR}/licchk.h)
    add_dependencies(imagegl_plugin licchk_header)
    target_include_directories(imagegl_plugin PRIVATE ${LICCHK_GEN_DIR})
    # The two build accommodations live here instead of in the sources: the
    # header is C++ incompatible and uses a GCC-only spelling, so the bridge is
    # compiled as C with __inline__ aliased, and its warnings are muted.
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

# --- Headless unit tests ----------------------------------------------------
# Off by default: CI builds the plugin binary only. The perf registry test needs
# neither GL nor a context, which is the point of keeping it separate.
option(IMAGEGL_BUILD_TESTS "Build headless unit tests" OFF)
if(IMAGEGL_BUILD_TESTS)
    enable_testing()
    add_executable(imagegl_perf_registry_test
        tests/perf_registry_test.cpp
        src/perf_registry.cpp)
    target_include_directories(imagegl_perf_registry_test PRIVATE src)
    target_link_libraries(imagegl_perf_registry_test PRIVATE ImagePluginSdk)
    add_test(NAME imagegl_perf_registry_test COMMAND imagegl_perf_registry_test)
endif()

# Release builds ship a signed license next to the DLL. The signing key is NOT
# in this repository: maintainers host it in the private vault repo
# (OpenMediaSource/license-officer) and point IMAGEGL_LICENSE_KEY at it.
# Without the key the signing step is skipped and the build stays reproducible
# for everyone else. The scratch copy of the key lives only for the duration of
# the signing command.
set(IMAGEGL_LICENSE_KEY
    ""
    CACHE FILEPATH "Private key that signs the bundled Release license (maintainer-provided)")
if(WIN32)
    set(_imagegl_licchk_default "${CMAKE_CURRENT_SOURCE_DIR}/out/licchk.exe")
else()
    set(_imagegl_licchk_default "${CMAKE_CURRENT_SOURCE_DIR}/out/licchk")
endif()
set(IMAGEGL_LICCHK_EXE
    "${_imagegl_licchk_default}"
    CACHE FILEPATH "Host-architecture licchk CLI used to sign the bundled Release license")
set(IMAGEGL_LICENSE_PRODUCT
    "imagegl-plugin"
    CACHE STRING "Product tag the bundled Release license carries")
set(IMAGEGL_LICENSE_LICENSEE
    "ImageGL Release"
    CACHE STRING "Licensee recorded in the bundled Release license")
set(IMAGEGL_LICENSE_EXPIRES
    ""
    CACHE STRING "Optional YYYY-MM-DD expiry for a term Release license (empty signs a perpetual license)")
if(IMAGEGL_LICENSE_ENFORCE)
    add_custom_command(TARGET imagegl_plugin POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DCFG=$<CONFIG>"
            "-DKEY_FILE=${IMAGEGL_LICENSE_KEY}"
            "-DLICCHK_EXE=${IMAGEGL_LICCHK_EXE}"
            "-DDEST_DIR=$<TARGET_FILE_DIR:imagegl_plugin>"
            "-DPRODUCT=${IMAGEGL_LICENSE_PRODUCT}"
            "-DLICENSEE=${IMAGEGL_LICENSE_LICENSEE}"
            "-DEXPIRES=${IMAGEGL_LICENSE_EXPIRES}"
            "-DVERSION=${PROJECT_VERSION}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/sign_release_license.cmake"
        COMMENT "Signing the Release license"
        VERBATIM)
endif()

# Additionally bundle any licenses signed for customers from IMAGEGL_LICENSE_DIR
# (default license/issued). This runs after the default license, so a customer
# license named imagegl_plugin.lic replaces the bundled one. The private key is
# never copied: only *.lic files from that directory are considered.
set(IMAGEGL_LICENSE_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/license/issued"
    CACHE PATH "Directory containing signed .lic files to copy into Release output")
if(IMAGEGL_LICENSE_DIR)
    get_filename_component(_imagegl_license_dir_abs "${IMAGEGL_LICENSE_DIR}" ABSOLUTE)
    add_custom_command(TARGET imagegl_plugin POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DCFG=$<CONFIG>"
            "-DSRC_DIR=${_imagegl_license_dir_abs}"
            "-DDEST_DIR=$<TARGET_FILE_DIR:imagegl_plugin>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tools/bundle_release_licenses.cmake"
        COMMENT "Copying signed licenses into Release output"
        VERBATIM)
endif()

# ---- Standalone release bundle ----
# The plugin is published from this repository alone; ImageViewer's portable
# packages deliberately carry neither the plugin shared library nor its license,
# so nothing here depends on the app repository and nothing from here ends up
# in it.
#
# The bundle uses the legacy layout (<app>/plugins/imagegl/...) and carries an
# inactive plugins.conf.example. Without a manifest the host discovers the
# legacy layout directly; if ImageViewer already has plugins/plugins.conf, the
# user merges [imagegl] instead of overwriting the manifest. Build with
# --config Release: Debug builds do not sign a license and the packaging step
# then fails on purpose when the license gate is compiled in.
if(WIN32)
    set(IMAGEGL_PACKAGE_PLATFORM "windows")
    if(CMAKE_GENERATOR_PLATFORM MATCHES "ARM64")
        set(IMAGEGL_PACKAGE_ARCH "win-arm64")
    else()
        set(IMAGEGL_PACKAGE_ARCH "win-x64")
    endif()
elseif(APPLE)
    set(IMAGEGL_PACKAGE_PLATFORM "macos")
    if(CMAKE_OSX_ARCHITECTURES)
        list(LENGTH CMAKE_OSX_ARCHITECTURES IMAGEGL_OSX_ARCH_COUNT)
        if(IMAGEGL_OSX_ARCH_COUNT GREATER 1)
            message(FATAL_ERROR
                "macOS packaging supports one architecture at a time: build "
                "arm64 and x86_64 separately instead of "
                "CMAKE_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}")
        endif()
        set(IMAGEGL_OSX_ARCH "${CMAKE_OSX_ARCHITECTURES}")
    else()
        set(IMAGEGL_OSX_ARCH "${CMAKE_SYSTEM_PROCESSOR}")
    endif()
    string(TOLOWER "${IMAGEGL_OSX_ARCH}" IMAGEGL_OSX_ARCH_LOWER)
    if(IMAGEGL_OSX_ARCH_LOWER MATCHES "^(arm64|aarch64)$")
        set(IMAGEGL_PACKAGE_ARCH "macos-arm64")
    elseif(IMAGEGL_OSX_ARCH_LOWER MATCHES "^(x86_64|amd64)$")
        set(IMAGEGL_PACKAGE_ARCH "macos-x64")
    else()
        message(FATAL_ERROR
            "Unsupported macOS architecture for packaging: ${IMAGEGL_OSX_ARCH}")
    endif()
else()
    set(IMAGEGL_PACKAGE_PLATFORM "linux")
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|ARM64)$")
        set(IMAGEGL_PACKAGE_ARCH "linux-arm64")
    else()
        set(IMAGEGL_PACKAGE_ARCH "linux-x64")
    endif()
endif()
set(IMAGEGL_PACKAGE_NAME "imagegl-plugin-${IMAGEGL_PACKAGE_ARCH}-${PROJECT_VERSION}")

add_custom_target(package_imagegl_plugin
    COMMAND ${CMAKE_COMMAND}
        "-DPLUGIN_DLL=$<TARGET_FILE:imagegl_plugin>"
        "-DPLUGIN_FILE_NAME=$<TARGET_FILE_NAME:imagegl_plugin>"
        "-DPLATFORM=${IMAGEGL_PACKAGE_PLATFORM}"
        "-DOUTPUT_ROOT=${CMAKE_BINARY_DIR}/dist"
        "-DPACKAGE_NAME=${IMAGEGL_PACKAGE_NAME}"
        "-DVERSION=${PROJECT_VERSION}"
        "-DLICENSE_ENFORCE=$<BOOL:${IMAGEGL_LICENSE_ENFORCE}>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/package.cmake"
    DEPENDS imagegl_plugin
    COMMENT "Package the imagegl plugin release bundle"
    VERBATIM)
