# Assemble the standalone imagegl-plugin release bundle.
#
# The plugin ships from this repository only: ImageViewer's portable packages
# deliberately carry neither the plugin shared library nor its license. This
# bundle therefore holds both in the legacy layout <app>/plugins/imagegl/, plus
# an inactive plugins.conf.example. It never ships an active
# plugins/plugins.conf: when the app already has a manifest, unpacking must not
# replace it, and the user merges the example's [imagegl] entry instead.
#
# Script-mode entry point of the `package_imagegl_plugin` target.
#
# Inputs:
#   PLUGIN_DLL       built plugin shared library (required)
#   PLUGIN_FILE_NAME built file name; must match the target platform's loader name
#   PLATFORM         windows | linux | macos (default: inferred from the host)
#   VERSION          plugin version, used in the bundle name and README
#   OUTPUT_ROOT      dist directory (default: <cwd>/dist)
#   PACKAGE_NAME     bundle folder / archive stem (default imagegl-plugin-<version>)
#   PACKAGE_FORMAT   zip | gnutar (default: zip for Windows and macOS, gnutar
#                    otherwise)
#   LICENSE_ENFORCE  1 when the build compiles the license gate, so the bundle
#                    must contain a license

if(NOT DEFINED PLUGIN_DLL)
    message(FATAL_ERROR "PLUGIN_DLL is required")
endif()
if(NOT EXISTS "${PLUGIN_DLL}")
    message(FATAL_ERROR "PLUGIN_DLL does not exist: ${PLUGIN_DLL}")
endif()

if(NOT DEFINED PLATFORM)
    if(WIN32)
        set(PLATFORM "windows")
    elseif(APPLE)
        set(PLATFORM "macos")
    else()
        set(PLATFORM "linux")
    endif()
endif()
if(PLATFORM STREQUAL "windows")
    set(EXPECTED_PLUGIN_NAME "imagegl_plugin.dll")
    set(SANDBOX_FILE_NAME "ivplugin-host.exe")
elseif(PLATFORM STREQUAL "linux")
    set(EXPECTED_PLUGIN_NAME "libimagegl_plugin.so")
    set(SANDBOX_FILE_NAME "ivplugin-host")
elseif(PLATFORM STREQUAL "macos")
    set(EXPECTED_PLUGIN_NAME "libimagegl_plugin.dylib")
    set(SANDBOX_FILE_NAME "ivplugin-host")
else()
    message(FATAL_ERROR "Unsupported PLATFORM: ${PLATFORM}")
endif()

get_filename_component(ACTUAL_PLUGIN_NAME "${PLUGIN_DLL}" NAME)
if(NOT DEFINED PLUGIN_FILE_NAME)
    set(PLUGIN_FILE_NAME "${ACTUAL_PLUGIN_NAME}")
endif()
if(NOT ACTUAL_PLUGIN_NAME STREQUAL PLUGIN_FILE_NAME)
    message(FATAL_ERROR
        "PLUGIN_FILE_NAME (${PLUGIN_FILE_NAME}) does not match the built file "
        "(${ACTUAL_PLUGIN_NAME})")
endif()
if(NOT PLUGIN_FILE_NAME STREQUAL EXPECTED_PLUGIN_NAME)
    message(FATAL_ERROR
        "Plugin built for ${PLATFORM} is named ${PLUGIN_FILE_NAME}; "
        "the host loads ${EXPECTED_PLUGIN_NAME}")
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
    if(PLATFORM STREQUAL "linux")
        set(PACKAGE_FORMAT "gnutar")
    else()
        set(PACKAGE_FORMAT "zip")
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
set(PACKAGED_PLUGIN_NAME "${PLUGIN_FILE_NAME}")
set(PACKAGED_PLUGIN_REL "${PLUGIN_SUBDIR}/${PACKAGED_PLUGIN_NAME}")

file(REMOVE_RECURSE "${PACKAGE_DIR}")
file(MAKE_DIRECTORY "${PACKAGE_DIR}/${PLUGIN_SUBDIR}")

# ---- Plugin shared library (the fixed file name the host loads) ----
file(COPY "${PLUGIN_DLL}" DESTINATION "${PACKAGE_DIR}/${PLUGIN_SUBDIR}")
message(STATUS "Packaged plugin: ${PLUGIN_DLL}")

if(PLATFORM STREQUAL "macos")
    # Ad-hoc signature is enough for the plugin loaded by ImageViewer's own
    # ad-hoc signed/ad-hoc hardened-runtime host; preserve no stale signature
    # from the build directory and verify the exact copy that gets archived.
    find_program(IMAGEGL_CODESIGN_EXECUTABLE codesign)
    if(NOT IMAGEGL_CODESIGN_EXECUTABLE)
        message(FATAL_ERROR "codesign was not found; macOS packaging requires Xcode command-line tools")
    endif()
    set(PACKAGED_PLUGIN_FILE "${PACKAGE_DIR}/${PACKAGED_PLUGIN_REL}")
    execute_process(
        COMMAND "${IMAGEGL_CODESIGN_EXECUTABLE}" --force --sign -
            "${PACKAGED_PLUGIN_FILE}"
        RESULT_VARIABLE IMAGEGL_CODESIGN_RESULT
    )
    if(NOT IMAGEGL_CODESIGN_RESULT EQUAL 0)
        message(FATAL_ERROR
            "Failed to ad-hoc sign packaged plugin: ${PACKAGED_PLUGIN_FILE}")
    endif()
    execute_process(
        COMMAND "${IMAGEGL_CODESIGN_EXECUTABLE}" --verify --strict --verbose=2
            "${PACKAGED_PLUGIN_FILE}"
        RESULT_VARIABLE IMAGEGL_CODESIGN_VERIFY_RESULT
    )
    if(NOT IMAGEGL_CODESIGN_VERIFY_RESULT EQUAL 0)
        message(FATAL_ERROR
            "Ad-hoc signature verification failed: ${PACKAGED_PLUGIN_FILE}")
    endif()
    message(STATUS "Ad-hoc signed and verified: ${PACKAGED_PLUGIN_FILE}")
endif()

# ---- License ----
# The Release POST_BUILD step signs imagegl_plugin.lic into the plugin
# directory, so the bundle picks it up from there. license.lic is the same
# bytes under a package-facing name and stays a build-directory artifact: the
# plugin only ever loads imagegl_plugin.lic, and one license file per bundle
# is enough.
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

if(PLATFORM STREQUAL "macos")
    set(MANIFEST_BASE_NOTE
        "# Relative paths resolve from the directory containing ImageViewer.app.\n# sandbox= paths resolve from ImageViewer.app/Contents/MacOS.")
    set(MANIFEST_DISCOVERY_SENTENCE "目标目录的 <ImageViewer.app 所在目录>/plugins/plugins.conf 是否存在决定宿主如何发现插件：")
    set(MANIFEST_PLUGIN_ROOT "<ImageViewer.app 所在目录>")
    set(MANIFEST_PATH_BASE "ImageViewer.app 所在目录")
    set(MANIFEST_UNPACK_HINT "macOS 请只复制 plugins/ 目录，不要把整包解压到 .app 所在目录；legacy 查找不扫描该目录下的子目录。")
    set(MANIFEST_LAYOUT
"  ImageViewer 安装目录/
    ImageViewer.app/
      Contents/MacOS/ImageViewer
      Contents/MacOS/ivplugin-host
    plugins/plugins.conf              <- 仅已有清单或新建清单时出现
    %PLUGIN_PATH%
    plugins/imagegl/imagegl_plugin.lic")
    set(MACOS_PLATFORM_NOTE
"macOS 注意：插件必须放在 ImageViewer.app 同级的 plugins/ 中，不要放进
ImageViewer.app/Contents/MacOS（否则会破坏 .app 的签名结构）。发布包中的
.dylib 已做 ad-hoc 签名并通过 codesign 校验。")
else()
    set(MANIFEST_BASE_NOTE "# Relative paths resolve from the ImageViewer executable directory.")
    set(MANIFEST_DISCOVERY_SENTENCE "目标目录的 <exe>/plugins/plugins.conf 是否存在决定宿主如何发现插件：")
    set(MANIFEST_PLUGIN_ROOT "<exe>")
    set(MANIFEST_PATH_BASE "ImageViewer 主程序所在目录")
    set(MANIFEST_UNPACK_HINT "也可把整个压缩包解压进安装目录；legacy 查找会检查 <exe>/<包目录>/plugins/imagegl/。")
    set(MANIFEST_LAYOUT
"  ImageViewer/
    ImageViewer 主程序
    %SANDBOX_NAME%              <- ImageViewer 绿色包自带，不要替换
    plugins/plugins.conf           <- 仅已有清单或新建清单时出现
    %PLUGIN_PATH%
    plugins/imagegl/imagegl_plugin.lic")
    set(MACOS_PLATFORM_NOTE "")
endif()

# ---- Inactive multi-plugin manifest example ----
# Never write plugins/plugins.conf: this bundle may be unpacked over an app that
# already has one. The user merges this section instead of overwriting it.
set(MANIFEST_EXAMPLE [[
# ImageViewer multi-plugin manifest snippet for imagegl-plugin.
# If <ImageViewer>/plugins/plugins.conf already exists, merge this [imagegl]
# section into it; do not overwrite the existing manifest.
%MANIFEST_BASE_NOTE%
[imagegl]
path=%PLUGIN_PATH%
priority=100

# Optional: override the sandbox executable.
# sandbox=%SANDBOX_NAME%

# Optional: per-operation priority overrides; higher wins and default is 0.
# op.format_convert=100
# op.scale=100
# op.restore=100
# op.denoise=100
# op.deblur=100
# op.postprocess=100
# op.watermark=100
# op.sdr2hdr=100
# op.hdr2sdr=100
]])
string(REPLACE "%MANIFEST_BASE_NOTE%" "${MANIFEST_BASE_NOTE}"
    MANIFEST_EXAMPLE "${MANIFEST_EXAMPLE}")
string(REPLACE "%PLUGIN_PATH%" "${PACKAGED_PLUGIN_REL}"
    MANIFEST_EXAMPLE "${MANIFEST_EXAMPLE}")
string(REPLACE "%SANDBOX_NAME%" "${SANDBOX_FILE_NAME}"
    MANIFEST_EXAMPLE "${MANIFEST_EXAMPLE}")
file(WRITE "${PACKAGE_DIR}/plugins.conf.example" "${MANIFEST_EXAMPLE}")
set(MANIFEST_EXAMPLE_NAME "plugins.conf.example")

# ---- Bundle README ----
# Generated rather than copied from README.md: the repository readme covers
# building from source and how the release signing key is managed, which is not
# for the hands of whoever unpacks this bundle.
set(BUNDLE_README [[
imagegl-plugin %VERSION%
========================================

ImageViewer 的 GPU 加速插件（进程外插件，SDK 1.1.0 / wire v1 / ABI v1）。

安装
----
%MANIFEST_DISCOVERY_SENTENCE%

1. 没有 plugins/plugins.conf
   把本包的 plugins/ 目录复制到 %MANIFEST_PLUGIN_ROOT%（Windows/Linux 为
   ImageViewer 主程序所在目录）。%MANIFEST_UNPACK_HINT%

2. 已有 plugins/plugins.conf
   宿主只按清单加载，legacy 目录查找不参与。复制 plugins/imagegl/ 下的
   插件动态库与许可证，再把本包 plugins.conf.example 中的 [imagegl] 段合并进
   现有 plugins/plugins.conf。不要覆盖已有清单；本包不携带生效的
   plugins/plugins.conf。

清单示例（实际路径以 plugins.conf.example 为准；path 相对 %MANIFEST_PATH_BASE%）：

  [imagegl]
  path=%PLUGIN_PATH%
  priority=100

清单布局：

%PLATFORM_LAYOUT%

%MACOS_PLATFORM_NOTE%

清单说明
--------
- 推荐固定使用清单 ID imagegl：IMAGEVIEWER_PLUGIN_DLL 在清单模式下只覆盖该
  条目（缺少时以 priority 0 补充），ImageViewer 的许可证界面也按该 ID 关联
  imagegl_plugin.lic。其他 ID 仍可加载与校验，但不获得这两项联动。
- IvpPluginInfo.name（imageviewer.gpu）是插件自述名称，不是清单条目 ID。
- priority 默认 0，越大越优先；同优先级按清单出现顺序。op.<name>=<priority>
  只为对应算子覆盖优先级，可用名称：format_convert、scale、restore、denoise、
  deblur、postprocess、watermark、sdr2hdr、hdr2sdr。
- 每个清单条目启动独立的沙箱进程与 GL 上下文，会分别占用内存和显存；一般只
  注册一个 imagegl 条目，不要用多个 ID 重复注册同一份插件动态库。
- 发现与沙箱环境变量：
  IMAGEVIEWER_PLUGIN_MANIFEST 显式指定清单路径（指定后缺失或解析失败不会
    降级到 legacy 查找）
  IMAGEVIEWER_PLUGIN_SANDBOX  覆盖所有条目的沙箱（默认 <exe>/%SANDBOX_NAME%）
  IMAGEVIEWER_PLUGIN_DIR      只在无清单的 legacy 模式生效
  IMAGEVIEWER_PLUGIN_DLL      直接指定插件文件；清单模式下只作用于 imagegl

许可证
------
插件在每次 INVOKE 前校验插件动态库同目录的 imagegl_plugin.lic（或用
IMAGEGL_LICENSE_FILE 指定路径）。缺许可证时调用会退化为 CPU 路径，不会崩溃。
多个沙箱可共用动态库同目录的许可证，或统一用 IMAGEGL_LICENSE_FILE 指向
同一份文件。本包许可证的正文标签为 product=imagegl-plugin、version=%VERSION%。

排查
----
- 日志出现 "image plugin not found"：
  - 已有 plugins/plugins.conf：确认其中有 [imagegl] 段且 path 指向实际文件。
  - 没有 plugins/plugins.conf：确认插件位于 plugins/imagegl/ 或被环境变量
    指到了正确位置。
- 日志出现 "ivplugin-host not found"：ImageViewer 的可执行目录（macOS 为
  ImageViewer.app/Contents/MacOS）里缺沙箱宿主，用完整绿色包。
- 日志出现 "exports no ivPluginGetApiV1"：插件与本 ImageViewer
  的 SDK 契约不匹配，换配套版本的包。

本包不含私钥、签名工具与任何构建中间产物。
]])
string(REPLACE "%VERSION%" "${VERSION}" BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%PLUGIN_PATH%" "${PACKAGED_PLUGIN_REL}"
    BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%SANDBOX_NAME%" "${SANDBOX_FILE_NAME}"
    BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%MANIFEST_DISCOVERY_SENTENCE%"
    "${MANIFEST_DISCOVERY_SENTENCE}" BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%MANIFEST_UNPACK_HINT%" "${MANIFEST_UNPACK_HINT}"
    BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%MANIFEST_PLUGIN_ROOT%" "${MANIFEST_PLUGIN_ROOT}"
    BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%MANIFEST_PATH_BASE%" "${MANIFEST_PATH_BASE}"
    BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%PLATFORM_LAYOUT%" "${MANIFEST_LAYOUT}"
    BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%MACOS_PLATFORM_NOTE%" "${MACOS_PLATFORM_NOTE}"
    BUNDLE_README "${BUNDLE_README}")
# The layout block itself contains %PLUGIN_PATH% and %SANDBOX_NAME%, so resolve
# those again after inserting it.
string(REPLACE "%PLUGIN_PATH%" "${PACKAGED_PLUGIN_REL}"
    BUNDLE_README "${BUNDLE_README}")
string(REPLACE "%SANDBOX_NAME%" "${SANDBOX_FILE_NAME}"
    BUNDLE_README "${BUNDLE_README}")
file(WRITE "${PACKAGE_DIR}/README.txt" "${BUNDLE_README}")

# ---- Integrity manifest ----
set(SHA256_SUMS "")
file(SHA256 "${PACKAGE_DIR}/${PACKAGED_PLUGIN_REL}" DLL_SHA256)
string(APPEND SHA256_SUMS "${DLL_SHA256}  ${PACKAGED_PLUGIN_REL}\n")
if(EXISTS "${PACKAGE_DIR}/${PLUGIN_SUBDIR}/imagegl_plugin.lic")
    file(SHA256 "${PACKAGE_DIR}/${PLUGIN_SUBDIR}/imagegl_plugin.lic" LIC_SHA256)
    string(APPEND SHA256_SUMS "${LIC_SHA256}  ${PLUGIN_SUBDIR}/imagegl_plugin.lic\n")
endif()
file(SHA256 "${PACKAGE_DIR}/${MANIFEST_EXAMPLE_NAME}" MANIFEST_SHA256)
string(APPEND SHA256_SUMS "${MANIFEST_SHA256}  ${MANIFEST_EXAMPLE_NAME}\n")
file(WRITE "${PACKAGE_DIR}/SHA256SUMS.txt" "${SHA256_SUMS}")

# ---- Release gate: signing material and active host config must not travel ----
if(EXISTS "${PACKAGE_DIR}/plugins/plugins.conf")
    message(FATAL_ERROR
        "Release bundle must not contain an active plugins/plugins.conf: "
        "ship plugins.conf.example and merge [imagegl] into the installed manifest instead")
endif()
file(GLOB_RECURSE FORBIDDEN_FILES
    "${PACKAGE_DIR}/*.key"
    "${PACKAGE_DIR}/*.lib"
    "${PACKAGE_DIR}/*.exp"
    "${PACKAGE_DIR}/*.pdb"
    "${PACKAGE_DIR}/*.obj"
    "${PACKAGE_DIR}/*.o"
    "${PACKAGE_DIR}/*.a"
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