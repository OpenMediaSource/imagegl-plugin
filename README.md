# ImageGLPlugin

ImageViewer 的 GPU 加速插件实现。它以**进程外插件**的形式工作：宿主在独立沙箱进程中加载平台对应的插件动态库（Windows `imagegl_plugin.dll`，Linux `libimagegl_plugin.so`，macOS `libimagegl_plugin.dylib`），完成握手后通过 `ivPluginGetApiV1` 拿到的 C ABI 逐次调用，每次调用携带一个 opcode、一块固定布局的配置和若干图像缓冲区。

插件实现的是 [ImagePluginSDK](https://github.com/OpenMediaSource/image-plugin-sdk) 定义的契约，不是自己的一套私有接口；本仓库不携带任何契约声明的副本。

## 提供的能力

| opcode | 能力 | buffer 约定 |
| --- | --- | --- |
| `IVP_OP_FORMAT_CONVERT` | 像素格式转换 | `[0]` 输入 `[1]` 输出 |
| `IVP_OP_SCALE` | Anime4K 超分缩放 | `[0]` 输入 `[1]` 输出 |
| `IVP_OP_RESTORE` | 画质修复 | `[0]` 输入 `[1]` 输出 |
| `IVP_OP_DENOISE` | 降噪 | `[0]` 输入 `[1]` 输出 |
| `IVP_OP_DEBLUR` | 去模糊 | `[0]` 输入 `[1]` 输出 |
| `IVP_OP_POSTPROCESS` | 后处理 | `[0]` 输入 `[1]` 输出 |
| `IVP_OP_WATERMARK` | 水印 | `[0]` 输入 `[1]` 输出 |
| `IVP_OP_SDR2HDR` | SDR → HDR | `[0]` 输入 `[1]` 输出（打包 RGB10 LE） |
| `IVP_OP_HDR2SDR` | HDR → SDR | `[0]` 输入 `[1]` 输出（RGB24/RGBA8） |
| `IVP_OP_QUERY_PERF` | 性能快照查询 | `[0]` 输出（`IVP_FORMAT_BYTES`，`IvpPerfHeader` + 记录 + 样本） |

插件在 `IvpPluginInfo` 里声明的能力集与上表一一对应（`IVP_CAP_*` 十项全开，含 `IVP_CAP_QUERY_PERF`）。`IvpPluginInfo.name` 是插件自述名称 `imageviewer.gpu`，版本 `1.1.0`；宿主插件清单的条目 ID 由配置决定（legacy 固定为 `imagegl`，清单示例也沿用该 ID）。

### 性能快照

宿主不在自己那一侧给插件调用埋点——那样只能量到"排队 + 管道 + 返回"。计时在插件内部完成：`PluginInvoke` 用 `steady_clock` 包住 `DispatchOp`，`src/perf_registry.*` 保存每 op 的 count/failures/last/min/max/total 与最近 512 条样本。宿主发 `IVP_OP_QUERY_PERF` + `IvpQueryPerfConfig`，插件把 `imageplugin/perf.h` 定义的 blob 写进唯一的输出缓冲区（布局见 SDK 的 `perf.h`），查询本身不计时、不参与统计，老宿主不认识这个 opcode 时自然永不发问。

本构建只报墙钟时间：各阶段函数自带回读同步，墙钟已覆盖 GPU，把墙钟当"GPU 时间"上报会是假数据，所以 `gpu_*` 恒为 0 且不置 `IVP_PERF_FLAG_GPU_TIMING`；接入 `GlGpuTimer` 后才会置位。

`IMAGEGL_BUILD_TESTS=ON` 会构建无 GL 上下文的 `imagegl_perf_registry_test`，覆盖聚合、环形溢出、容量截断与 Reset 语义。

## 目录

```
src/                        ImageGL 各阶段实现 + 插件入口 imagegl_plugin_entry.cpp
shaders/                    .vert / .frag / .glsl 源文件
tools/procshaders.py        构建期把着色器编成 src/shaders_string.cpp
tools/gen_licchk_header.py  构建期生成带本项目公钥的 licchk 头
tools/sign_release_license.cmake   Release 构建签发随包许可证
tools/bundle_release_licenses.cmake Release 构建复制客户许可证
cmake/package.cmake         独立发布包（package_imagegl_plugin）的组装脚本
utils/                      日志与性能统计
docs/license.md             许可证说明（如何获得/安装许可证）
license/licchk_key.inc      许可校验用的公钥块
license/licchk.key.template 私钥格式模板（占位符，不可直接使用）
third_party/                glfw / glad / licchk / image-plugin-sdk 四个子模块
```

`src/` 里没有 `imagegl/*.h` 的副本：阶段 API 由 SDK 子模块提供，这里的实现只是对它的定义。

## 构建

需要 CMake 3.16+、C++17 编译器与 Python 3——着色器字符串表和 licchk 头都在构建期生成，缺 Python 会在生成步骤失败。发布签名还需一个按宿主机架构编译的 `licchk` CLI；下面的本地脚本会从生成头自动编译它。

支持六个目标，包名使用固定架构标签：

| 目标 | 架构标签 | 本地入口 | 产物 |
| --- | --- | --- | --- |
| Windows x64 | `win-x64` | `scripts\build_windows.cmd -Arch x64` | `build-win-x64/dist/imagegl-plugin-win-x64-<version>.zip` |
| Windows ARM64 | `win-arm64` | `scripts\build_windows.cmd -Arch arm64` | `build-win-arm64/dist/imagegl-plugin-win-arm64-<version>.zip` |
| Linux x64 | `linux-x64` | `bash docker/build_linux.sh --arch amd64` | `build-linux-x64/dist/imagegl-plugin-linux-x64-<version>.tar.gz` |
| Linux ARM64 | `linux-arm64` | `bash docker/build_linux.sh --arch arm64` | `build-linux-arm64/dist/imagegl-plugin-linux-arm64-<version>.tar.gz` |
| macOS arm64 | `macos-arm64` | `bash scripts/build_macos.sh --arch arm64` | `build-macos-arm64/dist/imagegl-plugin-macos-arm64-<version>.zip` |
| macOS x86_64 | `macos-x64` | `bash scripts/build_macos.sh --arch x86_64` | `build-macos-x64/dist/imagegl-plugin-macos-x64-<version>.zip` |

Windows（cmd 脚本；需要 Visual Studio 2022，ARM64 需安装对应的 MSVC ARM64 生成工具）：

```bat
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

rem 或 -Arch arm64 / -Arch both
scripts\build_windows.cmd -Arch x64
```

脚本配置 `build-win-x64` / `build-win-arm64`，先生成带本项目公钥的 `licchk.h`，再用宿主 x64 编译 `out/licchk.exe`，随后构建 Release、签发随包许可证并执行 `package_imagegl_plugin`。ARM64 交叉构建时签名仍在构建机上运行，不启动 ARM64 产物。

Linux（Docker；x64 原生构建，arm64 用 `cmake/aarch64-linux-gnu.cmake` 交叉编译）：

```sh
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

bash docker/build_linux.sh --arch amd64  # amd64 / arm64 / both
```

镜像定义在 `docker/Dockerfile.linux`，包含宿主 `gcc` 与 arm64 交叉编译器以及 X11/OpenGL 头。脚本会在容器内生成头、编译宿主 `out/licchk`、构建 Release 并打包；输出在 `build-linux-x64/` 与 `build-linux-arm64/`。

macOS（需要 Xcode 命令行工具、CMake、Make 或 Ninja 和 Python 3；每次只构建一个架构）：

```sh
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

bash scripts/build_macos.sh --arch arm64   # arm64 / x86_64 / both
# 或使用到期许可证：bash scripts/build_macos.sh --arch x86_64 --license-expires 2027-06-30
```

脚本按 `CMAKE_OSX_ARCHITECTURES=arm64` 或 `x86_64` 分别配置 `build-macos-arm64` / `build-macos-x64`（部署目标默认 macOS 11.0），先构建宿主原生 `out/licchk`，再构建 Release、签发随包许可证并执行 `package_imagegl_plugin`。打包脚本对包内 `.dylib` 执行 ad-hoc `codesign --sign -` 并通过 `codesign --verify --strict` 校验；不产出 universal 二进制，双架构需分别构建两个包。私钥通过环境变量 `IMAGEGL_LICENSE_KEY` 传入（可选），`IMAGEGL_LICENSE_ENFORCE=OFF` 可构建无许可门禁的开发包。

只构建插件库（不自动打包）：

```sh
cmake -S . -B build-win-x64 -G "Visual Studio 17 2022" -A x64
cmake --build build-win-x64 --config Release --target imagegl_plugin
```

产物是 `build-win-x64/Release/imagegl_plugin.dll`（Linux 为 `libimagegl_plugin.so`，macOS 为 `libimagegl_plugin.dylib`）；同一份源码还会产出静态库 `ImageGL`（不带插件入口与许可门禁的普通库形态）。

子模块没检出时 CMake 会直接报错并给出修复命令，不会拖到编译阶段才说找不到头文件。四个子模块的来源与 pin 见 `third_party/README.md`。

### 构建开关

- `IMAGEGL_LICENSE_ENFORCE`（默认 `ON`）：每次 INVOKE 前要求插件动态库同目录（或 `$IMAGEGL_LICENSE_FILE` 指向处）存在一份 licchk 签名的许可文件。设为 `OFF` 时整个 licchk 校验被编译掉，适合本地开发与调试。
- `IMAGEGL_LICENSE_KEY`（默认空）：Release 构建签随包许可证时使用的**私钥路径**。私钥不随本仓库分发，维护者将其保存在私有签发仓库（`license-officer`）；未提供该路径（或签名 CLI 缺失）时跳过签发步骤，构建照常完成但不产出许可证。
- `IMAGEGL_LICENSE_EXPIRES`（默认空）：填 `YYYY-MM-DD` 时为随包许可证签 `type=term` 并写入 `expires`；留空则签 `type=perpetual` 永久许可。本地脚本对应 `scripts\build_windows.cmd -LicenseExpires YYYY-MM-DD`、`bash docker/build_linux.sh --license-expires YYYY-MM-DD` 和 `bash scripts/build_macos.sh --license-expires YYYY-MM-DD`。
- `IMAGEGL_LICCHK_EXE`（Windows 默认 `out/licchk.exe`，其他平台默认 `out/licchk`）：宿主架构的签名 CLI，必须按当前生成的 `licchk.h` 编译。本地脚本通过 `cmake/licchk_cli/` 自动完成这一步；跨平台构建时不要指向目标架构的二进制。
- `IMAGEGL_LICENSE_DIR`（默认 `license/issued`）：Release 构建后把该目录下的 `*.lic` 复制到插件动态库同目录，用来覆盖随包许可证；签名用的私钥不会被复制到产物里。

## 独立发布与 CI

插件由本仓库自行发布，ImageViewer 的绿色包刻意不含插件与许可证，两边各自发版、互不干涉：

```text
# Windows
scripts\build_windows.cmd -Arch both

# Linux
bash docker/build_linux.sh --arch both

# macOS
bash scripts/build_macos.sh --arch both
```

包名固定为 `imagegl-plugin-<架构标签>-<版本>`（Linux 为 `.tar.gz`，Windows 与 macOS 为 `.zip`），内容（Windows 示例）：

```text
imagegl-plugin-win-x64-1.0.0/
  plugins/imagegl/imagegl_plugin.dll
  plugins/imagegl/imagegl_plugin.lic
  plugins.conf.example  清单配置示例（不生效，需合并进现有清单）
  README.txt            包内安装与排查说明（脚本生成，不含本仓库的签发细节）
  SHA256SUMS.txt        插件、许可证与清单示例的校验和
```

Linux 包对应 `plugins/imagegl/libimagegl_plugin.so`，macOS 包对应 `plugins/imagegl/libimagegl_plugin.dylib`；两者的沙箱名都是 `ivplugin-host`，包内 README 与清单示例也相应替换。

打包脚本只收动态库、许可证与清单示例，并拒绝发布包内出现生效的 `plugins/plugins.conf`：

- `LICENSE_ENFORCE=ON` 且插件旁缺 `imagegl_plugin.lic` 时直接失败——Debug 构建不签发许可，所以出包必须 Release。
- 私钥、`licchk` CLI、`.lib/.exp/.pdb`、`.obj/.o/.a` 一律不进包，脚本会兜底扫描并在命中时报错。
- 包名里的架构取自目标平台：Windows x64 统一为 `win-x64`（不是 `win64`），Windows ARM64 为 `win-arm64`，Linux 为 `linux-x64` / `linux-arm64`，macOS 为 `macos-arm64` / `macos-x64`。脚本会校验实际动态库文件名（`imagegl_plugin.dll` / `libimagegl_plugin.so` / `libimagegl_plugin.dylib`）与目标平台匹配。

### 自动发布

`.github/workflows/ci.yml` 在 push/PR 上编译并打包全部六个目标；`.github/workflows/release.yml` 在推送 `v*` tag 时先校验 tag 与 `CMakeLists.txt` 中 `project(imagegl-plugin VERSION ...)` 一致，并计算发布日六个月后的到期日，再并行构建六个带期限许可证的发布包，附带 `SHA256SUMS.txt` 创建 **Draft** GitHub Release。发布包里的 `imagegl_plugin.lic` 因此是 `type=term`，到期日由工作流在构建时写入。

两条流水线都**只做编译/打包**，不运行插件加载、握手、GL/算子或许可证运行时验证；打包脚本自身的缺失许可证与禁止文件门禁仍会执行。Windows x64/ARM64 在 `windows-2022` 上构建（ARM64 交叉编译），Linux x64/ARM64 通过上面的 Docker 镜像构建，macOS arm64/x86_64 在 `macos-15` 上分别以 `CMAKE_OSX_ARCHITECTURES` 交叉编译并做 ad-hoc 签名校验。Windows ARM64 插件只能由 ARM64 的 ImageViewer 与 `ivplugin-host` 加载；Windows on ARM 上以 x64 模拟运行的 ImageViewer 使用 `win-x64` 包。macOS 包按架构匹配 ImageViewer：Apple Silicon 使用 `macos-arm64`，Intel 或 Rosetta 下使用 `macos-x64`（插件加载不跨架构）。

## 契约与版本对齐

- 本仓库 pin 的 SDK 是 **1.1.0**（tag `sdk-v1.1.0`）：wire protocol v1、plugin ABI v1、唯一导出符号 `ivPluginGetApiV1`。1.1.0 相对 1.0.0 只把传输扩展位（流式输出、共享 arena、`IVP_MSG_ATTACH`）从客户端仓库收进契约的 `imageplugin/wire_ext.h`，布局与握手规则未变。
- 这个 pin 必须与 ImageViewer 主仓中 `ImageViewApp/plugins/image-plugin-sdk` 的 pin 相等。宿主与插件说同一种 wire 格式，两边不一致不会在编译期暴露，而是在运行时握手被拒。
- 加载失败时的具名报错形如 `ivplugin-host: <path> exports no ivPluginGetApiV1`，进程以退出码 3 结束。看到这条说明插件动态库是按别的契约代次（或根本不是本插件）构建的，需要按当前 pin 的 SDK 重新构建。

## 在 ImageViewer 中使用

用 `package_imagegl_plugin` 出的包。以下按 Windows 包说明（插件为 `imagegl_plugin.dll`、沙箱为 `ivplugin-host.exe`）；Linux 包把动态库换成 `libimagegl_plugin.so`、沙箱换成 `ivplugin-host`，路径与清单规则相同。目标目录的 `<exe>/plugins/plugins.conf` 是否存在决定宿主如何发现插件：

- **没有 `plugins/plugins.conf`**：把包里的 `plugins/` 复制到 ImageViewer 安装目录（与 ImageViewer 主程序同级）即可，宿主按 legacy 规则在 `<exe>/plugins/imagegl/` 查找并拉起沙箱。整包解压到安装目录下的子目录也能被识别（宿主会检查 `<exe>/<包目录>/plugins/imagegl/`）；也可用 `IMAGEVIEWER_PLUGIN_DIR` 指定插件目录。macOS 例外：只把 `plugins/` 复制到 `.app` 所在目录，不要把整包解压到该目录，legacy 不会搜索其下的包目录。
- **已有 `plugins/plugins.conf`**：宿主只按清单发现，legacy 目录查找不参与。复制 `plugins/imagegl/` 下的插件动态库与 `.lic`，再把包内 `plugins.conf.example` 的 `[imagegl]` 段合并进现有清单；不要用包内文件覆盖已有清单（本包不携带生效的 `plugins/plugins.conf`）。清单的 `path` 相对 ImageViewer 主程序所在目录解析；整包放在子目录时，路径必须包含该子目录，推荐直接复制 `plugins/imagegl/`。

macOS 使用 `.app` 外部布局，插件为 `libimagegl_plugin.dylib`、沙箱为 `ivplugin-host`：

```text
ImageViewer 安装目录/
  ImageViewer.app/Contents/MacOS/ImageViewer
  ImageViewer.app/Contents/MacOS/ivplugin-host
  plugins/plugins.conf
  plugins/imagegl/libimagegl_plugin.dylib
  plugins/imagegl/imagegl_plugin.lic
```

宿主优先寻找 `.app` 同级的 `plugins/plugins.conf`（`path=` 相对 `.app` 所在目录解析，`sandbox=` 仍相对 `Contents/MacOS`），否则回退到 `.app` 内的 `Contents/MacOS/plugins/plugins.conf`，再回退到 legacy 查找。不要把插件复制进 `.app/Contents/MacOS`：这样既不修改已签名的 app bundle，也与 ImageViewer 绿色包清理规则一致。包内 `.dylib` 已做 ad-hoc 签名并通过 codesign 校验。

清单配置示例（Windows 包内容；其他平台以生成的 `plugins.conf.example` 为准）：

```ini
[imagegl]
path=plugins/imagegl/imagegl_plugin.dll
priority=100
# sandbox=ivplugin-host.exe
# op.watermark=50
```

- 建议固定使用清单 ID `imagegl`：`IMAGEVIEWER_PLUGIN_DLL` 在清单模式下只覆盖该条目（缺少时以 priority 0 补充），ImageViewer 的许可证界面也按该 ID 关联 `imagegl_plugin.lic`。使用其他 ID 仍可加载和校验许可证，但这两项按 ID 的联动不会生效。`IvpPluginInfo.name`（`imageviewer.gpu`）是插件自述名称，不是清单条目 ID。
- `priority` 默认 `0`，越大越优先；同优先级按清单出现顺序。`op.<name>=<priority>` 只覆盖对应算子的优先级，可用名称：`format_convert`、`scale`、`restore`、`denoise`、`deblur`、`postprocess`、`watermark`、`sdr2hdr`、`hdr2sdr`。条目选择与失败处理见主仓 `ImageViewApp/plugins/ivplugin-client/README.md`。
- 发现与沙箱环境变量：`IMAGEVIEWER_PLUGIN_MANIFEST` 显式指定清单路径，指定后缺失或解析失败不会降级到 legacy 查找；`IMAGEVIEWER_PLUGIN_SANDBOX` 覆盖所有条目的沙箱（默认 `<exe>/ivplugin-host(.exe)`）；`IMAGEVIEWER_PLUGIN_DIR` 只在无清单的 legacy 模式生效；`IMAGEVIEWER_PLUGIN_DLL` 在两种模式下都可用。
- 每个清单条目启动独立的沙箱进程与 GL 上下文，会分别占用内存和显存；一般只注册一个 `imagegl` 条目，不要用多个 ID 重复注册同一份插件动态库。各沙箱可共用动态库同目录的 `imagegl_plugin.lic`，也可统一用 `IMAGEGL_LICENSE_FILE` 指向同一份许可证。许可门禁开启时，`.lic` 必须在插件动态库同目录，或由 `IMAGEGL_LICENSE_FILE` 指定路径。

端到端验证走主仓的 `ivplugin-host` 与 `ivplugin-client` 测试：前者直接驱动本插件，后者覆盖多插件清单发现与调度；`ImageViewTest` 保留 CPU 路径套件。

## 许可校验与签发

插件内置 `license/licchk_key.inc` 中的公钥：只能验证许可证，不能签发。每次 INVOKE 前会检查插件动态库同目录的 `imagegl_plugin.lic`，或 `IMAGEGL_LICENSE_FILE` 指向的文件（`src/license_check.cpp`）。校验分三步：licchk 验签、`product` 必须等于 `imagegl-plugin`、可选的 `expires=YYYY-MM-DD` 未过期（到期当天仍有效；没有该字段即永久许可；格式非法直接拒绝）。结果按进程缓存，本地日期跨天后重新校验。

随包许可证由维护者在私有签发仓库（`OpenMediaSource/license-officer`）持私钥签发：签一份含 `product=imagegl-plugin` 的正文（`licensee`、`version`、`issued` 随构建写入）。默认 `type=perpetual` 且不带 `expires`；设置 `IMAGEGL_LICENSE_EXPIRES`（或脚本的 `-LicenseExpires` / `--license-expires`）后改为 `type=term` 并写入对应 `expires=YYYY-MM-DD`。许可证产出到插件动态库同目录的 `imagegl_plugin.lic`，同内容再写一份 `license.lic` 留在构建目录。私钥只在签名命令运行期间以临时名存在于构建目录，命令结束即删除。发布工作流会把到期日设为构建日六个月后。

本仓库不含签发私钥：没有私钥（或签名 CLI）时构建会跳过签发步骤并说明原因，不产出许可证。私钥一旦外泄，只能重新 `genkey` 并重签所有在用许可证（见私有签发仓库的手册）。

## 开源协议

本仓库代码以 **GPL-3.0**（GNU General Public License v3.0）开源，全文见根目录 [`COPYING`](COPYING)，版权归属 OpenMediaSource 项目作者。任何人都可以自由使用、修改和再分发，衍生作品同样必须以 GPL-3.0 开源。

两点区分：

- **代码许可 ≠ 运行许可证**。GPL-3.0 只约束源码与衍生品；插件运行时校验的 `imagegl_plugin.lic` 由维护者通过私有签发仓库签发，不随源码开放。从源码自行构建（`IMAGEGL_LICENSE_ENFORCE=OFF`）可编译出无许可门禁的自用版本。
- 第三方子模块（glfw / glad / licchk / image-plugin-sdk）各自保留其原始许可，见 `third_party/README.md`。

## 相关文档

- `docs/license.md`：许可证说明（如何获得、安装与更换许可证）
- `third_party/README.md`：子模块清单、pin 策略、licchk 机制
- SDK 仓 `README.md`：契约层次与 ABI 规则
- SDK 仓 `docs/plugin-contract-design.md`：进程外契约的设计说明
- ImageViewer 主仓 `doc/imageviewer-plugin-design.md`：宿主侧分层、传输与线程模型
