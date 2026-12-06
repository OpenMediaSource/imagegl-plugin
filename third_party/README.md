# third_party

Third-party code is consumed as git submodules. Nothing under this directory is
tracked by this repository any more: each subdirectory is a gitlink pinned to one
commit, so a checkout has to fetch them explicitly.

```sh
git clone https://gitee.com/OpenMedia/imagegl-plugin.git
cd imagegl-plugin
git submodule update --init --recursive
```

`CMakeLists.txt` fails with an explicit message when one of these directories is
present but empty, instead of reporting a missing header later.

## Submodules

| Path | Upstream | Pinned commit |
| --- | --- | --- |
| `third_party/glfw` | https://gitee.com/open-linux/glfw.git | `b00e6a8a88ad1b60c0a045e696301deb92c9a13e` |
| `third_party/glad` | https://gitee.com/open-linux/glad.git | `bee35e3e75ae775b6de7def48629c1e48c45b55b` |
| `third_party/licchk` | https://gitee.com/open-linux/licchk.git | `985ece4f1f025f5052bc7bd1e511d2b679580408` |
| `third_party/image-plugin-sdk` | https://gitee.com/OpenMedia/image-plugin-sdk.git | `43caf9ab411c366f559714bcacf2b5d8e9a4ae13` |

`glfw` is upstream master past 3.4 (`project(GLFW VERSION 3.5.0)`); `glad` holds
the generated 0.1.36 GL 3.3 core output (headers plus `src/glad.c`), so nothing
generates it during the build; `licchk` is a straight mirror of
`gitlab.com/bztsrc/licchk` at the same commit.

The pins match `ThirdParty/glfw` and `ThirdParty/glad` in the ImageViewer
repository, which is why the two copies build identically.

`image-plugin-sdk` is not third-party code: it is the contract this plugin
implements. It owns the plugin ABI (`imageplugin/`) *and* the ImageGL stage API
(`imagegl/`), which is why `src/` carries no copy of those declarations. Its pin
must stay equal to the submodule pin in the ImageViewer repository
(`ImageViewApp/plugins/image-plugin-sdk`): the host and the plugin speak one wire
format, and a skew between the two shows up as a rejected handshake at runtime
rather than a build error.

The pinned SDK is release **1.0.0**: wire protocol v1, plugin ABI v1, single
entry point `ivPluginGetApiV1` (tag `sdk-v1.0.0`). The plugin exports exactly
that symbol; a host built against an older contract fails the handshake with a
named error instead of silently degrading.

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
build sign the license that ships next to the DLL (`tools/sign_release_license.cmake`,
see `tools/` and `CMakeLists.txt`). The trade-off is deliberate - anyone able to
read this repository can sign a license that the plugin accepts. `license/licchk.key.template`
is only the format reference and is never usable.

`licchk genkey` writes a new pair and rewrites the header configuration block, so
running it again invalidates every license already issued. It also changes the
public key, which means `license/licchk_key.inc` has to be refreshed and the DLL
rebuilt afterwards; do not regenerate the pair just to "rotate" it unless you
intend to re-sign everything.

### Building the signing CLI

The CLI (`third_party/licchk/licchk.c`) is not part of the build. Compile it
outside the submodule so the checkout stays clean, against the *generated*
header - `licchk verify` needs the same magic the plugin was built with:

```sh
cmake -S . -B build -A x64
cmake --build build --target imagegl_plugin

cmake -E copy third_party/licchk/licchk.c build/licchk/licchk.c
cl /nologo /w /D__inline__=inline /Ibuild/licchk build/licchk/licchk.c /Fe:out/licchk.exe
```

Use `out/licchk.exe` from a VS developer prompt:

```sh
out/licchk.exe sign  path/to/imagegl_plugin.lic
out/licchk.exe verify path/to/imagegl_plugin.lic
```

### Issuing licenses

The full internal runbook - first-time key generation, private-key backup,
public-key refresh, day-to-day signing, re-keying and troubleshooting - is in
[`../docs/license-issuance.md`](../docs/license-issuance.md). This section stays
the reference for how licchk is wired into the build; use the runbook when
actually issuing a license.
