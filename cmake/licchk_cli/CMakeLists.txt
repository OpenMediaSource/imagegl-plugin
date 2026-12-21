# Build the licchk CLI for the host architecture, not for the plugin target.
#
# The CLI is a build-time signing tool: it must run on the machine performing
# the build and has to embed the same generated header (magic and public key)
# as the plugin. Configure this project with a native compiler (on Windows,
# -A x64 even when the plugin is cross-compiled for ARM64).
#
# Inputs:
#   LICCHK_SOURCE      path to third_party/licchk/licchk.c
#   LICCHK_INCLUDE_DIR directory containing the generated licchk.h
#   LICCHK_OUTPUT_DIR  destination directory for the CLI (out/)

cmake_minimum_required(VERSION 3.16)
project(licchk_cli LANGUAGES C)

foreach(required LICCHK_SOURCE LICCHK_INCLUDE_DIR LICCHK_OUTPUT_DIR)
    if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
        message(FATAL_ERROR "${required} is required")
    endif()
endforeach()
if(NOT EXISTS "${LICCHK_SOURCE}")
    message(FATAL_ERROR "LICCHK_SOURCE does not exist: ${LICCHK_SOURCE}")
endif()
if(NOT EXISTS "${LICCHK_INCLUDE_DIR}/licchk.h")
    message(FATAL_ERROR
        "Generated header not found at ${LICCHK_INCLUDE_DIR}/licchk.h; "
        "build the licchk_header target first")
endif()

# quoted #include "licchk.h" from licchk.c resolves next to the source first.
# Keep the copied source in its own directory so the generated header is found
# through LICCHK_INCLUDE_DIR instead of the upstream placeholder in the submodule.
configure_file("${LICCHK_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/licchk.c" COPYONLY)

add_executable(licchk_cli "${CMAKE_CURRENT_BINARY_DIR}/licchk.c")
target_include_directories(licchk_cli PRIVATE "${LICCHK_INCLUDE_DIR}")
if(MSVC)
    # Patch the copied source in the build directory (third_party stays
    # pristine): MSVC does not define __WIN32__, so upstream genkey falls into
    # the /dev/urandom branch and fails; forcing __WIN32__ selects the weak
    # srand(time(NULL))/rand() fallback, which must never be used to generate
    # RSA key material. Replace it with rand_s() (CNG/BCryptGenRandom-backed).
    target_compile_definitions(licchk_cli PRIVATE __inline__=inline __WIN32__=1 _CRT_RAND_S=1)
    target_compile_options(licchk_cli PRIVATE /w)
    file(READ "${CMAKE_CURRENT_BINARY_DIR}/licchk.c" licchk_source)
    string(REPLACE "\r\n" "\n" licchk_source "${licchk_source}")
    set(licchk_weak_rng [[#ifdef __WIN32__
    int r;
    size_t i, j;
    (void)p_rng;
    srand(time(NULL));
    for(i = 0; i < output_len; i += j) {
        r = rand();
        j = i + 4 > output_len ? output_len - i : 4;
        memcpy(&output[i], &r, j);
    }
#else]])
    set(licchk_strong_rng [[#ifdef __WIN32__
    size_t i, j;
    (void)p_rng;
    for(i = 0; i < output_len; i += j) {
        unsigned int rnd = 0;
        if(rand_s(&rnd) != 0)
            return MBEDTLS_ERR_CTR_DRBG_ENTROPY_SOURCE_FAILED;
        j = i + 4 > output_len ? output_len - i : 4;
        memcpy(&output[i], &rnd, j);
    }
#else]])
    string(FIND "${licchk_source}" "${licchk_weak_rng}" licchk_weak_pos)
    if(licchk_weak_pos EQUAL -1)
        message(FATAL_ERROR
            "licchk.c: expected RNG block not found; upstream changed, review "
            "the genkey entropy patch in cmake/licchk_cli/CMakeLists.txt")
    endif()
    string(REPLACE "${licchk_weak_rng}" "${licchk_strong_rng}"
        licchk_source "${licchk_source}")
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/licchk.c" "${licchk_source}")
else()
    target_compile_options(licchk_cli PRIVATE -w)
endif()

set_target_properties(licchk_cli PROPERTIES
    OUTPUT_NAME "licchk"
    RUNTIME_OUTPUT_DIRECTORY "${LICCHK_OUTPUT_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${LICCHK_OUTPUT_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${LICCHK_OUTPUT_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${LICCHK_OUTPUT_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${LICCHK_OUTPUT_DIR}")
