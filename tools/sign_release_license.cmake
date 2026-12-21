# Sign the license that ships with a Release build.
#
# Release artifacts must arrive with a usable license, otherwise the plugin
# refuses every INVOKE on a clean machine. The private key is NOT kept in this
# repository: maintainers host it in the private vault repo
# (OpenMediaSource/imagegl-license-office) and pass its path via KEY_FILE
# (IMAGEGL_LICENSE_KEY). Without the key this script does nothing and the
# build produces an unsigned plugin.
#
# The CLI reads 'licchk.key' from its working directory, so the key is copied
# into a scratch directory under a fixed name, used there, and deleted again -
# the private key must never end up as a publishable build artifact.
#
# Inputs:
#   CFG          build configuration ("Release" or "Debug"/"RelWithDebInfo"/...)
#   KEY_FILE     versioned private key
#   LICCHK_EXE   signing CLI built against the generated header
#   DEST_DIR     directory of the built plugin (license goes next to the DLL)
#   PRODUCT      product tag the license must carry
#   LICENSEE     licensee recorded in the license text
#   EXPIRES      optional YYYY-MM-DD expiry for a term license; empty or unset
#                signs a perpetual license (type=perpetual without expires=)
#   VERSION      plugin version recorded in the license text

if(NOT CFG STREQUAL "Release")
    return()
endif()

if(NOT EXISTS "${KEY_FILE}")
    message(STATUS "release license: no private key at ${KEY_FILE}; skipped")
    return()
endif()

if(NOT EXISTS "${LICCHK_EXE}")
    message(STATUS
        "release license: no signing CLI at ${LICCHK_EXE}; skipped. "
        "Build it as described in third_party/README.md")
    return()
endif()

set(_work "${DEST_DIR}/.license-sign")
file(REMOVE_RECURSE "${_work}")
file(MAKE_DIRECTORY "${_work}")
configure_file("${KEY_FILE}" "${_work}/licchk.key" COPYONLY)

string(TIMESTAMP _issued "%Y-%m-%d")
set(_type "perpetual")
set(_expires "")
if(DEFINED EXPIRES AND NOT EXPIRES STREQUAL "")
    if(NOT EXPIRES MATCHES "^[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]$")
        message(FATAL_ERROR
            "release license: EXPIRES must be YYYY-MM-DD, got \"${EXPIRES}\"")
    endif()
    set(_type "term")
    set(_expires "expires=${EXPIRES}\n")
endif()
# The type line is mandatory - the plugin rejects a payload without a
# recognized type instead of assuming one. A term license also carries the
# signed expiry date; a perpetual license must not.
file(WRITE "${_work}/imagegl_plugin.lic"
    "product=${PRODUCT}\n"
    "licensee=${LICENSEE}\n"
    "version=${VERSION}\n"
    "issued=${_issued}\n"
    "type=${_type}\n"
    "${_expires}")

execute_process(
    COMMAND "${LICCHK_EXE}" sign imagegl_plugin.lic
    WORKING_DIRECTORY "${_work}"
    RESULT_VARIABLE _result
    OUTPUT_VARIABLE _stdout
    ERROR_VARIABLE _stderr)
string(STRIP "${_stdout}${_stderr}" _log)

if(NOT _result EQUAL 0)
    file(REMOVE_RECURSE "${_work}")
    message(FATAL_ERROR
        "release license: signing failed (${_result}): ${_log}")
endif()

# 'imagegl_plugin.lic' is the fixed name the plugin loads from its own directory;
# 'license.lic' is the same bytes under the name used for the release package.
configure_file("${_work}/imagegl_plugin.lic"
               "${DEST_DIR}/imagegl_plugin.lic" COPYONLY)
configure_file("${_work}/imagegl_plugin.lic"
               "${DEST_DIR}/license.lic" COPYONLY)

# Drop the scratch key copy; only the signed license may survive the build.
file(REMOVE_RECURSE "${_work}")
