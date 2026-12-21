# The engine/core libraries are shared so dynamic C++ modules (PetrolEngine.dll)
# can link the same C++ interfaces/singletons exported by the host without C ABI marshalling.
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)

add_executable(${PROJECT_NAME} main.cpp)
add_library(${PROJECT_NAME}.Engine SHARED
        engine/Engine.hpp
        engine/Engine.cpp
        engine/ManagedSceneRuntime.hpp
        engine/ManagedSceneRuntime.cpp
        engine/GameMode.hpp
        engine/GameMode.cpp
        engine/ModuleManifest.hpp
        engine/ModuleManifest.cpp
        engine/ModuleCpp.hpp
        engine/ModuleHost.hpp
        engine/ModuleHost.cpp
        engine/EngineModule.hpp
        engine/EngineModule.cpp
        engine/RmlUiScriptBridge.hpp
        world/Scene.cpp
        world/Scene.hpp
        world/Manager/UnitManager.cpp
        world/Manager/UnitManager.h
        world/SessionLifecycle.hpp
        world/GameObject.cpp
        world/GameObject.hpp
        world/Animation/AnimationController.cpp
        world/Animation/AnimationController.hpp
        world/SceneNode.cpp
        world/SceneNode.hpp
        world/Navigation/NavField.cpp
        world/Navigation/NavField.hpp
        world/Navigation/NavigationSystem.cpp
        world/Navigation/NavigationSystem.hpp
        world/Navigation/NavSearchService.cpp
        world/Navigation/NavSearchService.hpp
        world/Navigation/CoverField.cpp
        world/Navigation/CoverField.hpp
        world/Navigation/ObstacleField.cpp
        world/Navigation/ObstacleField.hpp
        world/RayCastService.cpp
        world/RayCastService.hpp
        world/InViewQuery.cpp
        world/InViewQuery.hpp
        world/Navigation/NavLinkFilter.cpp
        world/Navigation/NavLinkFilter.hpp
        world/MaterialAssetProvider.cpp
        world/MaterialAssetProvider.hpp
        world/MaterialConfig.cpp
        world/MaterialConfig.hpp
        world/PhysicsTemplateSettings.cpp
        world/PhysicsTemplateSettings.hpp
        world/WorldRegistries.cpp
)

add_subdirectory(core)
add_subdirectory(scripting)
add_subdirectory(physics)
add_subdirectory(input)
add_subdirectory(sound)
add_subdirectory(video)
add_subdirectory(network)
add_subdirectory(render)
add_subdirectory(other)
if(PETROL_ENABLE_RMLUI)
    add_subdirectory(rmlui)
    target_link_libraries(${PROJECT_NAME} PRIVATE PetrolEngine.RmlUi)
    target_compile_definitions(${PROJECT_NAME} PRIVATE PETROL_ENABLE_RMLUI)
endif()

if(PETROL_ENABLE_CSHARP)
    add_subdirectory(csharp)
    target_link_libraries(${PROJECT_NAME} PRIVATE PetrolEngine.CSharp)
    target_compile_definitions(${PROJECT_NAME} PRIVATE PETROL_ENABLE_CSHARP)
endif()

option(DEBUG_CONSOLE "Enable console window for debugging" OFF)

target_link_libraries(${PROJECT_NAME} PRIVATE
        ${PROJECT_NAME}.Engine
        ${PROJECT_NAME}.Scripting
)
target_link_libraries(${PROJECT_NAME}.Engine PUBLIC
        ${PROJECT_NAME}.Core
        ${PROJECT_NAME}.Physics
        ${PROJECT_NAME}.Input
        ${PROJECT_NAME}.Sound
        ${PROJECT_NAME}.Video
        ${PROJECT_NAME}.Network
        ${PROJECT_NAME}.Render
        ${PROJECT_NAME}.Other
        PetrolEngine::pugixml
)
target_include_directories(${PROJECT_NAME}.Engine PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${PETROL_SDK_INCLUDE_INSTALL_DIR}>
)
if(CMAKE_DL_LIBS)
    target_link_libraries(${PROJECT_NAME}.Engine PRIVATE ${CMAKE_DL_LIBS})
endif()

# CONFIGURE_DEPENDS re-globs at build time so newly added shader files are picked up
# without a manual reconfigure (content changes to existing files trigger via mtime).
file(GLOB_RECURSE SHADER_FILES CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/shaders/*")
add_custom_command(
        OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/shaders.stamp"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_SOURCE_DIR}/shaders"
                # Use the configured output dir (not $<TARGET_FILE_DIR:exe>) so this command
                # does NOT depend on the exe target — that would create an exe<->CopyShaders
                # cycle once the exe depends on CopyShaders below.
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders"
        COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_CURRENT_BINARY_DIR}/shaders.stamp"
        DEPENDS ${SHADER_FILES}
        COMMENT "Copying shaders to output directory"
)
add_custom_target(CopyShaders ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/shaders.stamp")
# Building just `--target PetrolEngine` (CLion's Run, my CLI builds) skips ALL targets, so
# without this the runtime shaders/ went stale. The stamp DEPENDS on the shader files, so a
# shader-only edit also re-copies on the next exe build.
add_dependencies(${PROJECT_NAME} CopyShaders)

# Ship the default mode manifest beside the executable so discovery works without --mode.
# mode.json is optional (it may be absent in a clean checkout), so only wire the copy
# command/target when it exists.
if(EXISTS "${CMAKE_SOURCE_DIR}/mode.json")
    add_custom_command(
            OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/mode.json.stamp"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_SOURCE_DIR}/mode.json"
                    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mode.json"
            COMMAND ${CMAKE_COMMAND} -E touch "${CMAKE_CURRENT_BINARY_DIR}/mode.json.stamp"
            DEPENDS "${CMAKE_SOURCE_DIR}/mode.json"
            COMMENT "Copying mode.json to output directory"
    )
    add_custom_target(CopyModeManifest ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/mode.json.stamp")
    add_dependencies(${PROJECT_NAME} CopyModeManifest)
endif()

install(TARGETS ${PROJECT_NAME} RUNTIME
        DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

set_target_properties(${PROJECT_NAME} PROPERTIES
        OUTPUT_NAME "${PROJECT_NAME}_${PLATFORM}_$<LOWER_CASE:$<CONFIG>>"
)
set_target_properties(${PROJECT_NAME}.Engine PROPERTIES
        OUTPUT_NAME "${PROJECT_NAME}"
)

