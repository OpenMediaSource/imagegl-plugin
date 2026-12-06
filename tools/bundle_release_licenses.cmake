if(NOT CFG STREQUAL "Release")
    return()
endif()

if(NOT IS_DIRECTORY "${SRC_DIR}")
    message(STATUS "licenses: directory not found: ${SRC_DIR}")
    return()
endif()

file(GLOB _licenses "${SRC_DIR}/*.lic")
if(NOT _licenses)
    message(STATUS "licenses: no .lic files in ${SRC_DIR}")
    return()
endif()

foreach(_lic IN LISTS _licenses)
    get_filename_component(_name "${_lic}" NAME)
    file(COPY "${_lic}" DESTINATION "${DEST_DIR}")
    message(STATUS "licenses: copied ${_name} to ${DEST_DIR}")
endforeach()

if(NOT EXISTS "${DEST_DIR}/imagegl_plugin.lic")
    message(STATUS
        "licenses: no imagegl_plugin.lic in output; "
        "rename the intended license or set IMAGEGL_LICENSE_FILE at runtime")
endif()
