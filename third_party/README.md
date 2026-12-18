# third_party

Third-party code is consumed as git submodules. Nothing under this directory is
tracked by this repository any more: each subdirectory is a gitlink pinned to one
commit, so a checkout has to fetch them explicitly.

```sh
git clone https://github.com/OpenMediaSource/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive
```

`CMakeLists.txt` fails with an explicit message when one of these directories is
present but empty, instead of reporting a missing header later.

## Submodules

| Path | Upstream | Pinned commit |
| --- | --- | --- |
| `third_party/glfw` | https://github.com/OpenMediaSource/glfw.git | `b00e6a8a88ad1b60c0a045e696301deb92c9a13e` |
| `third_party/glad` | https://github.com/OpenMediaSource/glad.git | `bee35e3e75ae775b6de7def48629c1e48c45b55b` |
| `third_party/licchk` | https://github.com/OpenMediaSource/licchk.git | `985ece4f1f025f5052bc7bd1e511d2b679580408` |
| `third_party/image-plugin-sdk` | https://github.com/OpenMediaSource/image-plugin-sdk.git | `380d171ac1513af5757265b418ad4ded0e40883c` |

Every entry resolves on GitHub; the project keeps its code there rather than on
Gitee mirrors.

`glfw` is upstream master past 3.4 (`project(GLFW VERSION 3.5.0)`); `glad` holds
the generated 0.1.36 GL 3.3 core output (headers plus `src/glad.c`), so nothing
generates it during the build; `licchk` is a straight mirror of the MIT upstream
`gitlab.com/bztsrc/licchk` (same commits, so the pin and its history survive the
move), re-published as `OpenMediaSource/licchk` and pinned at the same commit.

The pins match `ThirdParty/glfw` and `ThirdParty/glad` in the ImageViewer
repository, which is why the two copies build identically.

`image-plugin-sdk` is not third-party code: it is the contract this plugin
implements. It owns the plugin ABI (`imageplugin/`) *and* the ImageGL stage API
(`imagegl/`), which is why `src/` carries no copy of those declarations. Its pin
must stay equal to the submodule pin in the ImageViewer repository
(`ImageViewApp/plugins/image-plugin-sdk`): the host and the plugin speak one wire
format, and a skew between the two shows up as a rejected handshake at runtime
rather than a build error.

The pinned SDK is release **1.1.0** (tag `sdk-v1.1.0`): wire protocol v1, plugin
ABI v1, single entry point `ivPluginGetApiV1`. 1.1.0 only added
`imageplugin/wire_ext.h` — the negotiated transport extension bits (streaming
output, shared arena, `IVP_MSG_ATTACH`) that used to live in the client
repository — so layouts and handshake rules are unchanged from 1.0.0. The plugin
exports exactly that symbol; a host built against an older contract fails the
handshake with a named error instead of silently degrading.

Never edit a submodule in place: the change is not part of this repository, so
`git submodule update` silently discards it. Carry local customisation in this
repository instead.

## Upgrading a submodule

```sh
git -C third_party/glfw fetch origin
git -C third_party/glfw checkout <new-commit>
git add third_party/glfw
git commit -m "build(third_party): bump glfw to <new-commit>"
```

Then rebuild and run `ImageViewTest` from the ImageViewer repository, which
exercises the plugin through the out-of-process host.

## licchk

`licchk` is a single-header RSA library: `licchk.h` carries both the
implementation and a configuration block that `licchk genkey` rewrites with the
project's license magic and public key. The submodule keeps the upstream
placeholder (empty `LICMAGIC`, all-zero key), because those bytes identify this
plugin and must survive submodule updates.

The plugin's copy lives in `license/licchk_key.inc` and is spliced into a
generated header:

```
third_party/licchk/licchk.h  +  license/licchk_key.inc
        ->  <build>/licchk/licchk.h          (tools/gen_licchk_header.py)
```

`imagegl_plugin` compiles `src/licchk_bridge.c` against that generated header;
the bridge code itself is unchanged because the header is picked up through the
include path. The generation step only runs when `IMAGEGL_LICENSE_ENFORCE` is
`ON`, which is the default.

`license/licchk_key.inc` contains the *public* key only. The matching private key
is committed on purpose as `license/licchk.key.v1.0.0`: it is what lets a Release
build sign the license that ships next to the plugin shared library
(`tools/sign_release_license.cmake`, see `tools/` and `CMakeLists.txt`). The
trade-off is deliberate - anyone able to read this repository can sign a license
that the plugin accepts. `license/licchk.key.template` is only the format
reference and is never usable.

`licchk genkey` writes a new pair and rewrites the header configuration block, so
running it again invalidates every license already issued. It also changes the
public key, which means `license/licchk_key.inc` has to be refreshed and the DLL
rebuilt afterwards; do not regenerate the pair just to "rotate" it unless you
intend to re-sign everything.

### Building the signing CLI

The CLI (`third_party/licchk/licchk.c`) is a build-time host tool, not part of
the plugin target. It must be compiled for the machine running the build and
against the *generated* header - `licchk verify` needs the same magic and public
key the plugin was built with:

- `scripts/build_windows.cmd` builds the generated header, compiles the x64 host
  `out/licchk.exe` (even for the ARM64 cross build) and then builds/signs/packages.
- `docker/build_linux.sh` does the same inside the x64 builder container and
  produces `out/licchk` for both Linux architectures.

The helper project `cmake/licchk_cli/` copies `licchk.c` into its build tree so
`#include "licchk.h"` resolves against the generated header instead of the
upstream placeholder beside the submodule source. Manual host build after
generating the header:

```sh
cmake --build build-win-x64 --config Release --target licchk_header
cmake -S cmake/licchk_cli -B build-licchk -G "Visual Studio 17 2022" -A x64 \
  -DLICCHK_SOURCE=<repo>/third_party/licchk/licchk.c \
  -DLICCHK_INCLUDE_DIR=<repo>/build-win-x64/licchk \
  -DLICCHK_OUTPUT_DIR=<repo>/out
cmake --build build-licchk --config Release
```

Use `out/licchk.exe` from a VS developer prompt:

```sh
out/licchk.exe sign  path/to/imagegl_plugin.lic
out/licchk.exe verify path/to/imagegl_plugin.lic
```

On Linux the CLI is `out/licchk` (`licchk` in the Docker container). Pass its
path as `IMAGEGL_LICCHK_EXE` when configuring cross builds; the CLI runs on the
host and only reads/signs license files for the target output directory.

### Issuing licenses

The full internal runbook - first-time key generation, private-key backup,
public-key refresh, day-to-day signing, re-keying and troubleshooting - is in
[`../docs/license-issuance.md`](../docs/license-issuance.md). This section stays
the reference for how licchk is wired into the build; use the runbook when
actually issuing a license.
