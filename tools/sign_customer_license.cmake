# Sign a customer license for the imagegl plugin.
#
# The manual flow in docs/license-issuance.md section 5.2 works, but it asks
# the issuer to hand-write the payload, and a typo there (e.g. "expires :" or
# a stray space) silently changes the license semantics at the customer's
# machine. This script generates the payload from parameters, lints it against
# the same pairing rules the plugin enforces, signs it, and verifies the
# result before handing it back.
#
# Usage (PowerShell):
#   cmake -P tools/sign_customer_license.cmake ^
#     -DKEY_FILE=license/licchk.key.v1.0.0 ^
#     -DLICCHK_EXE=out/licchk.exe ^
#     -DLICENSEE="ACME" ^
#     -DEXPIRES=2027-12-31 ^
#     -DOUT_FILE=imagegl_plugin.lic
#
# Inputs:
#   KEY_FILE    versioned private key (required)
#   LICCHK_EXE  signing CLI built against the generated header (required)
#   LICENSEE    customer identifier written into the payload (required)
#   EXPIRES     optional expiry date YYYY-MM-DD:
#                 given   -> type=term,    expires=<EXPIRES>
#                 absent  -> type=perpetual, no expires field
#               Defined but empty is rejected instead of silently becoming
#               perpetual.
#   PRODUCT     product tag the license must carry (default imagegl-plugin)
#   VERSION     plugin version recorded in the payload; informational only,
#               the runtime never checks it (optional, line omitted when unset)
#   OUT_FILE    where the signed license is written (default
#               imagegl_plugin.lic in the current directory)
#
# The CLI reads 'licchk.key' from its working directory, so the key is copied
# into a scratch directory under a fixed name, used there, and deleted again -
# the private key must never end up as a leftover artifact.

cmake_minimum_required(VERSION 3.15)

if(NOT DEFINED KEY_FILE)
    message(FATAL_ERROR "sign customer license: KEY_FILE is required")
endif()
if(NOT EXISTS "${KEY_FILE}")
    message(FATAL_ERROR "sign customer license: no private key at ${KEY_FILE}")
endif()
if(NOT DEFINED LICCHK_EXE)
    message(FATAL_ERROR "sign customer license: LICCHK_EXE is required")
endif()
if(NOT EXISTS "${LICCHK_EXE}")
    message(FATAL_ERROR
        "sign customer license: no signing CLI at ${LICCHK_EXE}; "
        "build it as described in docs/license-issuance.md section 4")
endif()
# execute_process runs with WORKING_DIRECTORY set to the scratch dir, so a
# relative CLI path must be pinned to the invocation directory first.
get_filename_component(LICCHK_EXE "${LICCHK_EXE}" ABSOLUTE)
if(NOT DEFINED LICENSEE OR LICENSEE STREQUAL "")
    message(FATAL_ERROR "sign customer license: LICENSEE is required")
endif()

if(NOT DEFINED PRODUCT OR PRODUCT STREQUAL "")
    set(PRODUCT "imagegl-plugin")
endif()

if(DEFINED EXPIRES AND EXPIRES STREQUAL "")
    message(FATAL_ERROR
        "sign customer license: EXPIRES is defined but empty; "
        "drop it for a perpetual license or give a YYYY-MM-DD date")
endif()

set(_type "perpetual")
set(_expires "")
set(_version "")
if(DEFINED VERSION AND NOT VERSION STREQUAL "")
    set(_version "version=${VERSION}\n")
endif()
if(DEFINED EXPIRES)
    # Same shape check the plugin applies: four digits, two, two. Month/day
    # range errors (2027-02-31) are caught by the plugin's ParseIsoDate, and
    # licchk verify here confirms the signed file is well-formed overall.
    if(NOT EXPIRES MATCHES "^[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]$")
        message(FATAL_ERROR
            "sign customer license: EXPIRES must be YYYY-MM-DD, got \"${EXPIRES}\"")
    endif()
    set(_type "term")
    set(_expires "expires=${EXPIRES}\n")
endif()

string(TIMESTAMP _issued "%Y-%m-%d")

get_filename_component(_out_abs "${OUT_FILE}" ABSOLUTE
                       BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
get_filename_component(_out_dir "${_out_abs}" DIRECTORY)
set(_work "${_out_dir}/.license-sign")
file(REMOVE_RECURSE "${_work}")
file(MAKE_DIRECTORY "${_work}")
configure_file("${KEY_FILE}" "${_work}/licchk.key" COPYONLY)

file(WRITE "${_work}/imagegl_plugin.lic"
    "product=${PRODUCT}\n"
    "licensee=${LICENSEE}\n"
    "${_version}"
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
    message(FATAL_ERROR "sign customer license: signing failed (${_result}): ${_log}")
endif()

# The CLI's verify only proves the signature matches the key compiled into it;
# the final authority is the plugin loading the file. Still worth running: it
# catches a stale CLI / key mismatch before the file ships.
execute_process(
    COMMAND "${LICCHK_EXE}" verify imagegl_plugin.lic
    WORKING_DIRECTORY "${_work}"
    RESULT_VARIABLE _result
    OUTPUT_VARIABLE _stdout
    ERROR_VARIABLE _stderr)
string(STRIP "${_stdout}${_stderr}" _log)
if(NOT _result EQUAL 0)
    file(REMOVE_RECURSE "${_work}")
    message(FATAL_ERROR "sign customer license: verify failed (${_result}): ${_log}")
endif()

configure_file("${_work}/imagegl_plugin.lic" "${_out_abs}" COPYONLY)
file(REMOVE_RECURSE "${_work}")

message(STATUS "sign customer license: ${_type} license for ${LICENSEE} -> ${_out_abs}")
