# The engine's assets (#717). cmake/engine_assets.txt is the one list; everything that puts
# engine assets anywhere takes them from MCRF_ENGINE_ASSETS, never from a copy of assets/.
#
#   MCRF_ENGINE_ASSETS                      the listed paths, relative to assets/
#   mcrf_engine_assets_commands(out dir)    COMMANDs that replace `dir`/assets with exactly the
#                                           list, and write `dir`/engine_assets.txt: the list
#                                           that was copied, which package-engine checks the
#                                           build's assets/ against (runtime.check_engine_assets)

set(MCRF_ENGINE_ASSETS_LIST "${CMAKE_SOURCE_DIR}/cmake/engine_assets.txt")
# Editing the list re-runs the configure step.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MCRF_ENGINE_ASSETS_LIST}")

file(STRINGS "${MCRF_ENGINE_ASSETS_LIST}" _mcrf_asset_lines)
set(MCRF_ENGINE_ASSETS "")
foreach(_line IN LISTS _mcrf_asset_lines)
    string(STRIP "${_line}" _line)
    if(_line STREQUAL "" OR _line MATCHES "^#")
        continue()
    endif()
    # The same rules, as strict, as mcrf_project.runtime.parse_asset_list: forward slashes
    # only, not absolute, no empty, `.` or `..` component (no `./x`, `a//b`, trailing slash).
    if(_line MATCHES "\\\\")
        message(FATAL_ERROR "cmake/engine_assets.txt: '${_line}' has a backslash: asset paths use forward slashes")
    endif()
    if(_line MATCHES "^/" OR _line MATCHES "^[A-Za-z]:")
        message(FATAL_ERROR "cmake/engine_assets.txt: '${_line}' is absolute: asset paths are relative to assets/")
    endif()
    if(_line MATCHES "(^|/)(\\.\\.?)?(/|$)")
        message(FATAL_ERROR "cmake/engine_assets.txt: '${_line}' has an empty, '.' or '..' component: "
                            "write the plain path from assets/ to the file")
    endif()
    if(NOT EXISTS "${CMAKE_SOURCE_DIR}/assets/${_line}" OR IS_DIRECTORY "${CMAKE_SOURCE_DIR}/assets/${_line}")
        message(FATAL_ERROR "cmake/engine_assets.txt lists '${_line}', but assets/${_line} "
                            "is not a file in this tree")
    endif()
    if(_line IN_LIST MCRF_ENGINE_ASSETS)
        message(FATAL_ERROR "cmake/engine_assets.txt lists '${_line}' twice")
    endif()
    list(APPEND MCRF_ENGINE_ASSETS "${_line}")
endforeach()
if(NOT MCRF_ENGINE_ASSETS)
    message(FATAL_ERROR "cmake/engine_assets.txt lists no assets")
endif()
# What the copy commands leave beside the binary: the list as read here.
set(MCRF_ENGINE_ASSETS_MANIFEST "${CMAKE_BINARY_DIR}/CMakeFiles/engine_assets.txt")
string(REPLACE ";" "\n" _mcrf_manifest "${MCRF_ENGINE_ASSETS}")
file(WRITE "${MCRF_ENGINE_ASSETS_MANIFEST}"
     "# The engine assets this build copied (from cmake/engine_assets.txt). Generated.\n${_mcrf_manifest}\n")
list(LENGTH MCRF_ENGINE_ASSETS _mcrf_asset_count)
message(STATUS "Engine assets: ${_mcrf_asset_count} files (cmake/engine_assets.txt)")

# `dest` is replaced, not merged: copy_directory never deletes, so a file dropped from the
# list (or left by an older build that copied all of assets/) would stay and be packaged.
# A listed file deleted since the configure step fails the copy, so the build.
function(mcrf_engine_assets_commands out_var dir)
    set(dest "${dir}/assets")
    set(_commands COMMAND ${CMAKE_COMMAND} -E remove_directory "${dest}"
                  COMMAND ${CMAKE_COMMAND} -E copy "${MCRF_ENGINE_ASSETS_MANIFEST}" "${dir}/engine_assets.txt")
    set(_dirs "")
    foreach(_asset IN LISTS MCRF_ENGINE_ASSETS)
        get_filename_component(_dir "${dest}/${_asset}" DIRECTORY)
        if(NOT _dir IN_LIST _dirs)
            list(APPEND _dirs "${_dir}")
            list(APPEND _commands COMMAND ${CMAKE_COMMAND} -E make_directory "${_dir}")
        endif()
        list(APPEND _commands COMMAND ${CMAKE_COMMAND} -E copy
             "${CMAKE_SOURCE_DIR}/assets/${_asset}" "${dest}/${_asset}")
    endforeach()
    set(${out_var} ${_commands} PARENT_SCOPE)
endfunction()
