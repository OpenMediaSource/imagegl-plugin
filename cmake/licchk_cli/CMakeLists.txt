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
    target_compile_definitions(licchk_cli PRIVATE __inline__=inline)
    target_compile_options(licchk_cli PRIVATE /w)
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
