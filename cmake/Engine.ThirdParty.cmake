include_guard()

# Imported INTERFACE wrapper targets for third-party libraries that appear in the PUBLIC
# interface of exported PetrolEngine targets. CMake exports may only reference targets in
# the same export set or imported targets, so every public third-party dependency is routed
# through a PetrolEngine::* imported target. In-tree builds link through to the real
# subproject targets; the generated PetrolEngineConfig.cmake recreates these wrappers with
# concrete include directories, compile definitions and library paths for consumers.

function(petrol_define_third_party_wrapper wrapper)
    if(TARGET ${wrapper})
        return()
    endif()
    set(_deps ${ARGN})
    if(NOT _deps)
        return()
    endif()
    add_library(${wrapper} INTERFACE IMPORTED GLOBAL)
    set_target_properties(${wrapper} PROPERTIES INTERFACE_LINK_LIBRARIES "${_deps}")
endfunction()

if(TARGET SDL3::SDL3)
    petrol_define_third_party_wrapper(PetrolEngine::SDL3 SDL3::SDL3)
endif()

if(TARGET pugixml)
    petrol_define_third_party_wrapper(PetrolEngine::pugixml pugixml)
endif()

if(TARGET zlibstatic)
    petrol_define_third_party_wrapper(PetrolEngine::zlib zlibstatic)
elseif(TARGET zlib)
    petrol_define_third_party_wrapper(PetrolEngine::zlib zlib)
endif()

set(_petrol_diligent_public_targets
        Diligent-GraphicsEngineD3D11-static
        Diligent-GraphicsEngineVk-static
        Diligent-GraphicsEngineOpenGL-static
        Diligent-Common
        Diligent-Win32Platform
        Diligent-LinuxPlatform
        Diligent-ApplePlatform
        Diligent-BasicPlatform
        Diligent-Primitives
        Diligent-BuildSettings
)
set(_petrol_diligent_existing)
foreach(_t IN LISTS _petrol_diligent_public_targets)
    if(TARGET ${_t})
        list(APPEND _petrol_diligent_existing ${_t})
    endif()
endforeach()
if(_petrol_diligent_existing)
    petrol_define_third_party_wrapper(PetrolEngine::Diligent ${_petrol_diligent_existing})
endif()
