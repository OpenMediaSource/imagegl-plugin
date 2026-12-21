# 许可证签发手册（内部）

> 本项目为私有项目。本文档仅供内部签发与运维使用，不得随插件、构建产物或对外文档分发。

## 1. 机制与关键文件

插件在每次 INVOKE 前校验许可证（`src/license_check.cpp`）：

- 许可文件：插件动态库同目录的 `imagegl_plugin.lic`，或环境变量 `IMAGEGL_LICENSE_FILE` 指向的文件。
- 签名算法：licchk 的 4096-bit RSA；插件只内置公钥，能验签、不能签发。
- 强制字段：签名正文的 `product` 必须**等于** `imagegl-plugin`（不再接受包含该串的其他值）。
- 许可类型：正文的 `type` 字段必须显式给出，二选一：
  - `type=perpetual`（永久许可）：**不得**携带 `expires`，出现即拒绝；
  - `type=term`（固定期限许可）：必须携带 `expires=YYYY-MM-DD`，日期早于本机当天即拒绝（到期当天仍有效）；格式非法（如 `2027-13-01`）直接拒绝。
  - 缺失 `type`、`type` 值不是上述二者，或类型与 `expires` 配对不符，一律拒绝——不会退化成永久许可，签发笔误不会改变许可语义。
- `licensee`、`version`、`issued` 只作签发记录，运行时不校验。
- 校验结果按进程缓存；本地日期跨天后会重新校验一次，长时间运行的宿主不会带着过期许可继续工作。

| 文件 | 作用 | 是否入库 |
| --- | --- | --- |
| `license/licchk_key.inc` | 公钥块，构建时拼进 `<build>/licchk/licchk.h` | 是 |
| `license/licchk.key.v1.0.0` | 私钥，Release 构建签随包许可证时使用 | **是（有意入库）** |
| `license/licchk.key.template` | 私钥格式模板（占位符，不可直接使用） | 是 |
| `out/licchk.exe` / `out/licchk` | 宿主架构签名/校验 CLI，由 `cmake/licchk_cli/` 编译 | 否（构建产物，已忽略） |
| `<build>/licchk/licchk.h` | 由上游头 + `licchk_key.inc` 生成，例如 `build-win-x64/licchk/licchk.h` | 否（构建产物） |
| `imagegl_plugin.lic` / `license.lic` | Release 构建签出的许可证 | **否**（已忽略） |

私钥入库是发布流程的一部分：Release 构建要能自己签出一份许可证，否则干净的机器上插件会拒绝所有 INVOKE。代价是能读到本仓库的人都能签发有效许可证，因此仓库必须保持私有，签发记录仍需留痕。

## 2. 密钥现状与一致性

仓库里现在有一对密钥：`license/licchk.key.v1.0.0`（私钥）与 `license/licchk_key.inc`（公钥块）。两者必须由同一次 `genkey` 产生，否则插件验签永远失败。

```powershell
# 私钥文件里同时写有公钥数组：N/E/D/P/Q 之后是 LICMAGIC 和 licchk_key[512]
Get-Content license\licchk.key.v1.0.0 -TotalCount 30
```

自检方式：私钥文件末尾的 `licchk_key` 数值序列应与 `license/licchk_key.inc` 的数组逐字节相同；`LICMAGIC` 也必须是同一串 `---------------------imagegl-plugin License---------------------`。

`out/licchk.exe`（Linux 为 `out/licchk`）的 `verify` 用的是**编译进 CLI 的公钥**，所以 CLI 必须用当前生成的 `licchk.h`（如 `build-win-x64/licchk/licchk.h` 或 `build-linux-x64/licchk/licchk.h`）编译；换了密钥后没有重新编译 CLI，`verify` 会误报 `FAILED`。

## 3. 重新生成密钥（仅在需要时）

> `genkey` 会生成新的密钥对并改写配置块，**所有已签发的许可证立即失效**；同时公钥变化，必须更新 `license/licchk_key.inc` 并重新构建插件动态库。只有在私钥丢失、外泄或计划轮换时才做。

### 3.1 生成

`genkey` 在当前目录写 `licchk.key` 并改写同目录的 `licchk.h`，所以要先准备一个带生成头的临时目录：

```powershell
$repo = "D:\VScode\sourcecode\ImageViewerWork\imagegl-plugin"
$tmp  = "$env:TEMP\licchk-genkey"
New-Item -ItemType Directory -Force $tmp | Out-Null
Copy-Item "$repo\build-win-x64\licchk\licchk.h" "$tmp\licchk.h" -Force
Copy-Item "$repo\out\licchk.exe" "$tmp\licchk.exe" -Force

Set-Location $tmp
.\licchk.exe genkey "imagegl-plugin"
```

4096-bit RSA 生成可能需要几十分钟（实测这台机器约 30 分钟以上），期间进程保持单核满载属正常。

### 3.2 落库

```powershell
Move-Item "$tmp\licchk.key" "$repo\license\licchk.key.v1.0.0" -Force
```

再把 `$tmp\licchk.h` 里 `/*** configuration starts ***/` 到 `/*** configuration ends ***/` 之间的内容整体替换到 `license/licchk_key.inc`，保留这两个标记。不要手改密钥字节。

### 3.3 重建

```powershell
Set-Location $repo
cmake --build build --config Release --target imagegl_plugin
```

`tools/gen_licchk_header.py` 会把新的公钥块拼进 `build-win-x64/licchk/licchk.h`（Linux 为 `build-linux-*/licchk/licchk.h`），插件动态库因此内置新公钥。之后按第 4 节重新编译 CLI，再重签所有在用许可证。

## 4. 构建签名 CLI

CLI 是构建机上的签名工具，不在插件的编译目标中；它必须按**宿主机架构**编译，并对着生成后的 `licchk.h` 编译（与插件内置公钥一致）：

- Windows：`scripts\build_windows.cmd -Arch x64|arm64|both` 自动生成头并用 x64 宿主编译器产出 `out/licchk.exe`；ARM64 交叉构建时签名仍在构建机运行。
- Linux：`bash docker/build_linux.sh --arch amd64|arm64|both` 在 x64 容器内生成头并产出 `out/licchk`，两个目标架构共用该宿主 CLI。

手动方式（Windows x64 示例；先用目标 `licchk_header` 生成头）：

```powershell
Set-Location $repo
cmake --build build-win-x64 --config Release --target licchk_header
cmake -S cmake/licchk_cli -B build-licchk -G "Visual Studio 17 2022" -A x64 `
  "-DLICCHK_SOURCE=$repo/third_party/licchk/licchk.c" `
  "-DLICCHK_INCLUDE_DIR=$repo/build-win-x64/licchk" `
  "-DLICCHK_OUTPUT_DIR=$repo/out"
cmake --build build-licchk --config Release
```

`cmake/licchk_cli/` 会把 `licchk.c` 复制到独立构建目录再编译，避免源码同目录下上游占位 `licchk.h` 抢先被 `#include "licchk.h"` 找到。最终得到 `out/licchk.exe`（Linux 为 `out/licchk`），通过 `IMAGEGL_LICCHK_EXE` 传给插件构建。

## 5. 签发方式

### 5.1 Release 构建自动签发（默认路径）

出包时直接运行 `scripts\build_windows.cmd -Arch x64|arm64|both` 或 `bash docker/build_linux.sh --arch amd64|arm64|both`，脚本会先编译宿主签名 CLI 再构建插件；插件产物的 POST_BUILD 会调用 `tools/sign_release_license.cmake`。要随包附带固定期限许可证，Windows 加 `-LicenseExpires YYYY-MM-DD`，Linux 加 `--license-expires YYYY-MM-DD`（等价于配置 `IMAGEGL_LICENSE_EXPIRES`）；不加则签永久许可。CI 的 tag 发布工作流会自动传入构建日六个月后的到期日。直接在已配置的构建目录构建插件也可以（需已有对应 `out/licchk(.exe)`）：

```powershell
cmake --build build-win-x64 --config Release --target imagegl_plugin
```

- 输入：`IMAGEGL_LICENSE_KEY`（默认 `license/licchk.key.v1.0.0`）、`IMAGEGL_LICCHK_EXE`（Windows 默认 `out/licchk.exe`，Linux 默认 `out/licchk`，必须是宿主架构 CLI）、`IMAGEGL_LICENSE_EXPIRES`（可选，`YYYY-MM-DD`；留空签永久许可，非空签固定期限许可）。
- 正文：`product=imagegl-plugin`、`licensee=ImageGL Release`、`version=<project VERSION>`、`issued=<构建日期>`；默认 `type=perpetual` 且不带 `expires`，设置 `IMAGEGL_LICENSE_EXPIRES` 后为 `type=term` + `expires=<该日期>`。tag 发布工作流传入构建日六个月后的日期。
- 产物：插件动态库同目录的 `imagegl_plugin.lic`（插件按这个名字加载），以及同内容的 `license.lic`（构建输出目录内的副本，方便按发布包命名取用）。
- 私钥只在签名命令执行期间以 `licchk.key` 临时名存在于 `<插件输出目录>/.license-sign`，命令结束即删除。
- 缺少私钥或缺少 CLI 时该步骤跳过并在构建输出里给出原因，不会产出许可证。

此后 `IMAGEGL_LICENSE_DIR`（默认 `license/issued`）里的 `*.lic` 会覆盖同名的随包许可证，用于给特定客户出定制许可。客户许可只在构建输出内生效；要把它放进对外发布包，需让 `license/issued` 里的文件名就叫 `imagegl_plugin.lic`，再执行 `package_imagegl_plugin`（见 5.4）。

### 5.2 手工签发客户许可证

优先用脚本（自动生成正文、按插件同款配对规则 lint、签名并 verify）；以下为 Windows 示例，Linux 把 `out/licchk.exe` 换成 `out/licchk`：

```powershell
$repo = "D:\VScode\sourcecode\imagegl-plugin"

# 固定期限许可（-D 参数必须在 -P 之前）
cmake "-DKEY_FILE=license/licchk.key.v1.0.0" `
    "-DLICCHK_EXE=out/licchk.exe" `
    "-DLICENSEE=ACME" `
    "-DEXPIRES=2027-12-06" `
    "-DOUT_FILE=license/issued/imagegl_plugin.lic" `
    -P tools\sign_customer_license.cmake

# 永久许可：省略 -DEXPIRES
```

需要手工签发时（例如在无 cmake 的环境）：

```powershell
$repo = "D:\VScode\sourcecode\ImageViewerWork\imagegl-plugin"
$work = "$env:TEMP\licchk-sign"
New-Item -ItemType Directory -Force $work | Out-Null
Copy-Item "$repo\license\licchk.key.v1.0.0" "$work\licchk.key" -Force

@'
product=imagegl-plugin
licensee=ACME
issued=2026-12-06
type=term
expires=2027-12-06
'@ | Set-Content -Encoding ascii "$work\imagegl_plugin.lic"

Set-Location $work
& "$repo\out\licchk.exe" sign imagegl_plugin.lic
& "$repo\out\licchk.exe" verify imagegl_plugin.lic
```

`licchk` 从**当前目录**读 `licchk.key`，所以先复制私钥再进该目录。签名后文件变成 64 字节 magic 头 + 正文 + Base64 签名尾，此后不要再编辑或转换换行。

正文里的 `type` 与 `expires` 必须配对：固定期限许可写 `type=term` + `expires=<客户到期日>`，需要续期就按新日期重签一份；永久许可只写 `type=perpetual`，**不要**带 `expires` 行。两类之外的任何写法（缺 `type`、拼错键名）都会被插件拒绝。

`verify` 只说明文件与 CLI 内置的公钥匹配；最终以插件加载结果为准。签发完成后删除 `$work`，不要把私钥副本留在临时目录。

### 5.3 部署

把签好的 `imagegl_plugin.lic` 放到插件动态库同目录，或：

```powershell
$env:IMAGEGL_LICENSE_FILE = "D:\licenses\customer\imagegl_plugin.lic"
```

插件按动态库所在目录找许可证，不是宿主程序目录；校验结果每进程缓存一次，替换许可证后需重启宿主进程。成功结果会在本地日期跨天后自动重算，因此过期文件不必等重启才失效。

### 5.4 打进对外发布包

`package_imagegl_plugin` 只复制构建输出目录里的 `imagegl_plugin.lic`。正式发布通过本地脚本或 CI 执行，也可以：

```powershell
cmake --build build-win-x64 --config Release --target package_imagegl_plugin
```

- 随包客户许可：把签好的文件以 `imagegl_plugin.lic` 为名放进 `license/issued/`，Release 构建的 `bundle_release_licenses.cmake` 会用同名文件覆盖默认许可，打包随后取到的就是这一份。
- `LICENSE_ENFORCE=ON` 时若插件动态库旁没有 `imagegl_plugin.lic`，打包直接失败；Debug 构建不会签发许可，因此出包必须 Release。
- 包产物按平台命名：`build-win-x64/dist/imagegl-plugin-win-x64-<version>.zip`、`build-win-arm64/dist/imagegl-plugin-win-arm64-<version>.zip`、`build-linux-x64/dist/imagegl-plugin-linux-x64-<version>.tar.gz`、`build-linux-arm64/dist/imagegl-plugin-linux-arm64-<version>.tar.gz`。
- 包内只有 `plugins/imagegl/imagegl_plugin.dll`（Linux 为 `libimagegl_plugin.so`）、同目录 `imagegl_plugin.lic`、`plugins.conf.example`、`README.txt`、`SHA256SUMS.txt`。私钥、`licchk` CLI、`.lib/.exp/.pdb`、`.obj/.o/.a` 由脚本兜底扫描，命中即报错。

## 6. 密钥轮换

仅在私钥丢失、泄露或计划轮换时执行：

1. 按第 3 节重新 `genkey`，私钥落回 `license/licchk.key.v1.0.0`，刷新 `license/licchk_key.inc`。
2. 按第 3.3 节重建插件动态库，按第 4 节重编 CLI。
3. 用新私钥重签所有在用许可证（`licchk sign` 会先剥离旧签名再按原正文重签），随新动态库分发。

未重签的旧文件会被新动态库拒绝。

## 7. 排错

| 报错/现象 | 原因 | 处理 |
| --- | --- | --- |
| `license file not found: ...` | 文件不在插件动态库同目录，`IMAGEGL_LICENSE_FILE` 未设置或路径错 | 放到动态库同目录或修正环境变量 |
| `license signature is not valid` | 文件被编辑、换行被转换、签名不完整，或私钥与插件内置公钥不匹配 | 用同一把私钥重新签名；确认 `licchk_key.inc` 与 `licchk.key.v1.0.0` 同源 |
| `license was not issued for product=imagegl-plugin: found product=...` | 正文 `product` 不等于 `imagegl-plugin` | 改成 `product=imagegl-plugin` 后重新签名 |
| `license has a malformed expires= value "..."` | `expires` 不是 `YYYY-MM-DD` | 修正日期格式后重新签名 |
| `license type must be "perpetual" or "term": field missing` | 正文缺 `type` 行（旧版许可或手工签发时漏写） | 用 §5.2 的模板或脚本重签，正文必须有 `type` 行 |
| `license type must be "perpetual" or "term": found "..."` | `type` 值拼错（如 `Type=`、`perpetual `） | `type` 必须精确等于 `perpetual` 或 `term`，修正后重签 |
| `perpetual license must not carry expires=` | `type=perpetual` 的许可带了 `expires` 行 | 删掉 `expires` 行后重签；要限期限就改用 `type=term` |
| `term license requires expires=` | `type=term` 的许可缺 `expires` 行 | 补 `expires=YYYY-MM-DD` 后重签；不限期限就改用 `type=perpetual` |
| `license expired on YYYY-MM-DD` | 到期日早于本机当天 | 按新到期日重签，或确认客户端时钟正确 |
| CLI `verify` 通过，但插件仍拒绝 | CLI 用自己编译时的公钥校验，未与插件内置公钥比对 | 用当前生成的 `licchk.h`（如 `build-win-x64/licchk/licchk.h`）重编 CLI，或做端到端加载测试 |
| Release 构建产出里没有 `.lic` | 缺 `license/licchk.key.v1.0.0` 或宿主 `out/licchk(.exe)`，步骤被跳过 | 看构建输出里的 `release license:` 提示，补齐输入 |
| `genkey` 很慢 | 4096-bit RSA 生成 | 正常，耐心等待 |

## 8. 安全要求

- 私钥 `license/licchk.key.v1.0.0` 入库是发布流程需要，因此仓库必须是私有仓库，且只对参与发布的人员开放写权限。
- 私钥永不进入发布输出；Release 构建只在签名命令运行期间使用临时副本，结束即删除。发布包（`package_imagegl_plugin`）里只有 `imagegl_plugin.lic`，`license.lic` 留在构建输出目录。
- 签发记录（licensee、日期、版本）由签名正文承载，需要按客户留存副本；正文里不要写敏感信息，它会原样出现在许可证文件里。
- 私钥一旦外泄只能按第 6 节轮换，旧许可证全部重签。
- 不要把本文档或私钥操作细节提供给外部客户。
