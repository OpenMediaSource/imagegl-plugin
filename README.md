# ImageGLPlugin

ImageViewer 的 GPU 加速插件实现。它以**进程外插件**的形式工作：宿主在独立沙箱进程中加载 `imagegl_plugin.dll`，完成握手后通过 `ivPluginGetApiV1` 拿到的 C ABI 逐次调用，每次调用携带一个 opcode、一块固定布局的配置和若干图像缓冲区。

插件实现的是 [ImagePluginSDK](https://gitee.com/OpenMedia/image-plugin-sdk) 定义的契约，不是自己的一套私有接口；本仓库不携带任何契约声明的副本。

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

插件在 `IvpPluginInfo` 里声明的能力集与上表一一对应（`IVP_CAP_*` 九项全开），插件 id 为 `imageviewer.gpu`，版本 `1.0.0`。

## 目录

```
src/                        ImageGL 各阶段实现 + 插件入口 imagegl_plugin_entry.cpp
shaders/                    .vert / .frag / .glsl 源文件
tools/procshaders.py        构建期把着色器编成 src/shaders_string.cpp
tools/gen_licchk_header.py  构建期生成带本项目公钥的 licchk 头
utils/                      日志与性能统计
license/licchk_key.inc      许可校验用的公钥块（私有密钥不入库）
third_party/                glfw / glad / licchk / image-plugin-sdk 四个子模块
```

`src/` 里没有 `imagegl/*.h` 的副本：阶段 API 由 SDK 子模块提供，这里的实现只是对它的定义。

## 构建

需要 CMake 3.16+、Visual Studio 2022（x64）以及 Python 3——着色器字符串表和 licchk 头都在构建期生成，缺 Python 会在生成步骤失败。

```sh
git clone https://gitee.com/OpenMedia/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target imagegl_plugin
```

产物是 `build/Release/imagegl_plugin.dll`；同一份源码还会产出静态库 `ImageGL`（不带插件入口与许可门禁的普通库形态）。

子模块没检出时 CMake 会直接报错并给出修复命令，不会拖到编译阶段才说找不到头文件。四个子模块的来源与 pin 见 `third_party/README.md`。

### 构建开关

- `IMAGEGL_LICENSE_ENFORCE`（默认 `ON`）：每次 INVOKE 前要求 DLL 同目录（或 `$IMAGEGL_LICENSE_FILE` 指向处）存在一份 licchk 签名的许可文件。设为 `OFF` 时整个 licchk 校验被编译掉，适合本地开发与调试。

## 契约与版本对齐

- 本仓库 pin 的 SDK 是 **1.0.0**：wire protocol v1、plugin ABI v1、唯一导出符号 `ivPluginGetApiV1`（tag `sdk-v1.0.0`）。
- 这个 pin 必须与 ImageViewer 主仓中 `ImageViewApp/plugins/image-plugin-sdk` 的 pin 相等。宿主与插件说同一种 wire 格式，两边不一致不会在编译期暴露，而是在运行时握手被拒。
- 加载失败时的具名报错形如 `ivplugin-host: <path> exports no ivPluginGetApiV1 (SDK 1.0.0 contract)`，进程以退出码 3 结束。看到这条说明 DLL 是按旧契约（或根本不是本插件）构建的，需要按 SDK 1.0.0 重新构建。

## 在 ImageViewer 中使用

把 `imagegl_plugin.dll` 放到主仓构建产物的 `plugins/imagegl/` 目录下，宿主会自动发现并拉起沙箱进程。许可门禁开启时，把签好的 `.lic` 放在 DLL 同目录，或用 `IMAGEGL_LICENSE_FILE` 指定路径。

端到端验证走主仓的 `ivplugin-host` 与 `ImageViewTest`：前者直接驱动本插件，后者通过进程外宿主跑完整链路。

## 许可校验细节

licchk 的密钥块生成、签名 CLI 的编译与用法，以及"不要随手执行 `licchk genkey`"的原因，都在 `third_party/README.md` 的 `licchk` 一节。要点是：`license/licchk_key.inc` 只含公钥，匹配的私钥永不入库；重新生成密钥会让已签发的许可全部失效。

## 相关文档

- `third_party/README.md`：子模块清单、pin 策略、licchk 机制
- SDK 仓 `README.md`：契约层次与 ABI 规则
- SDK 仓 `docs/plugin-contract-design.md`：进程外契约的设计说明
- ImageViewer 主仓 `doc/imageviewer-plugin-design.md`：宿主侧分层、传输与线程模型
