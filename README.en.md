# ImageGLPlugin

The GPU-accelerated image plugin for ImageViewer, built as an **out-of-process plugin**: the host loads `imagegl_plugin.dll` in a dedicated sandbox process, handshakes through the single exported entry point `ivPluginGetApiV1`, and then calls the resulting C ABI once per operation. Every call carries an opcode, a fixed-layout config block and one or more image buffers.

The plugin implements the contract published by [ImagePluginSDK](https://gitee.com/OpenMedia/image-plugin-sdk); it does not ship a private copy of any declaration in this repository.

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

The capability mask advertised in `IvpPluginInfo` matches this table one-to-one (all nine `IVP_CAP_*` bits). Plugin id is `imageviewer.gpu`, version `1.0.0`.

## Layout

```
src/                        ImageGL stage implementations + imagegl_plugin_entry.cpp
shaders/                    .vert / .frag / .glsl sources
tools/procshaders.py        Emits src/shaders_string.cpp at build time
tools/gen_licchk_header.py  Generates the configured licchk header at build time
utils/                      Logging and performance counters
license/licchk_key.inc      Public key block for the license gate (private key never committed)
third_party/                glfw / glad / licchk / image-plugin-sdk submodules
```

There is no copy of `imagegl/*.h` under `src/`: the stage API is owned by the SDK submodule and this repository only implements it.

## Building

Requires CMake 3.16+, Visual Studio 2022 (x64) and Python 3. The shader string table and the configured licchk header are both generated at build time, so a missing Python fails the generation step.

```sh
git clone https://gitee.com/OpenMedia/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target imagegl_plugin
```

The result is `build/Release/imagegl_plugin.dll`. The same sources also build the static `ImageGL` archive (the plain library form, without the plugin entry point and the license gate).

When a submodule was never fetched, CMake fails immediately and prints the command that fixes it, instead of reporting a missing header at compile time. Sources and pinned commits of the four submodules are listed in `third_party/README.md`.

### Build options

- `IMAGEGL_LICENSE_ENFORCE` (default `ON`): every INVOKE requires a licchk-signed license next to the DLL, or at `$IMAGEGL_LICENSE_FILE`. Setting it to `OFF` compiles the whole check out of the binary, which is what local development builds use.

## Contract and version alignment

- The pinned SDK is **1.0.0**: wire protocol v1, plugin ABI v1, single entry point `ivPluginGetApiV1` (tag `sdk-v1.0.0`).
- That pin must equal the pin of `ImageViewApp/plugins/image-plugin-sdk` in the ImageViewer repository. Host and plugin speak one wire format, and a skew does not surface at compile time — it surfaces as a rejected handshake at runtime.
- A rejected load looks like `ivplugin-host: <path> exports no ivPluginGetApiV1 (SDK 1.0.0 contract)` with exit code 3. It means the DLL was built against the old contract, or is not this plugin, and has to be rebuilt against SDK 1.0.0.

## Using it from ImageViewer

Drop `imagegl_plugin.dll` into `plugins/imagegl/` of the ImageViewer build output and the host discovers and launches it. With the license gate enabled, put the signed `.lic` beside the DLL or point `IMAGEGL_LICENSE_FILE` at it.

End-to-end verification runs through `ivplugin-host` (drives this plugin directly) and `ImageViewTest` (exercises the full out-of-process path) in the ImageViewer repository.

## License gate details

Key generation, how to build the signing CLI and why you should not run `licchk genkey` casually are documented in the `licchk` section of `third_party/README.md`. In short: `license/licchk_key.inc` holds the public key only, the matching private key is never committed, and regenerating the pair invalidates every license already issued.

## Related documents

- `third_party/README.md` — submodule inventory, pin policy, licchk mechanics
- SDK `README.md` — contract layers and ABI rules
- SDK `docs/plugin-contract-design.md` — design reference for the out-of-process contract
- ImageViewer `doc/imageviewer-plugin-design.md` — host-side layering, transport and threading model
