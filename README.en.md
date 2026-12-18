# ImageGLPlugin

The GPU-accelerated image plugin for ImageViewer, built as an **out-of-process plugin**: the host loads `imagegl_plugin.dll` in a dedicated sandbox process, handshakes through the single exported entry point `ivPluginGetApiV1`, and then calls the resulting C ABI once per operation. Every call carries an opcode, a fixed-layout config block and one or more image buffers.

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

The capability mask advertised in `IvpPluginInfo` matches this table one-to-one (all nine `IVP_CAP_*` bits). `IvpPluginInfo.name` is the informational plugin name `imageviewer.gpu`, version `1.0.0`; a manifest entry ID is chosen by host configuration (the legacy ID is `imagegl`, which the manifest examples keep).

## Layout

```
src/                        ImageGL stage implementations + imagegl_plugin_entry.cpp
shaders/                    .vert / .frag / .glsl sources
tools/procshaders.py        Emits src/shaders_string.cpp at build time
tools/gen_licchk_header.py  Generates the configured licchk header at build time
tools/sign_release_license.cmake   Signs the bundled license on Release builds
tools/bundle_release_licenses.cmake Copies customer licenses into Release output
utils/                      Logging and performance counters
docs/license-issuance.md    Internal license issuance runbook (genkey / signing / deployment)
license/licchk_key.inc      Public key block for the license gate
license/licchk.key.v1.0.0   Signing key, committed; used only by the Release signing step
license/licchk.key.template Private-key format template (placeholders, not usable)
third_party/                glfw / glad / licchk / image-plugin-sdk submodules
```

There is no copy of `imagegl/*.h` under `src/`: the stage API is owned by the SDK submodule and this repository only implements it.

## Building

Requires CMake 3.16+, Visual Studio 2022 (x64) and Python 3. The shader string table and the configured licchk header are both generated at build time, so a missing Python fails the generation step.

```sh
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive

cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target imagegl_plugin
```

The result is `build/Release/imagegl_plugin.dll`. The same sources also build the static `ImageGL` archive (the plain library form, without the plugin entry point and the license gate).

When a submodule was never fetched, CMake fails immediately and prints the command that fixes it, instead of reporting a missing header at compile time. Sources and pinned commits of the four submodules are listed in `third_party/README.md`.

### Build options

- `IMAGEGL_LICENSE_ENFORCE` (default `ON`): every INVOKE requires a licchk-signed license next to the DLL, or at `$IMAGEGL_LICENSE_FILE`. Setting it to `OFF` compiles the whole check out of the binary, which is what local development builds use.
- `IMAGEGL_LICENSE_KEY` (default `license/licchk.key.v1.0.0`) and `IMAGEGL_LICCHK_EXE` (default `out/licchk.exe`): inputs of the Release signing step; if either is missing the step is skipped and says so in the configure output.
- `IMAGEGL_LICENSE_DIR` (default `license/issued`): Release builds copy `*.lic` from this directory next to the DLL, replacing the bundled license; the signing key itself is never copied into the output.

## Contract and version alignment

- The pinned SDK is **1.1.0** (tag `sdk-v1.1.0`): wire protocol v1, plugin ABI v1, single entry point `ivPluginGetApiV1`. Compared with 1.0.0 it only moved the transport extension bits (streaming output, shared arena, `IVP_MSG_ATTACH`) out of the client repository into the contract's `imageplugin/wire_ext.h`; layouts and handshake rules are unchanged.
- That pin must equal the pin of `ImageViewApp/plugins/image-plugin-sdk` in the ImageViewer repository. Host and plugin speak one wire format, and a skew does not surface at compile time — it surfaces as a rejected handshake at runtime.
- A rejected load looks like `ivplugin-host: <path> exports no ivPluginGetApiV1` with exit code 3. It means the DLL was built against another contract generation, or is not this plugin, and has to be rebuilt against the pinned SDK.

## Using it from ImageViewer

Build and unpack the bundle produced by `package_imagegl_plugin`. Whether `<exe>/plugins/plugins.conf` exists determines how the host discovers plugins:

- **No `plugins/plugins.conf`**: copy the bundle's `plugins/` directory into the ImageViewer installation next to `ImageViewerApp.exe`; legacy discovery finds `<exe>/plugins/imagegl/` and launches the sandbox. Unpacking the whole bundle into a subdirectory of the installation also works (`<exe>/<bundle>/plugins/imagegl/` is checked), and `IMAGEVIEWER_PLUGIN_DIR` can point at the plugin directory.
- **Existing `plugins/plugins.conf`**: discovery is manifest-only and legacy directory lookup is skipped. Copy the DLL and `.lic` from `plugins/imagegl/` and merge the `[imagegl]` section from the bundle's `plugins.conf.example` into the existing manifest. Do not overwrite the existing file with a bundle file; the bundle does not ship an active `plugins/plugins.conf`. Manifest `path` values resolve relative to the `ImageViewerApp.exe` directory; if the bundle is unpacked under a subdirectory, include that directory in `path` (copying `plugins/imagegl/` directly is recommended).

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
- Each manifest entry starts its own sandbox process and GL context, with separate memory and VRAM cost. Normally register one `imagegl` entry rather than registering the same DLL under multiple IDs. All sandboxes can share the `imagegl_plugin.lic` beside the DLL, or use `IMAGEGL_LICENSE_FILE` to point at one license file. With the license gate enabled, the `.lic` must sit beside the DLL or be named by `IMAGEGL_LICENSE_FILE`.

End-to-end verification runs through `ivplugin-host` (drives this plugin directly) and the `ivplugin-client` tests (multi-plugin manifest discovery and dispatch) in the ImageViewer repository; `ImageViewTest` keeps the CPU-path suites.

## License gate and issuance

The plugin embeds only the public key from `license/licchk_key.inc`: it can verify a license but cannot mint one. Every INVOKE requires `imagegl_plugin.lic` next to the DLL, or the file named by `IMAGEGL_LICENSE_FILE` (`src/license_check.cpp`).

Release builds sign the bundled license automatically: the committed key `license/licchk.key.v1.0.0` signs text carrying `product=imagegl-plugin` (plus `licensee`, `version` and `issued` for the build), producing `imagegl_plugin.lic` next to the DLL and the same bytes named `license.lic` for the release package. The key exists only under a temporary name for the duration of the signing command and is deleted afterwards.

Keeping the key in the repository is what makes a release build self-contained; the trade-off is that anyone able to read the repository can also sign a valid license. The repository stays internal and issuance stays recorded per [`docs/license-issuance.md`](docs/license-issuance.md); if the key leaks, the only remedy is to `genkey` again and re-sign every license in use.

## Related documents

- `docs/license-issuance.md` — internal license issuance and key-rotation runbook
- `third_party/README.md` — submodule inventory, pin policy, licchk mechanics
- SDK `README.md` — contract layers and ABI rules
- SDK `docs/plugin-contract-design.md` — design reference for the out-of-process contract
- ImageViewer `doc/imageviewer-plugin-design.md` — host-side layering, transport and threading model
