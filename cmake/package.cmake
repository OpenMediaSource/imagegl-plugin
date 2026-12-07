# Assemble the standalone imagegl-plugin release bundle.
#
# The plugin ships from this repository only: ImageViewer's portable package
# deliberately carries neither imagegl_plugin.dll nor its license. This bundle
# therefore holds both, already in the layout the host looks for
# (<app>/plugins/imagegl/...), so it can be unpacked straight over an
# ImageViewer installation.
#
# Script-mode entry point of the `package_imagegl_plugin` target.
#
# Inputs:
#   PLUGIN_DLL       built imagegl_plugin.dll (required)
#   VERSION          plugin version, used in the bundle name and README
#   OUTPUT_ROOT      dist directory (default: <cwd>/dist)
#   PACKAGE_NAME     bundle folder / archive stem (default imagegl-plugin-<version>)
#   PACKAGE_FORMAT   zip | gnutar (default: zip on Windows, gnutar elsewhere)
#   LICENSE_ENFORCE  1 when the build compiles the license gate, so the bundle
#                    must contain a license

if(NOT DEFINED PLUGIN_DLL)
    message(FATAL_ERROR "PLUGIN_DLL is required")
endif()
if(NOT EXISTS "${PLUGIN_DLL}")
    message(FATAL_ERROR "PLUGIN_DLL does not exist: ${PLUGIN_DLL}")
endif()

if(NOT DEFINED VERSION)
    set(VERSION "0.0.0")
endif()
if(NOT DEFINED OUTPUT_ROOT)
    set(OUTPUT_ROOT "${CMAKE_CURRENT_BINARY_DIR}/dist")
endif()
if(NOT DEFINED PACKAGE_NAME)
    set(PACKAGE_NAME "imagegl-plugin-${VERSION}")
endif()
if(NOT DEFINED PACKAGE_FORMAT)
    if(WIN32)
        set(PACKAGE_FORMAT "zip")
    else()
        set(PACKAGE_FORMAT "gnutar")
    endif()
endif()

if(PACKAGE_FORMAT STREQUAL "zip")
    set(PACKAGE_FILE "${OUTPUT_ROOT}/${PACKAGE_NAME}.zip")
    set(PACKAGE_CREATE_FLAGS "cf")
elseif(PACKAGE_FORMAT STREQUAL "gnutar")
    set(PACKAGE_FILE "${OUTPUT_ROOT}/${PACKAGE_NAME}.tar.gz")
    set(PACKAGE_CREATE_FLAGS "czf")
else()
    message(FATAL_ERROR "Unsupported PACKAGE_FORMAT: ${PACKAGE_FORMAT}")
endif()

set(PACKAGE_DIR "${OUTPUT_ROOT}/${PACKAGE_NAME}")
set(PLUGIN_SUBDIR "plugins/imagegl")

file(REMOVE_RECURSE "${PACKAGE_DIR}")
file(MAKE_DIRECTORY "${PACKAGE_DIR}/${PLUGIN_SUBDIR}")

# ---- Plugin DLL (the fixed file name the host loads) ----
file(COPY "${PLUGIN_DLL}" DESTINATION "${PACKAGE_DIR}/${PLUGIN_SUBDIR}")
get_filename_component(PLUGIN_DLL_NAME "${PLUGIN_DLL}" NAME)
if(NOT PLUGIN_DLL_NAME STREQUAL "imagegl_plugin.dll")
    file(RENAME "${PACKAGE_DIR}/${PLUGIN_SUBDIR}/${PLUGIN_DLL_NAME}"
                "${PACKAGE_DIR}/${PLUGIN_SUBDIR}/imagegl_plugin.dll")
endif()
message(STATUS "Packaged plugin DLL: ${PLUGIN_DLL}")

# ---- License ----
# The Release POST_BUILD step signs imagegl_plugin.lic into the DLL directory,
# so the bundle picks it up from there. license.lic is the same bytes under a
# package-facing name and stays a build-directory artifact: the plugin only ever
# loads imagegl_plugin.lic, and one license file per bundle is enough.
get_filename_component(PLUGIN_BIN_DIR "${PLUGIN_DLL}" DIRECTORY)
set(PLUGIN_LIC "${PLUGIN_BIN_DIR}/imagegl_plugin.lic")
if(EXISTS "${PLUGIN_LIC}")
    file(COPY "${PLUGIN_LIC}" DESTINATION "${PACKAGE_DIR}/${PLUGIN_SUBDIR}")
    message(STATUS "Packaged license: ${PLUGIN_LIC}")
elseif(LICENSE_ENFORCE)
    message(FATAL_ERROR
        "Missing ${PLUGIN_LIC}: this build compiles the license gate, so a bundle "
        "without a license would refuse every INVOKE on a clean machine.\n"
        "Build with --config Release and make sure IMAGEGL_LICENSE_KEY and "
        "IMAGEGL_LICCHK_EXE point at real files (see docs/license-issuance.md).")
else()
    message(STATUS "License gate disabled - packaging without a license file")
endif()

# ---- Bundle README ----
# Generated rather than copied from README.md: the repository readme covers
# building from source and how the release signing key is managed, which is not
# for the hands of whoever unpacks this bundle.
set(BUNDLE_README [[
imagegl-plugin %VERSION%
========================================

ImageViewer 的 GPU 加速插件（进程外插件，SDK 1.0.0 / wire v1 / ABI v1）。

安装
----
把本包里的 plugins/ 目录整个复制到 ImageViewer 安装目录（与 ImageViewerApp.exe
同级），或者直接把整个压缩包解压进 ImageViewer 安装目录（宿主会在
<exe>/<包目录>/plugins/imagegl/ 下查找）：

  ImageViewer/
    ImageViewerApp.exe
    ivplugin-host.exe              <- ImageViewer 绿色包自带，不要替换
    plugins/imagegl/imagegl_plugin.dll
    plugins/imagegl/imagegl_plugin.lic

宿主按 <exe>/plugins/imagegl/imagegl_plugin.dll 查找插件，也接受环境变量覆盖：
IMAGEVIEWER_PLUGIN_DLL 直接指向 DLL，IMAGEVIEWER_PLUGIN_DIR 指向插件目录。

许可证
------
插件在每次 INVOKE 前校验 DLL 同目录的 imagegl_plugin.lic（或用 IMAGEGL_LICENSE_FILE
指定路径）。缺许可证时调用会退化为 CPU 路径，不会崩溃。本包许可证的正文标签为
product=imagegl-plugin、version=%VERSION%。

排查
----
- 日志出现 "image plugin not found"：插件不在 plugins/imagegl/ 下，或路径被环境变量
  指到了别处。
- 日志出现 "ivplugin-host not found"：ImageViewer 目录里缺沙箱宿主，用完整绿色包。
- 日志出现 "exports no ivPluginGetApiV1 (SDK 1.0.0 contract)"：插件与本 ImageViewer
  的 SDK 契约不匹配，换配套版本的包。

本包不含私钥、签名工具与任何构建中间产物。
]])
string(REPLACE "%VERSION%" "${VERSION}" BUNDLE_README "${BUNDLE_README}")
file(WRITE "${PACKAGE_DIR}/README.txt" "${BUNDLE_README}")

# ---- Integrity manifest ----
set(SHA256_SUMS "")
file(SHA256 "${PACKAGE_DIR}/${PLUGIN_SUBDIR}/imagegl_plugin.dll" DLL_SHA256)
string(APPEND SHA256_SUMS "${DLL_SHA256}  ${PLUGIN_SUBDIR}/imagegl_plugin.dll\n")
if(EXISTS "${PACKAGE_DIR}/${PLUGIN_SUBDIR}/imagegl_plugin.lic")
    file(SHA256 "${PACKAGE_DIR}/${PLUGIN_SUBDIR}/imagegl_plugin.lic" LIC_SHA256)
    string(APPEND SHA256_SUMS "${LIC_SHA256}  ${PLUGIN_SUBDIR}/imagegl_plugin.lic\n")
endif()
file(WRITE "${PACKAGE_DIR}/SHA256SUMS.txt" "${SHA256_SUMS}")

# ---- Release gate: signing material must never travel with the bundle ----
file(GLOB_RECURSE FORBIDDEN_FILES
    "${PACKAGE_DIR}/*.key"
    "${PACKAGE_DIR}/*.lib"
    "${PACKAGE_DIR}/*.exp"
    "${PACKAGE_DIR}/*.pdb"
    "${PACKAGE_DIR}/licchk*")
if(FORBIDDEN_FILES)
    message(FATAL_ERROR
        "Release bundle contains private key or build intermediates: ${FORBIDDEN_FILES}")
endif()

file(REMOVE "${PACKAGE_FILE}")
execute_process(
    COMMAND ${CMAKE_COMMAND} -E tar ${PACKAGE_CREATE_FLAGS} "${PACKAGE_FILE}" --format=${PACKAGE_FORMAT} "${PACKAGE_NAME}"
    WORKING_DIRECTORY "${OUTPUT_ROOT}"
    RESULT_VARIABLE PACKAGE_RESULT
)
if(NOT PACKAGE_RESULT EQUAL 0)
    message(FATAL_ERROR "Failed to create plugin release bundle: ${PACKAGE_FILE}")
endif()

message(STATUS "Plugin release bundle created: ${PACKAGE_FILE}")