# ImageGLPlugin

The GPU-accelerated image plugin for ImageViewer, built as an **out-of-process plugin**: the host loads the platform's plugin shared library (`imagegl_plugin.dll` on Windows, `libimagegl_plugin.so` on Linux, `libimagegl_plugin.dylib` on macOS) in a dedicated sandbox process, handshakes through the single exported entry point `ivPluginGetApiV1`, and then calls the resulting C ABI once per operation. Every call carries an opcode, a fixed-layout config block and one or more image buffers.

The plugin implements the contract published by [ImagePluginSDK](https://github.com/OpenMediaSource/image-plugin-sdk); it does not ship a private copy of any declaration in this repository.

## Capabilities

| opcode | Stage | Buffers |
| --- | --- | --- |
| `IVP_OP_FORMAT_CONVERT` | Pixel-format conversion | `[0]` in, `[1]` out |
| `IVP_OP_SCALE` | Anime4K upscale | `[0]` in, `[1]` out |
| `IVP_OP_RESTORE` | Restoration | `[0]` in, `[1]` out |
| `IVP_OP_DENOISE` | Denoise | `[0]` in, `[1]` out |
| `IVP_OP_DEBLUR` | Deblur | `[0]` in, `[1]` out |
| `IVP_OP_POSTPROCESS` | Post-process | `[0]` in, `[1]` out |
| `IVP_OP_WATERMARK` | Watermark | `[0]` in, `[1]` out |
| `IVP_OP_SDR2HDR` | SDR to HDR | `[0]` in, `[1]` out (packed RGB10 LE) |
| `IVP_OP_HDR2SDR` | HDR to SDR | `[0]` in, `[1]` out (RGB24/RGBA8) |
| `IVP_OP_QUERY_PERF` | Performance snapshot | `[0]` out (`IVP_FORMAT_BYTES`, `IvpPerfHeader` + records + samples) |

The capability mask advertised in `IvpPluginInfo` matches this table one-to-one (all ten `IVP_CAP_*` bits, including `IVP_CAP_QUERY_PERF`). `IvpPluginInfo.name` is the informational plugin name `imageviewer.gpu`, version `1.1.0`; a manifest entry ID is chosen by host configuration (the legacy ID is `imagegl`, which the manifest examples keep).

### Performance snapshots

The host does not instrument plugin calls on its side: that only measures queueing + pipe + return. Timing happens inside the plugin instead - `PluginInvoke` wraps `DispatchOp` with a steady clock and `src/perf_registry.*` keeps per-op count/failures/last/min/max/total plus the newest 512 samples. The host sends `IVP_OP_QUERY_PERF` with an `IvpQueryPerfConfig` and the plugin writes the blob defined by `imageplugin/perf.h` into its single output buffer. The query itself is never timed or counted, and a host that predates the opcode simply never asks.

This build reports wall-clock time only: each stage blocks on its own readback, so a wall-clock figure already covers the GPU, and reporting it as "GPU time" would be false. `gpu_*` therefore stays 0 and `IVP_PERF_FLAG_GPU_TIMING` is never set until `GlGpuTimer` is wired in.

`IMAGEGL_BUILD_TESTS=ON` builds `imagegl_perf_registry_test`, which needs no GL context and covers aggregation, ring overflow, capacity clamping and reset semantics.

## Layout

```
src/                        ImageGL stage implementations + imagegl_plugin_entry.cpp
shaders/                    .vert / .frag / .glsl sources
tools/procshaders.py        Emits src/shaders_string.cpp at build time
tools/gen_licchk_header.py  Generates the configured licchk header at build time
tools/sign_release_license.cmake   Signs the bundled license on Release builds
tools/bundle_release_licenses.cmake Copies customer licenses into Release output
cmake/package.cmake         Standalone bundle assembly (package_imagegl_plugin)
cmake/licchk_cli/           Builds the host-architecture signing CLI
utils/                      Logging and performance counters
docs/license.md             License notes (how to obtain / install a license)
license/licchk_key.inc      Public key block for the license gate
license/licchk.key.template Private-key format template (placeholders, not usable)
third_party/                glfw / glad / licchk / image-plugin-sdk submodules
```

There is no copy of `imagegl/*.h` under `src/`: the stage API is owned by the SDK submodule and this repository only implements it.

## Building

Requires CMake 3.16+, a C++17 compiler and Python 3. The shader string table and the configured licchk header are both generated at build time, so a missing Python fails the generation step. Release signing also needs a `licchk` CLI compiled for the **host** architecture; the local scripts below generate the header and build that CLI automatically.

Six targets are supported, with fixed architecture labels in bundle names:

| Target | Architecture label | Local entry point | Output |
| --- | --- | --- | --- |
| Windows x64 | `win-x64` | `scripts\build_windows.cmd -Arch x64` | `build-win-x64/dist/imagegl-plugin-win-x64-<version>.zip` |
| Windows ARM64 | `win-arm64` | `scripts\build_windows.cmd -Arch arm64` | `build-win-arm64/dist/imagegl-plugin-win-arm64-<version>.zip` |
| Linux x64 | `linux-x64` | `bash docker/build_linux.sh --arch amd64` | `build-linux-x64/dist/imagegl-plugin-linux-x64-<version>.tar.gz` |
| Linux ARM64 | `linux-arm64` | `bash docker/build_linux.sh --arch arm64` | `build-linux-arm64/dist/imagegl-plugin-linux-arm64-<version>.tar.gz` |
| macOS arm64 | `macos-arm64` | `bash scripts/build_macos.sh --arch arm64` | `build-macos-arm64/dist/imagegl-plugin-macos-arm64-<version>.zip` |
| macOS x86_64 | `macos-x64` | `bash scripts/build_macos.sh --arch x86_64` | `build-macos-x64/dist/imagegl-plugin-macos-x64-<version>.zip` |

Windows (cmd script; requires Visual Studio 2022 plus the MSVC ARM64 build tools for the ARM64 target):

```bat
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

rem or -Arch arm64 / -Arch both
scripts\build_windows.cmd -Arch x64
```

The script configures `build-win-x64` / `build-win-arm64`, generates `licchk.h` with this project's public key, compiles the host x64 `out/licchk.exe`, then builds Release, signs the bundled license and runs `package_imagegl_plugin`. In the ARM64 cross build, signing still runs on the build machine; no ARM64 binary is executed.

Linux (Docker; x64 is native, arm64 cross-compiles via `cmake/aarch64-linux-gnu.cmake`):

```sh
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

bash docker/build_linux.sh --arch amd64  # amd64 / arm64 / both
```

The image in `docker/Dockerfile.linux` carries the host `gcc`, the arm64 cross toolchain and the X11/OpenGL headers. Inside the container the script generates the header, builds the host `out/licchk`, builds Release and packages; outputs land in `build-linux-x64/` and `build-linux-arm64/`.

macOS (Xcode command-line tools, CMake, Make or Ninja and Python 3; one architecture per build):

```sh
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

bash scripts/build_macos.sh --arch arm64   # arm64 / x86_64 / both
# term license example: bash scripts/build_macos.sh --arch x86_64 --license-expires 2027-06-30
```

The script configures `build-macos-arm64` / `build-macos-x64` separately with `CMAKE_OSX_ARCHITECTURES` (default deployment target macOS 11.0), builds the host-native `out/licchk`, then builds Release, signs the bundled license and runs `package_imagegl_plugin`. Packaging ad-hoc signs the bundled `.dylib` with `codesign --sign -` and verifies it with `codesign --verify --strict`; universal binaries are not supported, so both architectures are shipped as separate bundles. An optional signing key path is passed through the `IMAGEGL_LICENSE_KEY` environment variable, and `IMAGEGL_LICENSE_ENFORCE=OFF` builds a development package without the license gate.

To build only the plugin library (without packaging):

```sh
cmake -S . -B build-win-x64 -G "Visual Studio 17 2022" -A x64
cmake --build build-win-x64 --config Release --target imagegl_plugin
```

The result is `build-win-x64/Release/imagegl_plugin.dll` (Linux: `libimagegl_plugin.so`, macOS: `libimagegl_plugin.dylib`). The same sources also build the static `ImageGL` archive (the plain library form, without the plugin entry point and the license gate).

When a submodule was never fetched, CMake fails immediately and prints the command that fixes it, instead of reporting a missing header at compile time. Sources and pinned commits of the four submodules are listed in `third_party/README.md`.

### Build options

- `IMAGEGL_LICENSE_ENFORCE` (default `ON`): every INVOKE requires a licchk-signed license next to the plugin shared library, or at `$IMAGEGL_LICENSE_FILE`. Setting it to `OFF` compiles the whole check out of the binary, which is what local development builds use.
- `IMAGEGL_LICENSE_KEY` (default empty): private key used by Release builds to sign the bundled license. The key is not distributed with this repository; maintainers keep it in the private vault repo (`license-officer`). Without it (or without the signing CLI) the signing step is skipped and the build still completes, just without a license.
- `IMAGEGL_LICENSE_EXPIRES` (default empty): set to `YYYY-MM-DD` to sign a `type=term` bundled license with `expires`; leave empty for a perpetual `type=perpetual` license. The local scripts expose this as `scripts\build_windows.cmd -LicenseExpires YYYY-MM-DD`, `bash docker/build_linux.sh --license-expires YYYY-MM-DD` and `bash scripts/build_macos.sh --license-expires YYYY-MM-DD`.
- `IMAGEGL_LICCHK_EXE` (default `out/licchk.exe` on Windows, `out/licchk` elsewhere): signing CLI for the host architecture; it must be compiled against the generated `licchk.h`. The local scripts handle this through `cmake/licchk_cli/`; never point it at a target-architecture binary in a cross build.
- `IMAGEGL_LICENSE_DIR` (default `license/issued`): Release builds copy `*.lic` from this directory next to the plugin shared library, replacing the bundled license; the signing key itself is never copied into the output.

## Standalone releases and CI

The plugin ships from this repository only: ImageViewer's portable packages deliberately carry neither the plugin nor its license, and both are released independently:

```text
# Windows
scripts\build_windows.cmd -Arch both

# Linux
bash docker/build_linux.sh --arch both

# macOS
bash scripts/build_macos.sh --arch both
```

Bundle names are fixed as `imagegl-plugin-<architecture-label>-<version>` (`.tar.gz` on Linux, `.zip` on Windows and macOS). Windows example contents:

```text
imagegl-plugin-win-x64-1.0.0/
  plugins/imagegl/imagegl_plugin.dll
  plugins/imagegl/imagegl_plugin.lic
  plugins.conf.example  manifest snippet (inactive; merge into an existing manifest)
  README.txt            generated bundle install/troubleshooting notes
  SHA256SUMS.txt        checksums of the plugin, license and manifest example
```

The Linux bundle has `plugins/imagegl/libimagegl_plugin.so` and the macOS bundle has `plugins/imagegl/libimagegl_plugin.dylib`; both use `ivplugin-host` as the sandbox and substitute those names in the bundled README and manifest example.

The packaging script includes only the shared library, license and manifest example, and refuses an active `plugins/plugins.conf` inside the bundle:

- With `LICENSE_ENFORCE=ON`, a missing `imagegl_plugin.lic` next to the plugin fails packaging - Debug builds do not sign a license, so bundles require Release.
- The private key, `licchk` CLI, `.lib/.exp/.pdb`, `.obj/.o/.a` never enter a bundle; the script scans and fails on any hit.
- Architecture labels come from the target platform: Windows x64 is `win-x64` (not `win64`), Windows ARM64 is `win-arm64`, Linux is `linux-x64` / `linux-arm64`, macOS is `macos-arm64` / `macos-x64`. The script also validates that the built shared-library filename (`imagegl_plugin.dll` / `libimagegl_plugin.so` / `libimagegl_plugin.dylib`) matches the target platform.

### Automated releases

`.github/workflows/ci.yml` compiles and packages all six targets on push/PR. On a `v*` tag, `.github/workflows/release.yml` first verifies that the tag matches `project(imagegl-plugin VERSION ...)` in `CMakeLists.txt` and computes an expiry six months after the build date, then builds the six release bundles with term licenses in parallel and creates a **draft** GitHub Release with `SHA256SUMS.txt`. The bundled `imagegl_plugin.lic` in release assets is therefore `type=term`, with the expiry written by the workflow at build time.

Both workflows are **compile/package only**: they do not run runtime checks for plugin loading, handshake, GL/operators or licenses. The packaging script's built-in missing-license and forbidden-file gates still run. Windows x64/ARM64 build on `windows-2022` (ARM64 cross-compiled); Linux x64/ARM64 use the Docker image above; macOS arm64/x86_64 build on `macos-15` with separate `CMAKE_OSX_ARCHITECTURES` and ad-hoc signature verification. A Windows ARM64 plugin can only be loaded by an ARM64 ImageViewer and `ivplugin-host`; an x64-emulated ImageViewer on Windows on ARM uses the `win-x64` bundle. On macOS match the ImageViewer architecture: Apple Silicon uses `macos-arm64`, Intel or Rosetta uses `macos-x64` (plugins do not load across architectures).

## Contract and version alignment

- The pinned SDK is **1.1.0** (tag `sdk-v1.1.0`): wire protocol v1, plugin ABI v1, single entry point `ivPluginGetApiV1`. Compared with 1.0.0 it only moved the transport extension bits (streaming output, shared arena, `IVP_MSG_ATTACH`) out of the client repository into the contract's `imageplugin/wire_ext.h`; layouts and handshake rules are unchanged.
- That pin must equal the pin of `ImageViewApp/plugins/image-plugin-sdk` in the ImageViewer repository. Host and plugin speak one wire format, and a skew does not surface at compile time — it surfaces as a rejected handshake at runtime.
- A rejected load looks like `ivplugin-host: <path> exports no ivPluginGetApiV1` with exit code 3. It means the plugin shared library was built against another contract generation, or is not this plugin, and has to be rebuilt against the pinned SDK.

## Using it from ImageViewer

Build and unpack the bundle produced by `package_imagegl_plugin`. The description below uses the Windows bundle (`imagegl_plugin.dll`, sandbox `ivplugin-host.exe`); the Linux bundle substitutes `libimagegl_plugin.so` and `ivplugin-host`, with the same path and manifest rules. Whether `<exe>/plugins/plugins.conf` exists determines how the host discovers plugins:

- **No `plugins/plugins.conf`**: copy the bundle's `plugins/` directory into the ImageViewer installation next to the main executable; legacy discovery finds `<exe>/plugins/imagegl/` and launches the sandbox. Unpacking the whole bundle into a subdirectory of the installation also works (`<exe>/<bundle>/plugins/imagegl/` is checked), and `IMAGEVIEWER_PLUGIN_DIR` can point at the plugin directory. On macOS, copy only `plugins/` next to the `.app`; do not unpack the whole bundle there, because legacy discovery does not scan subdirectories of that directory.
- **Existing `plugins/plugins.conf`**: discovery is manifest-only and legacy directory lookup is skipped. Copy the plugin shared library and `.lic` from `plugins/imagegl/` and merge the `[imagegl]` section from the bundle's `plugins.conf.example` into the existing manifest. Do not overwrite the existing file with a bundle file; the bundle does not ship an active `plugins/plugins.conf`. Manifest `path` values resolve relative to the ImageViewer executable directory; if the bundle is unpacked under a subdirectory, include that directory in `path` (copying `plugins/imagegl/` directly is recommended).

On macOS the plugin uses the external `.app` layout (`libimagegl_plugin.dylib`, sandbox `ivplugin-host`):

```text
ImageViewer install directory/
  ImageViewer.app/Contents/MacOS/ImageViewer
  ImageViewer.app/Contents/MacOS/ivplugin-host
  plugins/plugins.conf
  plugins/imagegl/libimagegl_plugin.dylib
  plugins/imagegl/imagegl_plugin.lic
```

The host first looks for `<app-parent>/plugins/plugins.conf` (`path=` resolves from the directory containing the `.app`; `sandbox=` still resolves from `Contents/MacOS`), then falls back to the in-bundle `Contents/MacOS/plugins/plugins.conf`, then to legacy discovery. Do not copy the plugin into `.app/Contents/MacOS`: keeping it beside the bundle preserves the signed app and matches ImageViewer's portable-package cleanup rule. The bundled `.dylib` is ad-hoc signed and verified with codesign.

Windows manifest example (the bundled `plugins.conf.example` is generated with the actual plugin path):

```ini
[imagegl]
path=plugins/imagegl/imagegl_plugin.dll
priority=100
# sandbox=ivplugin-host.exe
# op.watermark=50
```

- Keep the manifest ID `imagegl`: in manifest mode `IMAGEVIEWER_PLUGIN_DLL` only overrides that entry (or appends it at priority 0 when missing), and ImageViewer's license panel associates `imagegl_plugin.lic` by this ID. Another ID still loads and verifies, but those ID-based integrations do not apply. `IvpPluginInfo.name` (`imageviewer.gpu`) is the plugin's informational name, not the manifest entry ID.
- `priority` defaults to `0` and higher wins; ties follow manifest order. `op.<name>=<priority>` overrides only that operation; valid names are `format_convert`, `scale`, `restore`, `denoise`, `deblur`, `postprocess`, `watermark`, `sdr2hdr`, `hdr2sdr`. See `ImageViewApp/plugins/ivplugin-client/README.md` in the ImageViewer repository for dispatch and failure handling.
- Discovery/sandbox environment variables: `IMAGEVIEWER_PLUGIN_MANIFEST` selects an explicit manifest (missing or invalid never falls back to legacy); `IMAGEVIEWER_PLUGIN_SANDBOX` overrides every entry's sandbox (default `<exe>/ivplugin-host(.exe)`); `IMAGEVIEWER_PLUGIN_DIR` applies only to no-manifest legacy discovery; `IMAGEVIEWER_PLUGIN_DLL` works in both modes.
- Each manifest entry starts its own sandbox process and GL context, with separate memory and VRAM cost. Normally register one `imagegl` entry rather than registering the same plugin shared library under multiple IDs. All sandboxes can share the `imagegl_plugin.lic` beside the shared library, or use `IMAGEGL_LICENSE_FILE` to point at one license file. With the license gate enabled, the `.lic` must sit beside the plugin shared library or be named by `IMAGEGL_LICENSE_FILE`.

End-to-end verification runs through `ivplugin-host` (drives this plugin directly) and the `ivplugin-client` tests (multi-plugin manifest discovery and dispatch) in the ImageViewer repository; `ImageViewTest` keeps the CPU-path suites.

## License gate and issuance

The plugin embeds only the public key from `license/licchk_key.inc`: it can verify a license but cannot mint one. Every INVOKE requires `imagegl_plugin.lic` next to the plugin shared library, or the file named by `IMAGEGL_LICENSE_FILE` (`src/license_check.cpp`).

Release builds sign the bundled license when the maintainer provides a private key: maintainers host the signing key in the private vault repo (`OpenMediaSource/license-officer`) and point `IMAGEGL_LICENSE_KEY` at it. The signing text carries `product=imagegl-plugin` (plus `licensee`, `version` and `issued` for the build). By default it is `type=perpetual` with no `expires`; setting `IMAGEGL_LICENSE_EXPIRES` (or the scripts' `-LicenseExpires` / `--license-expires`) switches it to `type=term` with `expires=YYYY-MM-DD`. The result is `imagegl_plugin.lic` next to the plugin shared library and the same bytes named `license.lic` in the build tree. The key exists only under a temporary name for the duration of the signing command and is deleted afterwards. The tag release workflow sets the expiry to six months after the build date.

This repository contains no signing key: without one (or without the signing CLI) the build skips the signing step, states the reason, and produces no license. If a key ever leaks, the only remedy is to `genkey` again and re-sign every license in use (see the vault's runbook).

## License

The code in this repository is released under the **GNU General Public License v3.0**; the full text is in [`COPYING`](COPYING) and copyright belongs to the OpenMediaSource project author. Anyone may use, modify and redistribute it, and derived works must remain GPL-3.0 as well.

Two things stay distinct:

- **Code license ≠ runtime license.** GPL-3.0 governs the source and its derivatives only; the `imagegl_plugin.lic` checked at runtime is issued by the maintainer through the private vault and is not part of the open-source distribution. Building from source with `IMAGEGL_LICENSE_ENFORCE=OFF` produces a self-use build without the license gate.
- Third-party submodules (glfw / glad / licchk / image-plugin-sdk) keep their original licenses; see `third_party/README.md`.

## Related documents

- `docs/license.md` — license notes (how to obtain, install and replace a license)
- `third_party/README.md` — submodule inventory, pin policy, licchk mechanics
- SDK `README.md` — contract layers and ABI rules
- SDK `docs/plugin-contract-design.md` — design reference for the out-of-process contract
- ImageViewer `doc/imageviewer-plugin-design.md` — host-side layering, transport and threading model
