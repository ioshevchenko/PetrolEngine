# Keep all test binaries and fixture plugins outside build/out/<cfg>/.
set(PETROL_TESTS_BIN_DIR "${CMAKE_BINARY_DIR}/tests-bin")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PETROL_TESTS_BIN_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${PETROL_TESTS_BIN_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${PETROL_TESTS_BIN_DIR}/lib")
set(CMAKE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/pdb")
set(CMAKE_COMPILE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/pdb")
foreach(_petrol_test_config Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${_petrol_test_config}" _petrol_test_config_upper)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_petrol_test_config_upper} "${PETROL_TESTS_BIN_DIR}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_petrol_test_config_upper} "${PETROL_TESTS_BIN_DIR}")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_petrol_test_config_upper} "${PETROL_TESTS_BIN_DIR}/lib")
    set(CMAKE_PDB_OUTPUT_DIRECTORY_${_petrol_test_config_upper} "${CMAKE_BINARY_DIR}/pdb")
    set(CMAKE_COMPILE_PDB_OUTPUT_DIRECTORY_${_petrol_test_config_upper} "${CMAKE_BINARY_DIR}/pdb")
endforeach()

# Prepend the native runtime directory to the shared-library search path so tests can load
# engine DLLs from <out>/bin/<plat>/ without copying them next to test executables.
function(petrol_configure_test_runtime)
    set(_env_mods)
    if(WIN32)
        list(APPEND _env_mods "PATH=path_list_prepend:${PETROL_RUNTIME_BIN_DIR}")
    elseif(APPLE)
        list(APPEND _env_mods "DYLD_LIBRARY_PATH=path_list_prepend:${PETROL_RUNTIME_BIN_DIR}")
    else()
        list(APPEND _env_mods "LD_LIBRARY_PATH=path_list_prepend:${PETROL_RUNTIME_BIN_DIR}")
    endif()
    foreach(_test_name IN LISTS ARGN)
        foreach(_env_mod IN LISTS _env_mods)
            set_property(TEST "${_test_name}" APPEND PROPERTY
                    ENVIRONMENT_MODIFICATION "${_env_mod}")
        endforeach()
    endforeach()
endfunction()

add_executable(PetrolEngine.Tests
    test_main.cpp
    smoke_test.cpp
    timer_manager_test.cpp
    xml_reader_tolerance_test.cpp
    ipackagesource_test.cpp
    mountmanager_test.cpp
    ip_transport_test.cpp
    charactercontroller_test.cpp
    spherecast_test.cpp
    physics_interaction_test.cpp
    physics_world_test.cpp
    unitmover_test.cpp
    unit_dependencies_network_test.cpp
    animblender_test.cpp
    animation_fade_test.cpp
    attachment_transform_test.cpp
    link_transform_test.cpp
    unit_state_rules_test.cpp
    animation_format_test.cpp
    animation_loader_test.cpp
    format_decoder_chain_test.cpp
    game_mode_test.cpp
    language_test.cpp
    module_manifest_test.cpp
    input_layout_test.cpp
    frame_profiler_test.cpp
    scripting_registry_test.cpp
    script_callback_test.cpp
    polar_test.cpp
    screenprojection_test.cpp
    animation_pose_application_test.cpp
    cullsphere_test.cpp
    color_test.cpp
    pausegating_test.cpp
    # TODO(build): re-enable once PetrolEngine.Tests carries Diligent include dirs —
    # render_visibility_test.cpp -> GameObject.hpp -> Mesh.hpp needs Buffer.h. Broken since
    # a8ee06c (Aug 26), unrelated to the civilian plan.
    #   render_visibility_test.cpp
    inviewquery_test.cpp
    raycastservice_test.cpp
    ${CMAKE_SOURCE_DIR}/src/world/InViewQuery.cpp
    ${CMAKE_SOURCE_DIR}/src/world/WorldRegistries.cpp
    # Neutral scripting lifetime/reference sources compiled directly into this
    # lightweight test binary instead of linking a full scripting backend.
    ${CMAKE_SOURCE_DIR}/src/scripting/ScriptRefRegistry.cpp
    ${CMAKE_SOURCE_DIR}/src/scripting/ScriptCallback.cpp
    ${CMAKE_SOURCE_DIR}/src/engine/GameMode.cpp
    ${CMAKE_SOURCE_DIR}/src/engine/ModuleManifest.cpp
    ${CMAKE_SOURCE_DIR}/src/render/Font/Font.cpp
    ${CMAKE_SOURCE_DIR}/src/render/Font/FontLoader.cpp
    ${CMAKE_SOURCE_DIR}/src/render/Model/ModelLoader.cpp
    ${CMAKE_SOURCE_DIR}/src/world/SceneNode.cpp
    ${CMAKE_SOURCE_DIR}/src/render/AnimExpression.cpp
    ${CMAKE_SOURCE_DIR}/src/render/Animation.cpp
    ${CMAKE_SOURCE_DIR}/src/render/StateInstance.cpp
    ${CMAKE_SOURCE_DIR}/src/render/AnimationStateMachine.cpp
    ${CMAKE_SOURCE_DIR}/src/world/Animation/AnimationController.cpp
    ${CMAKE_SOURCE_DIR}/src/render/LightIntensityTable.cpp
    ${CMAKE_SOURCE_DIR}/src/render/Skeleton.cpp
)
target_compile_features(PetrolEngine.Tests PRIVATE cxx_std_20)
target_include_directories(PetrolEngine.Tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(PetrolEngine.Tests PRIVATE PETROL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_include_directories(PetrolEngine.Tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
if(CMAKE_DL_LIBS)
    target_link_libraries(PetrolEngine.Tests PRIVATE ${CMAKE_DL_LIBS})
endif()
target_link_libraries(PetrolEngine.Tests PRIVATE PetrolEngine.Core)
target_link_libraries(PetrolEngine.Tests PRIVATE PetrolEngine.Input)
target_link_libraries(PetrolEngine.Tests PRIVATE PetrolEngine.Physics)
target_link_libraries(PetrolEngine.Tests PRIVATE PetrolEngine.Network)
add_test(NAME unit COMMAND PetrolEngine.Tests)
petrol_configure_test_runtime(unit)

add_executable(PetrolEngine.ShaderDescTests test_main.cpp shader_desc_test.cpp)
target_compile_features(PetrolEngine.ShaderDescTests PRIVATE cxx_std_20)
target_include_directories(PetrolEngine.ShaderDescTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(PetrolEngine.ShaderDescTests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(PetrolEngine.ShaderDescTests PRIVATE PETROL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(PetrolEngine.ShaderDescTests PRIVATE PetrolEngine.Render PetrolEngine.Core)
add_test(NAME shader_desc COMMAND PetrolEngine.ShaderDescTests)
petrol_configure_test_runtime(shader_desc)

# Dynamic C++ test modules link the shared engine DLL and are loaded by the host tests.
function(petrol_add_module_host_test_plugin target output_name)
    add_library(${target} SHARED module_test_plugin.cpp)
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_link_libraries(${target} PRIVATE PetrolEngine.Engine)
    set_target_properties(${target} PROPERTIES OUTPUT_NAME ${output_name})
endfunction()

petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.Alpha alpha)
target_compile_definitions(PetrolEngine.ModuleTest.Alpha PRIVATE PETROL_TEST_MODULE_ID="alpha")
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.Beta beta)
target_compile_definitions(PetrolEngine.ModuleTest.Beta PRIVATE PETROL_TEST_MODULE_ID="beta")
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.WrongBuildId wrong_build_id)
target_compile_definitions(PetrolEngine.ModuleTest.WrongBuildId PRIVATE
    PETROL_TEST_MODULE_ID="wrong_build_id"
    PETROL_TEST_MODULE_BUILD_ID="PetrolEngine-v1-WrongCompiler-Build"
)
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.WrongId wrong_id)
target_compile_definitions(PetrolEngine.ModuleTest.WrongId PRIVATE
    PETROL_TEST_MODULE_ID="wrong_id"
    PETROL_TEST_MODULE_EXPORTED_ID="different_id"
)
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.InitFail init_fail)
target_compile_definitions(PetrolEngine.ModuleTest.InitFail PRIVATE
    PETROL_TEST_MODULE_ID="init_fail"
    PETROL_TEST_MODULE_INIT_OK=0
)
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.PumpAlpha pump_alpha)
target_compile_definitions(PetrolEngine.ModuleTest.PumpAlpha PRIVATE
    PETROL_TEST_MODULE_ID="pump_alpha"
    PETROL_TEST_MODULE_PUMP=1
)
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.PumpBeta pump_beta)
target_compile_definitions(PetrolEngine.ModuleTest.PumpBeta PRIVATE
    PETROL_TEST_MODULE_ID="pump_beta"
    PETROL_TEST_MODULE_PUMP=1
)
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.EngineHook engine_hook)
target_compile_definitions(PetrolEngine.ModuleTest.EngineHook PRIVATE
    PETROL_TEST_MODULE_ID="engine_hook"
    PETROL_TEST_MODULE_HOOK=1
)
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.EngineHookFail engine_hook_fail)
target_compile_definitions(PetrolEngine.ModuleTest.EngineHookFail PRIVATE
    PETROL_TEST_MODULE_ID="engine_hook_fail"
    PETROL_TEST_MODULE_HOOK=1
    PETROL_TEST_MODULE_INIT_OK=0
)
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.ModeHook mode_hook)
target_compile_definitions(PetrolEngine.ModuleTest.ModeHook PRIVATE
    PETROL_TEST_MODULE_ID="mode_hook"
    PETROL_TEST_MODULE_MODE_HOOK=1
)
petrol_add_module_host_test_plugin(PetrolEngine.ModuleTest.ModeHookFail mode_hook_fail)
target_compile_definitions(PetrolEngine.ModuleTest.ModeHookFail PRIVATE
    PETROL_TEST_MODULE_ID="mode_hook_fail"
    PETROL_TEST_MODULE_MODE_HOOK=1
    PETROL_TEST_MODULE_INIT_OK=0
)

add_executable(PetrolEngine.ModuleHostTests test_main.cpp module_host_test.cpp)
target_compile_features(PetrolEngine.ModuleHostTests PRIVATE cxx_std_20)
target_include_directories(PetrolEngine.ModuleHostTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(PetrolEngine.ModuleHostTests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(PetrolEngine.ModuleHostTests PRIVATE PetrolEngine.Engine)
add_dependencies(PetrolEngine.ModuleHostTests
    PetrolEngine.ModuleTest.Alpha
    PetrolEngine.ModuleTest.Beta
    PetrolEngine.ModuleTest.WrongBuildId
    PetrolEngine.ModuleTest.WrongId
    PetrolEngine.ModuleTest.InitFail
    PetrolEngine.ModuleTest.PumpAlpha
    PetrolEngine.ModuleTest.PumpBeta
    PetrolEngine.ModuleTest.EngineHook
    PetrolEngine.ModuleTest.EngineHookFail
    PetrolEngine.ModuleTest.ModeHook
    PetrolEngine.ModuleTest.ModeHookFail
)
target_compile_definitions(PetrolEngine.ModuleHostTests PRIVATE
    PETROL_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    PETROL_TEST_MODULE_ALPHA_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.Alpha>"
    PETROL_TEST_MODULE_BETA_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.Beta>"
    PETROL_TEST_MODULE_WRONG_BUILD_ID_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.WrongBuildId>"
    PETROL_TEST_MODULE_WRONG_ID_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.WrongId>"
    PETROL_TEST_MODULE_INIT_FAIL_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.InitFail>"
    PETROL_TEST_MODULE_PUMP_ALPHA_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.PumpAlpha>"
    PETROL_TEST_MODULE_PUMP_BETA_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.PumpBeta>"
    PETROL_TEST_MODULE_ENGINE_HOOK_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.EngineHook>"
    PETROL_TEST_MODULE_ENGINE_HOOK_FAIL_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.EngineHookFail>"
    PETROL_TEST_MODULE_MODE_HOOK_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.ModeHook>"
    PETROL_TEST_MODULE_MODE_HOOK_FAIL_LIB="$<TARGET_FILE:PetrolEngine.ModuleTest.ModeHookFail>"
)
if(CMAKE_DL_LIBS)
    target_link_libraries(PetrolEngine.ModuleHostTests PRIVATE ${CMAKE_DL_LIBS})
endif()
add_test(NAME module_host COMMAND PetrolEngine.ModuleHostTests)
petrol_configure_test_runtime(module_host)

if(PETROL_ENABLE_RMLUI)
    add_executable(PetrolEngine.RmlUiTests test_main.cpp rmlui_test.cpp)
    target_compile_features(PetrolEngine.RmlUiTests PRIVATE cxx_std_20)
    target_include_directories(PetrolEngine.RmlUiTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_include_directories(PetrolEngine.RmlUiTests PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(PetrolEngine.RmlUiTests PRIVATE PetrolEngine.RmlUi PetrolEngine.Core)
    add_test(NAME rmlui COMMAND PetrolEngine.RmlUiTests)
    petrol_configure_test_runtime(rmlui)
endif()

if(PETROL_ENABLE_CSHARP)
    add_executable(PetrolEngine.CSharpTests csharp_runtime_test.cpp)
    target_link_libraries(PetrolEngine.CSharpTests PRIVATE PetrolEngine.CSharp)
    if(PETROL_ENABLE_RMLUI)
        target_link_libraries(PetrolEngine.CSharpTests PRIVATE PetrolEngine.RmlUi)
        target_compile_definitions(PetrolEngine.CSharpTests PRIVATE PETROL_ENABLE_RMLUI)
    endif()
    add_dependencies(PetrolEngine.CSharpTests PetrolEngine.CSharp.TestMode PetrolEngine.CSharp.SandboxViolations)
    get_target_property(csharp_test_assembly PetrolEngine.CSharp.TestMode PETROL_MANAGED_ASSEMBLY)
    get_target_property(csharp_sandbox_bad_assembly PetrolEngine.CSharp.SandboxViolations PETROL_MANAGED_ASSEMBLY)
    add_test(NAME csharp_runtime COMMAND PetrolEngine.CSharpTests
        "${csharp_test_assembly}" "${PETROL_RUNTIME_ROOT}" "${csharp_sandbox_bad_assembly}")
    petrol_configure_test_runtime(csharp_runtime)

    add_executable(PetrolEngine.CSharpMountTests csharp_mount_test.cpp)
    target_compile_features(PetrolEngine.CSharpMountTests PRIVATE cxx_std_20)
    target_link_libraries(PetrolEngine.CSharpMountTests PRIVATE PetrolEngine.CSharp)
    add_dependencies(PetrolEngine.CSharpMountTests PetrolEngine.CSharp.TestMount)
    get_target_property(csharp_mount_assembly PetrolEngine.CSharp.TestMount PETROL_MANAGED_ASSEMBLY)
    add_test(NAME csharp_mount COMMAND PetrolEngine.CSharpMountTests
        "${csharp_mount_assembly}" "${PETROL_RUNTIME_ROOT}")
    petrol_configure_test_runtime(csharp_mount)

    add_executable(PetrolEngine.CSharpSceneTests csharp_scene_test.cpp)
    target_compile_features(PetrolEngine.CSharpSceneTests PRIVATE cxx_std_20)
    target_link_libraries(PetrolEngine.CSharpSceneTests PRIVATE PetrolEngine.CSharp)
    add_dependencies(PetrolEngine.CSharpSceneTests
        PetrolEngine.CSharp.SceneTestMount
        PetrolEngine.CSharp.SceneTestMode
        PetrolEngine.CSharp.SceneFallbackMode)
    get_target_property(csharp_scene_mount_assembly PetrolEngine.CSharp.SceneTestMount PETROL_MANAGED_ASSEMBLY)
    get_target_property(csharp_scene_mode_assembly PetrolEngine.CSharp.SceneTestMode PETROL_MANAGED_ASSEMBLY)
    get_target_property(csharp_scene_fallback_assembly PetrolEngine.CSharp.SceneFallbackMode PETROL_MANAGED_ASSEMBLY)
    add_test(NAME csharp_scene COMMAND PetrolEngine.CSharpSceneTests
        "${csharp_scene_mount_assembly}" "${csharp_scene_mode_assembly}"
        "${csharp_scene_fallback_assembly}" "${PETROL_RUNTIME_ROOT}")
    petrol_configure_test_runtime(csharp_scene)

    get_target_property(csharp_debug_overlay_assembly PetrolEngine.CSharp.DebugOverlay PETROL_MANAGED_ASSEMBLY)
    get_target_property(csharp_sandbox_tests_assembly PetrolEngine.CSharp.SandboxTests PETROL_MANAGED_ASSEMBLY)
    add_test(NAME csharp_sandbox COMMAND "${PETROL_DOTNET}" "${csharp_sandbox_tests_assembly}"
        "${csharp_test_assembly}" "${csharp_debug_overlay_assembly}" "${csharp_sandbox_bad_assembly}")
    petrol_configure_test_runtime(csharp_sandbox)
endif()

add_executable(PetrolEngine.GameMountTests test_main.cpp gamemounts_test.cpp)
target_link_libraries(PetrolEngine.GameMountTests PRIVATE PetrolEngine.Core)
add_test(NAME game_mounts COMMAND PetrolEngine.GameMountTests)
petrol_configure_test_runtime(game_mounts)

if(WIN32)
    add_executable(PetrolEngine.HttpTests test_main.cpp http_request_test.cpp
        ${CMAKE_SOURCE_DIR}/src/network/CurlRequestHandler.cpp)
    target_compile_features(PetrolEngine.HttpTests PRIVATE cxx_std_20)
    target_include_directories(PetrolEngine.HttpTests PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(PetrolEngine.HttpTests PRIVATE libcurl ws2_32)
    add_test(NAME network_http COMMAND PetrolEngine.HttpTests)
    petrol_configure_test_runtime(network_http)
endif()
