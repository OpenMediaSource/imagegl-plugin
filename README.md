# ImageGLPlugin

ImageViewer 的 GPU 加速插件实现。它以**进程外插件**的形式工作：宿主在独立沙箱进程中加载 `imagegl_plugin.dll`，完成握手后通过 `ivPluginGetApiV1` 拿到的 C ABI 逐次调用，每次调用携带一个 opcode、一块固定布局的配置和若干图像缓冲区。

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

插件在 `IvpPluginInfo` 里声明的能力集与上表一一对应（`IVP_CAP_*` 九项全开），插件 id 为 `imageviewer.gpu`，版本 `1.0.0`。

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
docs/license-issuance.md    内部许可证签发手册（genkey / 签名 / 部署）
license/licchk_key.inc      许可校验用的公钥块
license/licchk.key.v1.0.0   签发用私钥（入库，仅供 Release 签名步骤使用）
license/licchk.key.template 私钥格式模板（占位符，不可直接使用）
third_party/                glfw / glad / licchk / image-plugin-sdk 四个子模块
```

`src/` 里没有 `imagegl/*.h` 的副本：阶段 API 由 SDK 子模块提供，这里的实现只是对它的定义。

## 构建

需要 CMake 3.16+、Visual Studio 2022（x64）以及 Python 3——着色器字符串表和 licchk 头都在构建期生成，缺 Python 会在生成步骤失败。

```sh
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target imagegl_plugin
```

产物是 `build/Release/imagegl_plugin.dll`；同一份源码还会产出静态库 `ImageGL`（不带插件入口与许可门禁的普通库形态）。

子模块没检出时 CMake 会直接报错并给出修复命令，不会拖到编译阶段才说找不到头文件。四个子模块的来源与 pin 见 `third_party/README.md`。

### 构建开关

- `IMAGEGL_LICENSE_ENFORCE`（默认 `ON`）：每次 INVOKE 前要求 DLL 同目录（或 `$IMAGEGL_LICENSE_FILE` 指向处）存在一份 licchk 签名的许可文件。设为 `OFF` 时整个 licchk 校验被编译掉，适合本地开发与调试。
- `IMAGEGL_LICENSE_KEY`（默认 `license/licchk.key.v1.0.0`）、`IMAGEGL_LICCHK_EXE`（默认 `out/licchk.exe`）：Release 构建用这两个输入签发随包许可证；缺任一项时该步骤跳过并在配置输出里说明。
- `IMAGEGL_LICENSE_DIR`（默认 `license/issued`）：Release 构建后把该目录下的 `*.lic` 复制到 DLL 同目录，用来覆盖随包许可证；签名用的私钥不会被复制到产物里。

## 独立发布

插件由本仓库自行发布，ImageViewer 的绿色包刻意不含插件与许可证，两边各自发版、互不干涉：

```sh
cmake --build build --config Release --target package_imagegl_plugin
```

产物 `build/dist/imagegl-plugin-<arch>-<version>.zip`（Linux 下为 `.tar.gz`），解包即得到宿主期望的布局：

```text
imagegl-plugin-win64-1.0.0/
  plugins/imagegl/imagegl_plugin.dll
  plugins/imagegl/imagegl_plugin.lic
  README.txt        包内安装与排查说明（脚本生成，不含本仓库的签发细节）
  SHA256SUMS.txt    上面两个文件的校验和
```

把包里的 `plugins/` 拷到 ImageViewer 安装目录即可（与 `ImageViewerApp.exe` 同级）；整包解压进安装目录也能被识别——宿主同样会在 `<exe>/<bundle>/plugins/imagegl/` 下查找。打包脚本只收 DLL 与许可证：

- `LICENSE_ENFORCE=ON` 且 DLL 旁缺 `imagegl_plugin.lic` 时直接失败——Debug 构建不签发许可，所以出包必须 `--config Release`。
- 私钥、`licchk.exe`、`.lib/.exp/.pdb` 一律不进包，脚本会兜底扫描并在命中时报错。
- 包名里的架构取自生成器（`-A ARM64` → `win-arm64`），与 ImageViewer 绿色包的命名规则一致，便于人工核对配套。

## 契约与版本对齐

- 本仓库 pin 的 SDK 是 **1.1.0**（tag `sdk-v1.1.0`）：wire protocol v1、plugin ABI v1、唯一导出符号 `ivPluginGetApiV1`。1.1.0 相对 1.0.0 只把传输扩展位（流式输出、共享 arena、`IVP_MSG_ATTACH`）从客户端仓库收进契约的 `imageplugin/wire_ext.h`，布局与握手规则未变。
- 这个 pin 必须与 ImageViewer 主仓中 `ImageViewApp/plugins/image-plugin-sdk` 的 pin 相等。宿主与插件说同一种 wire 格式，两边不一致不会在编译期暴露，而是在运行时握手被拒。
- 加载失败时的具名报错形如 `ivplugin-host: <path> exports no ivPluginGetApiV1`，进程以退出码 3 结束。看到这条说明 DLL 是按别的契约代次（或根本不是本插件）构建的，需要按当前 pin 的 SDK 重新构建。

## 在 ImageViewer 中使用

用 `package_imagegl_plugin` 出的包，把里面的 `plugins/` 解到 ImageViewer 安装目录即可（宿主按 `<exe>/plugins/imagegl/` 发现插件并拉起沙箱进程）。许可门禁开启时，`.lic` 必须在 DLL 同目录，或用 `IMAGEGL_LICENSE_FILE` 指定路径。

端到端验证走主仓的 `ivplugin-host` 与 `ImageViewTest`：前者直接驱动本插件，后者通过进程外宿主跑完整链路。

## 许可校验与签发

插件内置 `license/licchk_key.inc` 中的公钥：只能验证许可证，不能签发。每次 INVOKE 前会检查 DLL 同目录的 `imagegl_plugin.lic`，或 `IMAGEGL_LICENSE_FILE` 指向的文件（`src/license_check.cpp`）。校验分三步：licchk 验签、`product` 必须等于 `imagegl-plugin`、可选的 `expires=YYYY-MM-DD` 未过期（到期当天仍有效；没有该字段即永久许可；格式非法直接拒绝）。结果按进程缓存，本地日期跨天后重新校验。

Release 构建会自动签发随包许可证：用入库的 `license/licchk.key.v1.0.0` 签一份含 `product=imagegl-plugin` 的正文（`licensee`、`version`、`issued` 随构建写入，不带 `expires`，即永久有效），产出 DLL 同目录的 `imagegl_plugin.lic`；同内容再写一份 `license.lic` 留在 `build/`，供按发布包命名取用。私钥只在签名命令运行期间以临时名存在于构建目录，命令结束即删除。

私钥入库是为了让发布构建无需额外人工签名步骤；代价是拿到本仓库的人都能签出可用许可证。仓库只对内部开放，签发记录仍按 [`docs/license-issuance.md`](docs/license-issuance.md) 维护；一旦私钥外泄，只能重新 `genkey` 并重签所有在用许可证。

## 相关文档

- `docs/license-issuance.md`：内部许可证签发与密钥轮换手册
- `third_party/README.md`：子模块清单、pin 策略、licchk 机制
- SDK 仓 `README.md`：契约层次与 ABI 规则
- SDK 仓 `docs/plugin-contract-design.md`：进程外契约的设计说明
- ImageViewer 主仓 `doc/imageviewer-plugin-design.md`：宿主侧分层、传输与线程模型
