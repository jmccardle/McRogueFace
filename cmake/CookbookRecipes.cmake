# The cookbook launcher's recipes (#720). src/scripts/cookbook/manifest.txt is the one list:
# `kind | category | title | name` per line. A `recipe` is tests/snippets/<name>.py, the file
# the docs site shows and the suite tests; the build copies it, unchanged, to
# scripts/cookbook/recipes/<name>.py. Nothing else puts a recipe anywhere, and there is no
# copy in the source tree. A `demo` is src/scripts/cookbook/demos/<name>.py, already part of
# src/scripts.
#
#   MCRF_COOKBOOK_RECIPES                    the listed recipe names, in menu order
#   mcrf_cookbook_recipe_commands(out dir)   COMMANDs that put exactly those files in
#                                            `dir`/cookbook/recipes (`dir` is a scripts/ that
#                                            was just replaced by a copy of src/scripts)
#   MCRF_COOKBOOK_PRELOADS                   the same files as --preload-file options, for a
#                                            web build that preloads src/scripts as /scripts
#
# A listed file that is missing, a recipe whose snippet is not `status=ok`, or a line the
# launcher would reject (cookbook/launcher.py parse_manifest has the same grammar) is a
# configure error.

set(MCRF_COOKBOOK_MANIFEST "${CMAKE_SOURCE_DIR}/src/scripts/cookbook/manifest.txt")
set(MCRF_SNIPPETS_DIR "${CMAKE_SOURCE_DIR}/tests/snippets")
# Editing the list re-runs the configure step.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${MCRF_COOKBOOK_MANIFEST}")

file(STRINGS "${MCRF_COOKBOOK_MANIFEST}" _mcrf_cookbook_lines)
set(MCRF_COOKBOOK_RECIPES "")
set(_mcrf_cookbook_demos "")
foreach(_line IN LISTS _mcrf_cookbook_lines)
    string(STRIP "${_line}" _line)
    if(_line STREQUAL "" OR _line MATCHES "^#")
        continue()
    endif()
    # kind | category | title | name. A `;`, `[` or `]` never gets here whole (they are CMake
    # list syntax, so file(STRINGS) splits or joins the line) and fails this match.
    if(NOT _line MATCHES "^(recipe|demo) *\\| *[^|\\\\\"]+\\| *[^|\\\\\"]+\\| *([A-Za-z0-9_]+)$")
        message(FATAL_ERROR "src/scripts/cookbook/manifest.txt: '${_line}' is not "
                            "`recipe|demo | category | title | name`")
    endif()
    set(_kind "${CMAKE_MATCH_1}")
    set(_name "${CMAKE_MATCH_2}")
    if(_kind STREQUAL "recipe")
        set(_file "${MCRF_SNIPPETS_DIR}/${_name}.py")
        if(NOT EXISTS "${_file}" OR IS_DIRECTORY "${_file}")
            message(FATAL_ERROR "src/scripts/cookbook/manifest.txt lists recipe '${_name}', but "
                                "tests/snippets/${_name}.py is not a file in this tree")
        endif()
        file(STRINGS "${_file}" _header LIMIT_COUNT 1)
        if(NOT "${_header}" MATCHES "^# mcrf: .*status=ok")
            message(FATAL_ERROR "src/scripts/cookbook/manifest.txt lists recipe '${_name}', but "
                                "tests/snippets/${_name}.py is not stamped status=ok")
        endif()
        if(_name IN_LIST MCRF_COOKBOOK_RECIPES)
            message(FATAL_ERROR "src/scripts/cookbook/manifest.txt lists recipe '${_name}' twice")
        endif()
        list(APPEND MCRF_COOKBOOK_RECIPES "${_name}")
    else()
        if(NOT EXISTS "${CMAKE_SOURCE_DIR}/src/scripts/cookbook/demos/${_name}.py")
            message(FATAL_ERROR "src/scripts/cookbook/manifest.txt lists demo '${_name}', but "
                                "src/scripts/cookbook/demos/${_name}.py is not a file in this tree")
        endif()
        if(_name IN_LIST _mcrf_cookbook_demos)
            message(FATAL_ERROR "src/scripts/cookbook/manifest.txt lists demo '${_name}' twice")
        endif()
        list(APPEND _mcrf_cookbook_demos "${_name}")
    endif()
endforeach()
if(NOT MCRF_COOKBOOK_RECIPES)
    message(FATAL_ERROR "src/scripts/cookbook/manifest.txt lists no recipes")
endif()
if(EXISTS "${CMAKE_SOURCE_DIR}/src/scripts/cookbook/recipes")
    message(FATAL_ERROR "src/scripts/cookbook/recipes exists: recipes have one source, "
                        "tests/snippets/, and are copied by the build. Remove the directory.")
endif()
list(LENGTH MCRF_COOKBOOK_RECIPES _mcrf_recipe_count)
list(LENGTH _mcrf_cookbook_demos _mcrf_demo_count)
message(STATUS "Cookbook launcher: ${_mcrf_recipe_count} recipes from tests/snippets, "
               "${_mcrf_demo_count} demos (src/scripts/cookbook/manifest.txt)")

# A listed snippet deleted since the configure step fails the copy, so the build.
function(mcrf_cookbook_recipe_commands out_var dir)
    set(dest "${dir}/cookbook/recipes")
    set(_commands COMMAND ${CMAKE_COMMAND} -E make_directory "${dest}")
    foreach(_name IN LISTS MCRF_COOKBOOK_RECIPES)
        list(APPEND _commands COMMAND ${CMAKE_COMMAND} -E copy
             "${MCRF_SNIPPETS_DIR}/${_name}.py" "${dest}/${_name}.py")
    endforeach()
    set(${out_var} ${_commands} PARENT_SCOPE)
endfunction()

set(MCRF_COOKBOOK_PRELOADS "")
foreach(_name IN LISTS MCRF_COOKBOOK_RECIPES)
    list(APPEND MCRF_COOKBOOK_PRELOADS
         "--preload-file=${MCRF_SNIPPETS_DIR}/${_name}.py@/scripts/cookbook/recipes/${_name}.py")
endforeach()
