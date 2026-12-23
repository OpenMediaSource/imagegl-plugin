#!/usr/bin/env bash
# Build imagegl-plugin macOS release bundles with one architecture per build.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ARCH="both"
LICENSE_EXPIRES="${IMAGEGL_LICENSE_EXPIRES:-}"

usage() {
    cat <<'EOF'
Usage: bash scripts/build_macos.sh [options]

Build imagegl-plugin macOS release bundles (one architecture per build):
  arm64    produce build-macos-arm64/dist/imagegl-plugin-macos-arm64-*.zip
  x86_64   produce build-macos-x64/dist/imagegl-plugin-macos-x64-*.zip

Options:
  --arch arm64|x86_64|both    Target architecture (default: both)
  --license-expires YYYY-MM-DD
                              Sign a term license expiring on that date
  -h, --help                  Show this help

Environment:
  IMAGEGL_LICENSE_KEY         Optional private key path used for Release signing
  IMAGEGL_LICENSE_DIR         Optional issued *.lic directory to bundle
  IMAGEGL_LICENSE_ENFORCE     Override the CMake option (default ON)
  CMAKE_OSX_DEPLOYMENT_TARGET Optional minimum macOS version (default 11.0)

Requires Xcode command-line tools (clang, codesign), CMake, Ninja or Make and
Python 3. Each architecture is configured separately; universal binaries are
not supported by the packaging target.
EOF
}

usage_error() {
    echo "error: $1" >&2
    echo "Run \"bash scripts/build_macos.sh --help\" for usage." >&2
    exit 2
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --arch)
            [[ $# -ge 2 ]] || usage_error "missing value for --arch"
            ARCH="$2"
            shift 2
            ;;
        --license-expires)
            [[ $# -ge 2 ]] || usage_error "missing value for --license-expires"
            LICENSE_EXPIRES="$2"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            usage_error "unknown argument: $1"
            ;;
    esac
done

case "${ARCH}" in
    arm64)
        BUILD_TARGETS=(arm64)
        ;;
    x86_64|x64|amd64)
        BUILD_TARGETS=(x86_64)
        ;;
    both)
        BUILD_TARGETS=(arm64 x86_64)
        ;;
    *)
        usage_error "invalid --arch value: ${ARCH}; expected arm64, x86_64 or both"
        ;;
esac

if [[ -n "${LICENSE_EXPIRES}" && ! "${LICENSE_EXPIRES}" =~ ^[0-9]{4}-[0-9]{2}-[0-9]{2}$ ]]; then
    usage_error "--license-expires must be YYYY-MM-DD, got '${LICENSE_EXPIRES}'"
fi

if [[ "$(uname -s)" != "Darwin" ]]; then
    echo "error: scripts/build_macos.sh must run on macOS" >&2
    exit 1
fi
for tool in cmake git python3 codesign; do
    if ! command -v "${tool}" >/dev/null 2>&1; then
        echo "error: required tool not found in PATH: ${tool}" >&2
        exit 1
    fi
done

if git -C "${ROOT}" rev-parse --git-dir >/dev/null 2>&1; then
    submodule_status="$(git -C "${ROOT}" submodule status --recursive 2>/dev/null || true)"
    if printf '%s\n' "${submodule_status}" | grep '^-' >/dev/null; then
        echo "error: uninitialized submodules detected. Run: git submodule update --init --recursive" >&2
        exit 1
    fi
fi

LICCHK_BUILD_DIR="${ROOT}/build-licchk"
LICCHK_OUTPUT_DIR="${ROOT}/out"
LICCHK_EXE="${LICCHK_OUTPUT_DIR}/licchk"

build_one() {
    local osx_arch="$1"
    local bundle_arch
    if [[ "${osx_arch}" == "arm64" ]]; then
        bundle_arch="macos-arm64"
    else
        bundle_arch="macos-x64"
    fi

    local build_dir="${ROOT}/build-${bundle_arch}"
    local configure_args=(
        -S "${ROOT}"
        -B "${build_dir}"
        -DCMAKE_BUILD_TYPE=Release
        "-DCMAKE_OSX_ARCHITECTURES=${osx_arch}"
        "-DIMAGEGL_LICCHK_EXE=${LICCHK_EXE}"
        "-DIMAGEGL_LICENSE_KEY=${IMAGEGL_LICENSE_KEY:-}"
        "-DIMAGEGL_LICENSE_DIR=${IMAGEGL_LICENSE_DIR:-${ROOT}/license/issued}"
        "-DIMAGEGL_LICENSE_EXPIRES=${LICENSE_EXPIRES}"
    )
    if [[ -n "${CMAKE_OSX_DEPLOYMENT_TARGET:-}" ]]; then
        configure_args+=("-DCMAKE_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}")
    fi
    if [[ -n "${IMAGEGL_LICENSE_ENFORCE:-}" ]]; then
        configure_args+=("-DIMAGEGL_LICENSE_ENFORCE=${IMAGEGL_LICENSE_ENFORCE}")
    fi

    echo "==> cmake ${configure_args[*]}"
    cmake "${configure_args[@]}"

    if grep -Eiq '^IMAGEGL_LICENSE_ENFORCE:BOOL=(ON|1|YES|TRUE|Y)$' \
        "${build_dir}/CMakeCache.txt"; then
        # The generated header embeds this plugin's public key; the host-native
        # signing CLI must compile against the same header before the plugin's
        # POST_BUILD license step can run.
        cmake --build "${build_dir}" --config Release --target licchk_header --parallel

        local cli_args=(
            -S "${ROOT}/cmake/licchk_cli"
            -B "${LICCHK_BUILD_DIR}"
            -DCMAKE_BUILD_TYPE=Release
            "-DCMAKE_OSX_ARCHITECTURES="
            "-DLICCHK_SOURCE=${ROOT}/third_party/licchk/licchk.c"
            "-DLICCHK_INCLUDE_DIR=${build_dir}/licchk"
            "-DLICCHK_OUTPUT_DIR=${LICCHK_OUTPUT_DIR}"
        )
        echo "==> cmake ${cli_args[*]}"
        cmake "${cli_args[@]}"
        cmake --build "${LICCHK_BUILD_DIR}" --config Release --parallel
        if [[ ! -x "${LICCHK_EXE}" ]]; then
            echo "error: licchk CLI was not produced at ${LICCHK_EXE}" >&2
            exit 1
        fi
    fi

    cmake --build "${build_dir}" --config Release --target package_imagegl_plugin --parallel

    local found=0
    local package
    for package in "${build_dir}"/dist/imagegl-plugin-"${bundle_arch}"-*.zip; do
        if [[ -e "${package}" ]]; then
            echo "package: ${package}"
            found=1
        fi
    done
    if [[ "${found}" -ne 1 ]]; then
        echo "error: no release package produced under ${build_dir}/dist" >&2
        exit 1
    fi
}

for target in "${BUILD_TARGETS[@]}"; do
    build_one "${target}"
done
