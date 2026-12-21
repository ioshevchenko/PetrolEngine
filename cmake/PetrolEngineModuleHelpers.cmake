include_guard()

# ---------------------------------------------------------------------------
# PetrolEngine SDK helpers for external dynamic modules
# ---------------------------------------------------------------------------

# petrol_add_module(<target>
#     ID <module-id>
#     MANIFEST <path/to/foo.module.json>
#     SOURCES <src1> [<src2> ...]
#     [OUTPUT_DIR <staging-root>]          # default: PETROL_MODULES_OUTPUT_DIR or CMAKE_RUNTIME_OUTPUT_DIRECTORY
#     [ASSETS_DIRS <dir1> [<dir2> ...]]    # directories copied beside the plugin (e.g. modes, shaders)
#     [RUNTIME_FILES <file1> [<file2> ...]]# extra runtime files copied beside the plugin (e.g. steam_api64.dll)
# )
function(petrol_add_module target)
    cmake_parse_arguments(ARG "" "ID;MANIFEST;OUTPUT_DIR" "SOURCES;ASSETS_DIRS;RUNTIME_FILES" ${ARGN})

    if(NOT ARG_ID)
        message(FATAL_ERROR "petrol_add_module(${target}): ID is required")
    endif()
    if(NOT ARG_SOURCES)
        message(FATAL_ERROR "petrol_add_module(${target}): SOURCES is required")
    endif()

    if(NOT ARG_OUTPUT_DIR)
        if(DEFINED PETROL_MODULES_OUTPUT_DIR AND NOT "${PETROL_MODULES_OUTPUT_DIR}" STREQUAL "")
            set(ARG_OUTPUT_DIR "${PETROL_MODULES_OUTPUT_DIR}")
        elseif(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
            set(ARG_OUTPUT_DIR "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
        else()
            set(ARG_OUTPUT_DIR "${CMAKE_BINARY_DIR}/bin")
        endif()
    endif()

    set(_module_dir "${ARG_OUTPUT_DIR}/modules/${ARG_ID}")

    add_library(${target} SHARED ${ARG_SOURCES})
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_link_libraries(${target} PRIVATE PetrolEngine::Engine)

    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "${target}"
        RUNTIME_OUTPUT_DIRECTORY "${_module_dir}"
        LIBRARY_OUTPUT_DIRECTORY "${_module_dir}"
    )
    if(CMAKE_ARCHIVE_OUTPUT_DIRECTORY)
        set_target_properties(${target} PROPERTIES
            ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
        )
    endif()
    foreach(_cfg Debug Release RelWithDebInfo MinSizeRel)
        string(TOUPPER "${_cfg}" _cfg_upper)
        set_target_properties(${target} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY_${_cfg_upper} "${_module_dir}"
            LIBRARY_OUTPUT_DIRECTORY_${_cfg_upper} "${_module_dir}"
        )
    endforeach()

    if(MSVC)
        set_target_properties(${target} PROPERTIES PREFIX "")
    else()
        set_target_properties(${target} PROPERTIES PREFIX "lib")
    endif()
    if(APPLE)
        set_target_properties(${target} PROPERTIES SUFFIX ".so")
    endif()

    set(_stage_cmds)
    if(ARG_MANIFEST)
        get_filename_component(_manifest_name "${ARG_MANIFEST}" NAME)
        list(APPEND _stage_cmds
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${ARG_MANIFEST}"
                "$<TARGET_FILE_DIR:${target}>/${_manifest_name}"
        )
    endif()
    foreach(_dir IN LISTS ARG_ASSETS_DIRS)
        get_filename_component(_dir_name "${_dir}" NAME)
        list(APPEND _stage_cmds
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${_dir}"
                "$<TARGET_FILE_DIR:${target}>/${_dir_name}"
        )
    endforeach()
    foreach(_file IN LISTS ARG_RUNTIME_FILES)
        if(_file AND EXISTS "${_file}")
            get_filename_component(_file_name "${_file}" NAME)
            list(APPEND _stage_cmds
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${_file}"
                    "$<TARGET_FILE_DIR:${target}>/${_file_name}"
            )
        endif()
    endforeach()

    if(_stage_cmds)
        add_custom_command(TARGET ${target} POST_BUILD
            ${_stage_cmds}
            COMMENT "Staging module '${ARG_ID}' assets beside ${target}"
        )
    endif()
endfunction()

# petrol_configure_test_runtime(<test_name> [<test_name2> ...])
# Prepends PETROL_SDK_BIN_DIR to the platform shared-library search path for the listed CTest tests
# so tests run without manually setting PATH / LD_LIBRARY_PATH in presets or the shell.
function(petrol_configure_test_runtime)
    if(WIN32)
        if(NOT DEFINED PETROL_SDK_BIN_DIR OR "${PETROL_SDK_BIN_DIR}" STREQUAL "")
            return()
        endif()
        set(_env_mods "PATH=path_list_prepend:${PETROL_SDK_BIN_DIR}")
    elseif(APPLE)
        set(_env_mods)
        if(DEFINED PETROL_SDK_LIB_DIR AND NOT "${PETROL_SDK_LIB_DIR}" STREQUAL "")
            list(APPEND _env_mods "DYLD_LIBRARY_PATH=path_list_prepend:${PETROL_SDK_LIB_DIR}")
        endif()
        if(DEFINED PETROL_SDK_BIN_DIR AND NOT "${PETROL_SDK_BIN_DIR}" STREQUAL "")
            list(APPEND _env_mods "DYLD_LIBRARY_PATH=path_list_prepend:${PETROL_SDK_BIN_DIR}")
        endif()
    else()
        set(_env_mods)
        if(DEFINED PETROL_SDK_LIB_DIR AND NOT "${PETROL_SDK_LIB_DIR}" STREQUAL "")
            list(APPEND _env_mods "LD_LIBRARY_PATH=path_list_prepend:${PETROL_SDK_LIB_DIR}")
        endif()
        if(DEFINED PETROL_SDK_BIN_DIR AND NOT "${PETROL_SDK_BIN_DIR}" STREQUAL "")
            list(APPEND _env_mods "LD_LIBRARY_PATH=path_list_prepend:${PETROL_SDK_BIN_DIR}")
        endif()
    endif()
    if(NOT _env_mods)
        return()
    endif()
    foreach(_test_name IN LISTS ARGN)
        foreach(_env_mod IN LISTS _env_mods)
            set_property(TEST "${_test_name}" APPEND PROPERTY ENVIRONMENT_MODIFICATION "${_env_mod}")
        endforeach()
    endforeach()
endfunction()
