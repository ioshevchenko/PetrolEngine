include_guard()

# ---------------------------------------------------------------------------
# PetrolEngine CMake SDK export
#
# Exports the base engine/static targets as PetrolEngine::<Name> for external
# dynamic modules built with:
#   find_package(PetrolEngine REQUIRED)
#   target_link_libraries(my_module PRIVATE PetrolEngine::Engine)
#
# Third-party dependencies in PUBLIC interfaces are routed through imported
# PetrolEngine::* wrapper targets (see Engine.ThirdParty.cmake). The wrappers
# are rebuilt in the generated PetrolEngineDependencies-<CONFIG>.cmake with
# concrete include directories, compile definitions and link files.
# ---------------------------------------------------------------------------

set(_petrol_sdk_targets
        PetrolEngine.Core
        PetrolEngine.Engine
        PetrolEngine.Render
        PetrolEngine.Physics
        PetrolEngine.Input
        PetrolEngine.Network
        PetrolEngine.Sound
        PetrolEngine.Video
        PetrolEngine.Other
        PetrolEngine.Scripting
)
set(_petrol_sdk_export_names
        Core
        Engine
        Render
        Physics
        Input
        Network
        Sound
        Video
        Other
        Scripting
)

list(LENGTH _petrol_sdk_targets _petrol_sdk_target_count)
math(EXPR _petrol_sdk_last "${_petrol_sdk_target_count} - 1")
foreach(_i RANGE 0 ${_petrol_sdk_last})
    list(GET _petrol_sdk_targets ${_i} _target)
    list(GET _petrol_sdk_export_names ${_i} _export_name)
    set_target_properties(${_target} PROPERTIES EXPORT_NAME ${_export_name})
endforeach()

install(TARGETS ${_petrol_sdk_targets}
        EXPORT PetrolEngineTargets
        RUNTIME DESTINATION "${PETROL_INSTALL_RUNTIME_BINDIR}"
        LIBRARY DESTINATION "${PETROL_INSTALL_RUNTIME_BINDIR}"
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
)

# ---------------------------------------------------------------------------
# SDK header & shader staging (relative to CMAKE_INSTALL_PREFIX)
# ---------------------------------------------------------------------------
set(_petrol_sdk_inc "${CMAKE_INSTALL_INCLUDEDIR}")
install(DIRECTORY "${CMAKE_SOURCE_DIR}/src/"
        DESTINATION "${_petrol_sdk_inc}"
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp")
install(DIRECTORY "${CMAKE_SOURCE_DIR}/shaders/"
        DESTINATION "${_petrol_sdk_inc}"
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp")
install(DIRECTORY "${CMAKE_SOURCE_DIR}/shaders/"
        DESTINATION "${PETROL_INSTALL_SHADERS_DIR}")
install(DIRECTORY "${CMAKE_SOURCE_DIR}/third_party/curl/include/"
        DESTINATION "${_petrol_sdk_inc}"
        FILES_MATCHING PATTERN "*.h")
install(FILES "${CMAKE_SOURCE_DIR}/third_party/pugixml/src/pugixml.hpp"
              "${CMAKE_SOURCE_DIR}/third_party/pugixml/src/pugiconfig.hpp"
        DESTINATION "${_petrol_sdk_inc}")
install(FILES "${CMAKE_SOURCE_DIR}/third_party/zlib/zlib.h"
              "${CMAKE_BINARY_DIR}/third_party/zlib/zconf.h"
        DESTINATION "${_petrol_sdk_inc}")
install(DIRECTORY "${CMAKE_SOURCE_DIR}/third_party/SDL3/include/"
        DESTINATION "${_petrol_sdk_inc}"
        FILES_MATCHING PATTERN "*.h")
install(DIRECTORY "${CMAKE_BINARY_DIR}/third_party/SDL3/include-revision/"
        DESTINATION "${_petrol_sdk_inc}"
        FILES_MATCHING PATTERN "*.h")

# Preserve Diligent's relative third_party/DiligentCore/<subdir>/interface layout: its interface
# headers include each other through relative paths such as
# "../../Primitives/interface/Errors.hpp" and "../../Graphics/GraphicsTools/interface/...".
file(GLOB _petrol_diligent_interface_src_dirs LIST_DIRECTORIES true
        "${CMAKE_SOURCE_DIR}/third_party/DiligentCore/*/interface"
        "${CMAKE_SOURCE_DIR}/third_party/DiligentCore/*/*/interface")
set(_petrol_diligent_install_include_dirs)
foreach(_src_dir IN LISTS _petrol_diligent_interface_src_dirs)
    if(IS_DIRECTORY "${_src_dir}")
        file(RELATIVE_PATH _rel_dir "${CMAKE_SOURCE_DIR}/third_party/DiligentCore" "${_src_dir}")
        set(_dst_rel "${_petrol_sdk_inc}/PetrolEngine/diligent/${_rel_dir}")
        install(DIRECTORY "${_src_dir}/"
                DESTINATION "${_dst_rel}"
                FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp")
        list(APPEND _petrol_diligent_install_include_dirs "\${_petrol_sdk_prefix}/${_dst_rel}")
    endif()
endforeach()

# ---------------------------------------------------------------------------
# Dependency graph collection for generated wrapper definitions
# ---------------------------------------------------------------------------
function(_petrol_resolve_target_alias in out)
    set(_t "${in}")
    while(TRUE)
        get_target_property(_alias "${_t}" ALIASED_TARGET)
        if(NOT _alias OR _alias MATCHES "-NOTFOUND$")
            break()
        endif()
        set(_t "${_alias}")
    endwhile()
    set(${out} "${_t}" PARENT_SCOPE)
endfunction()

function(_petrol_process_link_item item usage_mode out_use out_link out_raw)
    set(_use)
    set(_link)
    set(_raw)
    if(item STREQUAL "" OR item MATCHES "^::@")
        # ignore empty items and CMake internal directory-scope markers (::@(...), ::@)
    elseif(item MATCHES "^\\$<LINK_ONLY:(.*)>$")
        set(_inner "${CMAKE_MATCH_1}")
        _petrol_process_link_item("${_inner}" FALSE _u _l _r)
        list(APPEND _link ${_l})
        list(APPEND _raw ${_r})
    elseif(item MATCHES "^\\$<BUILD_INTERFACE:(.*)>$")
        set(_inner "${CMAKE_MATCH_1}")
        _petrol_process_link_item("${_inner}" ${usage_mode} _u _l _r)
        list(APPEND _use ${_u})
        list(APPEND _link ${_l})
        list(APPEND _raw ${_r})
    elseif(item MATCHES "^\\$<INSTALL_INTERFACE:.*>$")
        # install interface is replaced by the SDK wrapper include root
    elseif(item MATCHES "^\\$<\\$<BOOL:([^>]*)>:(.*)>$")
        set(_cond "${CMAKE_MATCH_1}")
        set(_inner "${CMAKE_MATCH_2}")
        string(TOUPPER "${_cond}" _cond_upper)
        if(_cond_upper MATCHES "^(1|ON|TRUE|YES|Y)$")
            _petrol_process_link_item("${_inner}" ${usage_mode} _u _l _r)
            list(APPEND _use ${_u})
            list(APPEND _link ${_l})
            list(APPEND _raw ${_r})
        endif()
    elseif(item MATCHES "^\\$<\\$<CONFIG:([^>]+)>:(.*)>$")
        set(_cfg "${CMAKE_MATCH_1}")
        set(_inner "${CMAKE_MATCH_2}")
        string(TOUPPER "${_cfg}" _cfg_upper)
        string(TOUPPER "${CMAKE_BUILD_TYPE}" _build_upper)
        if(_build_upper STREQUAL "" OR _cfg_upper STREQUAL _build_upper)
            _petrol_process_link_item("${_inner}" ${usage_mode} _u _l _r)
            list(APPEND _use ${_u})
            list(APPEND _link ${_l})
            list(APPEND _raw ${_r})
        endif()
    elseif(item MATCHES "^\\$<TARGET_NAME:(.*)>$")
        set(_inner "${CMAKE_MATCH_1}")
        _petrol_process_link_item("${_inner}" ${usage_mode} _u _l _r)
        list(APPEND _use ${_u})
        list(APPEND _link ${_l})
        list(APPEND _raw ${_r})
    elseif(item MATCHES "^\\$<")
        message(WARNING "PetrolEngine SDK: unsupported generator expression in link item: ${item}")
        list(APPEND _raw "${item}")
    else()
        if(TARGET "${item}")
            if(usage_mode)
                list(APPEND _use "${item}")
            else()
                list(APPEND _link "${item}")
            endif()
        else()
            if(NOT IS_ABSOLUTE "${item}" AND NOT item MATCHES "^-")
                if(EXISTS "${CMAKE_BINARY_DIR}/${item}")
                    set(item "${CMAKE_BINARY_DIR}/${item}")
                elseif(EXISTS "${CMAKE_SOURCE_DIR}/${item}")
                    set(item "${CMAKE_SOURCE_DIR}/${item}")
                endif()
            endif()
            list(APPEND _raw "${item}")
        endif()
    endif()
    set(${out_use} "${_use}" PARENT_SCOPE)
    set(${out_link} "${_link}" PARENT_SCOPE)
    set(${out_raw} "${_raw}" PARENT_SCOPE)
endfunction()

function(_petrol_process_include_item item out)
    set(_res)
    if(item STREQUAL "")
        # ignore
    elseif(item MATCHES "^\\$<BUILD_INTERFACE:(.*)>$")
        set(_inner "${CMAKE_MATCH_1}")
        _petrol_process_include_item("${_inner}" _r)
        set(_res "${_r}")
    elseif(item MATCHES "^\\$<INSTALL_INTERFACE:.*>$")
        # build-tree package; install package uses SDK include root
    elseif(item MATCHES "^\\$<\\$<BOOL:([^>]*)>:(.*)>$")
        set(_cond "${CMAKE_MATCH_1}")
        set(_inner "${CMAKE_MATCH_2}")
        string(TOUPPER "${_cond}" _cond_upper)
        if(_cond_upper MATCHES "^(1|ON|TRUE|YES|Y)$")
            _petrol_process_include_item("${_inner}" _r)
            set(_res "${_r}")
        endif()
    elseif(item MATCHES "^\\$<\\$<CONFIG:([^>]+)>:(.*)>$")
        set(_cfg "${CMAKE_MATCH_1}")
        set(_inner "${CMAKE_MATCH_2}")
        string(TOUPPER "${_cfg}" _cfg_upper)
        string(TOUPPER "${CMAKE_BUILD_TYPE}" _build_upper)
        if(_build_upper STREQUAL "" OR _cfg_upper STREQUAL _build_upper)
            _petrol_process_include_item("${_inner}" _r)
            set(_res "${_r}")
        endif()
    elseif(item MATCHES "^\\$<TARGET_NAME:(.*)>$")
        set(_inner "${CMAKE_MATCH_1}")
        _petrol_process_include_item("${_inner}" _r)
        set(_res "${_r}")
    elseif(item MATCHES "^\\$<")
        message(WARNING "PetrolEngine SDK: unsupported generator expression in include dir: ${item}")
    else()
        if(IS_ABSOLUTE "${item}")
            set(_res "${item}")
        elseif(EXISTS "${CMAKE_SOURCE_DIR}/${item}")
            set(_res "${CMAKE_SOURCE_DIR}/${item}")
        else()
            set(_res "${item}")
        endif()
    endif()
    set(${out} "${_res}" PARENT_SCOPE)
endfunction()

function(_petrol_process_define_item item out)
    set(_res)
    if(item STREQUAL "")
        # ignore
    elseif(item MATCHES "^\\$<\\$<BOOL:([^>]*)>:(.*)>$")
        set(_cond "${CMAKE_MATCH_1}")
        set(_inner "${CMAKE_MATCH_2}")
        string(TOUPPER "${_cond}" _cond_upper)
        if(_cond_upper MATCHES "^(1|ON|TRUE|YES|Y)$")
            _petrol_process_define_item("${_inner}" _r)
            set(_res "${_r}")
        endif()
    elseif(item MATCHES "^\\$<\\$<CONFIG:([^>]+)>:(.*)>$")
        set(_cfg "${CMAKE_MATCH_1}")
        set(_inner "${CMAKE_MATCH_2}")
        string(TOUPPER "${_cfg}" _cfg_upper)
        string(TOUPPER "${CMAKE_BUILD_TYPE}" _build_upper)
        if(_build_upper STREQUAL "" OR _cfg_upper STREQUAL _build_upper)
            _petrol_process_define_item("${_inner}" _r)
            set(_res "${_r}")
        endif()
    else()
        set(_res "${item}")
    endif()
    set(${out} "${_res}" PARENT_SCOPE)
endfunction()

function(_petrol_collect_deps out_includes out_defs out_link_targets out_raw)
    set(_use_queue ${ARGN})
    set(_link_queue)
    set(_seen_use)
    set(_seen_link)
    set(_includes)
    set(_defs)
    set(_link_targets)
    set(_raw)
    while(_use_queue OR _link_queue)
        if(_use_queue)
            set(_usage_mode TRUE)
            list(POP_FRONT _use_queue _t)
        else()
            set(_usage_mode FALSE)
            list(POP_FRONT _link_queue _t)
        endif()
        _petrol_resolve_target_alias("${_t}" _actual)
        if(_usage_mode)
            if(_actual IN_LIST _seen_use)
                continue()
            endif()
            list(APPEND _seen_use "${_actual}")
        else()
            if(_actual IN_LIST _seen_link)
                continue()
            endif()
            list(APPEND _seen_link "${_actual}")
        endif()
        get_target_property(_type "${_actual}" TYPE)
        if(_usage_mode)
            get_target_property(_incs "${_actual}" INTERFACE_INCLUDE_DIRECTORIES)
            if(_incs)
                foreach(_inc IN LISTS _incs)
                    _petrol_process_include_item("${_inc}" _expanded)
                    if(NOT "${_expanded}" STREQUAL "")
                        list(APPEND _includes "${_expanded}")
                    endif()
                endforeach()
            endif()
            get_target_property(_cdefs "${_actual}" INTERFACE_COMPILE_DEFINITIONS)
            if(_cdefs)
                foreach(_d IN LISTS _cdefs)
                    _petrol_process_define_item("${_d}" _resolved_def)
                    if(NOT "${_resolved_def}" STREQUAL "")
                        list(APPEND _defs ${_resolved_def})
                    endif()
                endforeach()
            endif()
        endif()
        if(NOT _type STREQUAL "INTERFACE_LIBRARY")
            list(APPEND _link_targets "${_actual}")
        endif()
        get_target_property(_libs "${_actual}" INTERFACE_LINK_LIBRARIES)
        if(_libs)
            foreach(_item IN LISTS _libs)
                _petrol_process_link_item("${_item}" ${_usage_mode} _u _l _r)
                if(NOT "${_u}" STREQUAL "")
                    list(APPEND _use_queue ${_u})
                endif()
                if(NOT "${_l}" STREQUAL "")
                    list(APPEND _link_queue ${_l})
                endif()
                if(NOT "${_r}" STREQUAL "")
                    list(APPEND _raw ${_r})
                endif()
            endforeach()
        endif()
    endwhile()
    if(_includes)
        list(REMOVE_DUPLICATES _includes)
    endif()
    if(_defs)
        list(REMOVE_ITEM _defs "")
        list(REMOVE_DUPLICATES _defs)
    endif()
    if(_link_targets)
        list(REMOVE_DUPLICATES _link_targets)
    endif()
    if(_raw)
        list(REMOVE_DUPLICATES _raw)
    endif()
    set(${out_includes} "${_includes}" PARENT_SCOPE)
    set(${out_defs} "${_defs}" PARENT_SCOPE)
    set(${out_link_targets} "${_link_targets}" PARENT_SCOPE)
    set(${out_raw} "${_raw}" PARENT_SCOPE)
endfunction()

function(_petrol_append_wrapper content_var wrapper mode)
    set(_seeds ${ARGN})
    if(NOT _seeds)
        return()
    endif()
    _petrol_collect_deps(_includes _defs _link_targets _raw ${_seeds})
    if(NOT "${_defs}" STREQUAL "")
        string(TOUPPER "${CMAKE_BUILD_TYPE}" _petrol_build_upper)
        if(NOT _petrol_build_upper STREQUAL "DEBUG")
            # Generator expressions with semicolons (e.g. $<$<CONFIG:DEBUG>:_DEBUG;DEBUG>)
            # are split by CMake list handling; drop inactive Debug-only entries before
            # file(GENERATE) so the generated definition list has no empty items.
            string(REGEX REPLACE "\\$<\\$<CONFIG:DEBUG>:[^>]*>" "" _defs "${_defs}")
            list(REMOVE_ITEM _defs "")
        endif()
    endif()
    set(_links)
    set(_tp_lib_rel "${CMAKE_INSTALL_LIBDIR}/third_party")
    foreach(_lt IN LISTS _link_targets)
        get_target_property(_type "${_lt}" TYPE)
        if(_type STREQUAL "INTERFACE_LIBRARY")
            continue()
        endif()
        if(mode STREQUAL "install")
            if(_type STREQUAL "STATIC_LIBRARY")
                set(_lib_expr "$<TARGET_FILE:${_lt}>")
                set(_lib_name "$<TARGET_FILE_NAME:${_lt}>")
                set(_lib_dest "${_tp_lib_rel}")
            elseif(WIN32)
                set(_lib_expr "$<TARGET_LINKER_FILE:${_lt}>")
                set(_lib_name "$<TARGET_LINKER_FILE_NAME:${_lt}>")
                set(_lib_dest "${_tp_lib_rel}")
            else()
                set(_lib_expr "$<TARGET_FILE:${_lt}>")
                set(_lib_name "$<TARGET_FILE_NAME:${_lt}>")
                set(_lib_dest "${CMAKE_INSTALL_LIBDIR}")
            endif()
            if(NOT _lt IN_LIST _petrol_sdk_installed_tp_targets)
                list(APPEND _petrol_sdk_installed_tp_targets "${_lt}")
                set(_petrol_sdk_installed_tp_targets "${_petrol_sdk_installed_tp_targets}" PARENT_SCOPE)
                install(FILES "${_lib_expr}" DESTINATION "${_lib_dest}")
                if(_type STREQUAL "SHARED_LIBRARY")
                    if(WIN32)
                        install(FILES "$<TARGET_FILE:${_lt}>"
                                DESTINATION "${PETROL_INSTALL_RUNTIME_BINDIR}")
                    else()
                        install(FILES "$<TARGET_SONAME_FILE:${_lt}>"
                                DESTINATION "${PETROL_INSTALL_RUNTIME_BINDIR}")
                    endif()
                endif()
            endif()
            list(APPEND _links "\${_petrol_sdk_prefix}/${_lib_dest}/${_lib_name}")
        else()
            if(_type STREQUAL "STATIC_LIBRARY")
                list(APPEND _links "$<TARGET_FILE:${_lt}>")
            else()
                list(APPEND _links "$<TARGET_LINKER_FILE:${_lt}>")
            endif()
        endif()
    endforeach()
    if(_raw)
        foreach(_r IN LISTS _raw)
            if(mode STREQUAL "install" AND IS_ABSOLUTE "${_r}" AND EXISTS "${_r}")
                get_filename_component(_r_name "${_r}" NAME)
                if(NOT _r IN_LIST _petrol_sdk_installed_tp_raw)
                    list(APPEND _petrol_sdk_installed_tp_raw "${_r}")
                    set(_petrol_sdk_installed_tp_raw "${_petrol_sdk_installed_tp_raw}" PARENT_SCOPE)
                    install(FILES "${_r}" DESTINATION "${_tp_lib_rel}")
                endif()
                list(APPEND _links "\${_petrol_sdk_prefix}/${_tp_lib_rel}/${_r_name}")
            else()
                list(APPEND _links "${_r}")
            endif()
        endforeach()
    endif()
    if(_links)
        list(REMOVE_DUPLICATES _links)
    endif()
    if(mode STREQUAL "install")
        if(wrapper STREQUAL "PetrolEngine::Diligent")
            set(_includes "${_petrol_diligent_install_include_dirs}")
        else()
            set(_includes "\${_petrol_sdk_prefix}/${CMAKE_INSTALL_INCLUDEDIR}")
        endif()
    endif()
    set(_content "${${content_var}}")
    if(NOT "${_defs}" STREQUAL "")
        string(APPEND _content "set(_petrol_sdk_defs [==[${_defs}]==])\nlist(REMOVE_ITEM _petrol_sdk_defs \"\")\n")
    endif()
    string(APPEND _content "if(NOT TARGET ${wrapper})\n  add_library(${wrapper} INTERFACE IMPORTED GLOBAL)\n")
    string(APPEND _content "  set_target_properties(${wrapper} PROPERTIES\n")
    if(NOT "${_includes}" STREQUAL "")
        if(mode STREQUAL "install")
            string(APPEND _content "    INTERFACE_INCLUDE_DIRECTORIES \"${_includes}\"\n")
        else()
            string(APPEND _content "    INTERFACE_INCLUDE_DIRECTORIES [==[${_includes}]==]\n")
        endif()
    endif()
    if(NOT "${_defs}" STREQUAL "")
        string(APPEND _content "    INTERFACE_COMPILE_DEFINITIONS \"\${_petrol_sdk_defs}\"\n")
    endif()
    if(NOT "${_links}" STREQUAL "")
        if(mode STREQUAL "install")
            string(APPEND _content "    INTERFACE_LINK_LIBRARIES \"${_links}\"\n")
        else()
            string(APPEND _content "    INTERFACE_LINK_LIBRARIES [==[${_links}]==]\n")
        endif()
    endif()
    string(APPEND _content "  )\nendif()\n\n")
    set(${content_var} "${_content}" PARENT_SCOPE)
endfunction()

function(_petrol_generate_dependency_file output mode)
    set(_content "include_guard()\n\n")
    set(_petrol_sdk_installed_tp_targets)
    set(_petrol_sdk_installed_tp_raw)
    if(TARGET SDL3::SDL3)
        _petrol_append_wrapper(_content "PetrolEngine::SDL3" "${mode}" SDL3::SDL3)
    endif()
    if(TARGET pugixml)
        _petrol_append_wrapper(_content "PetrolEngine::pugixml" "${mode}" pugixml)
    endif()
    if(TARGET zlibstatic)
        _petrol_append_wrapper(_content "PetrolEngine::zlib" "${mode}" zlibstatic)
    elseif(TARGET zlib)
        _petrol_append_wrapper(_content "PetrolEngine::zlib" "${mode}" zlib)
    endif()
    if(_petrol_diligent_existing)
        _petrol_append_wrapper(_content "PetrolEngine::Diligent" "${mode}" ${_petrol_diligent_existing})
    endif()
    file(GENERATE OUTPUT "${output}" CONTENT "${_content}")
endfunction()

# ---------------------------------------------------------------------------
# Build-tree package: <build>/PetrolEngineConfig.cmake and lib/cmake/PetrolEngine
# ---------------------------------------------------------------------------
include(CMakePackageConfigHelpers)

set(_petrol_build_cmake_dir "${CMAKE_BINARY_DIR}/lib/cmake/PetrolEngine")
file(MAKE_DIRECTORY "${_petrol_build_cmake_dir}")

set(PETROL_SDK_IS_INSTALL_TREE FALSE)
set(PETROL_BUILD_BIN_DIR "${PETROL_RUNTIME_BIN_DIR}")
set(PETROL_BUILD_MANAGED_DIR "${PETROL_RUNTIME_MANAGED_DIR}")
set(PETROL_BUILD_RUNTIME_ROOT "${PETROL_RUNTIME_ROOT}")
configure_package_config_file(
        "${CMAKE_CURRENT_LIST_DIR}/PetrolEngineConfig.cmake.in"
        "${CMAKE_BINARY_DIR}/PetrolEngineConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_BINARY_DIR}"
        NO_SET_AND_CHECK_MACRO)
configure_package_config_file(
        "${CMAKE_CURRENT_LIST_DIR}/PetrolEngineConfig.cmake.in"
        "${_petrol_build_cmake_dir}/PetrolEngineConfig.cmake"
        INSTALL_DESTINATION "${_petrol_build_cmake_dir}"
        NO_SET_AND_CHECK_MACRO)

write_basic_package_version_file(
        "${CMAKE_BINARY_DIR}/PetrolEngineConfigVersion.cmake"
        VERSION "${PROJECT_VERSION}"
        COMPATIBILITY SameMajorVersion)
configure_file("${CMAKE_BINARY_DIR}/PetrolEngineConfigVersion.cmake"
        "${_petrol_build_cmake_dir}/PetrolEngineConfigVersion.cmake" COPYONLY)

configure_file("${CMAKE_CURRENT_LIST_DIR}/PetrolEngineModuleHelpers.cmake"
        "${CMAKE_BINARY_DIR}/PetrolEngineModuleHelpers.cmake" COPYONLY)
configure_file("${CMAKE_CURRENT_LIST_DIR}/PetrolEngineModuleHelpers.cmake"
        "${_petrol_build_cmake_dir}/PetrolEngineModuleHelpers.cmake" COPYONLY)

export(EXPORT PetrolEngineTargets NAMESPACE PetrolEngine::
        FILE "${CMAKE_BINARY_DIR}/PetrolEngineTargets.cmake")
configure_file("${CMAKE_CURRENT_LIST_DIR}/PetrolEngineModuleHelpers.cmake"
        "${CMAKE_BINARY_DIR}/PetrolEngineModuleHelpers.cmake" COPYONLY)
configure_file("${CMAKE_CURRENT_LIST_DIR}/PetrolEngineModuleHelpers.cmake"
        "${_petrol_build_cmake_dir}/PetrolEngineModuleHelpers.cmake" COPYONLY)

export(EXPORT PetrolEngineTargets NAMESPACE PetrolEngine::
        FILE "${_petrol_build_cmake_dir}/PetrolEngineTargets.cmake")

_petrol_generate_dependency_file("${CMAKE_BINARY_DIR}/PetrolEngineDependencies-$<CONFIG>.cmake" build)
_petrol_generate_dependency_file("${_petrol_build_cmake_dir}/PetrolEngineDependencies-$<CONFIG>.cmake" build)

# ---------------------------------------------------------------------------
# Install-tree package (relocatable under CMAKE_INSTALL_PREFIX)
# ---------------------------------------------------------------------------
set(_petrol_install_cmake_dir "${CMAKE_INSTALL_LIBDIR}/cmake/PetrolEngine")
set(_petrol_install_staging "${CMAKE_BINARY_DIR}/cmake-install")
file(MAKE_DIRECTORY "${_petrol_install_staging}")

set(PETROL_SDK_IS_INSTALL_TREE TRUE)
configure_package_config_file(
        "${CMAKE_CURRENT_LIST_DIR}/PetrolEngineConfig.cmake.in"
        "${_petrol_install_staging}/PetrolEngineConfig.cmake"
        INSTALL_DESTINATION "${_petrol_install_cmake_dir}"
        PATH_VARS CMAKE_INSTALL_LIBDIR CMAKE_INSTALL_INCLUDEDIR)
configure_file("${CMAKE_BINARY_DIR}/PetrolEngineConfigVersion.cmake"
        "${_petrol_install_staging}/PetrolEngineConfigVersion.cmake" COPYONLY)
_petrol_generate_dependency_file("${_petrol_install_staging}/PetrolEngineDependencies-$<CONFIG>.cmake" install)

install(EXPORT PetrolEngineTargets
        NAMESPACE PetrolEngine::
        FILE PetrolEngineTargets.cmake
        DESTINATION "${_petrol_install_cmake_dir}")
install(FILES
        "${_petrol_install_staging}/PetrolEngineConfig.cmake"
        "${_petrol_install_staging}/PetrolEngineConfigVersion.cmake"
        "${CMAKE_CURRENT_LIST_DIR}/PetrolEngineModuleHelpers.cmake"
        DESTINATION "${_petrol_install_cmake_dir}")
install(DIRECTORY "${_petrol_install_staging}/"
        DESTINATION "${_petrol_install_cmake_dir}"
        FILES_MATCHING PATTERN "PetrolEngineDependencies-*.cmake")
