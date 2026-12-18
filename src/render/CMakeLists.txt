cmake_minimum_required(VERSION 3.13)

add_library(${PROJECT_NAME}.Render SHARED
        Manager/EffectManager.cpp
        Manager/EffectManager.hpp
        LightIntensityTable.cpp
        LightIntensityTable.hpp
        Rect.hpp
        Camera.hpp
        Viewport.hpp
        Viewport.cpp
        IRenderer.hpp
        MaterialDrawData.hpp
        RendererState.cpp
        TextureAssetProvider.cpp
        TextureAssetProvider.hpp
        Font/Font.cpp
        Font/Font.h
        Font/FontManager.cpp
        Font/FontManager.h
        NativeWindow.cpp
        NativeWindow.hpp
        DiligentRenderer.cpp
        DiligentRenderer.hpp
        DDSParser.cpp
        DDSParser.hpp
        Manager/TextureManager.cpp
        Manager/TextureManager.hpp
        Manager/TextureCache.cpp
        Manager/TextureCache.hpp
        Font/FontGlyph.hpp
        Font/FontCharMap.hpp
        Font/FontKerning.hpp
        Font/FontLoader.cpp
        Font/FontLoader.hpp
        Model/ModelAsset.hpp
        Model/ModelLoader.cpp
        Model/ModelLoader.hpp
        Mesh.cpp
        Mesh.hpp
        Skeleton.cpp
        Skeleton.hpp
        AnimExpression.cpp
        AnimExpression.hpp
        Animation.cpp
        Animation.hpp
        AnimationStateMachine.cpp
        AnimationStateMachine.hpp
        StateInstance.cpp
        StateInstance.hpp
        Shader/RenderTemplateTable.cpp
        Shader/RenderTemplateTable.hpp
        Shader/ShaderCache.cpp
        Shader/ShaderCache.hpp
        Shader/ShaderDesc.cpp
        Shader/ShaderDesc.hpp
        Shader/ShaderIdentity.cpp
        Shader/ShaderIdentity.hpp
        Shader/ShaderManager.cpp
        Shader/ShaderManager.hpp
        Shader/ShaderRoot.hpp
        Shader/PipelineConfig.cpp
        Shader/PipelineConfig.hpp
        Shader/SlangCompiler.cpp
        Shader/SlangCompiler.hpp
)

target_link_libraries(${PROJECT_NAME}.Render
        PUBLIC
                ${PROJECT_NAME}.Core
                PetrolEngine::SDL3
                PetrolEngine::pugixml
                # Every internal DiligentCore module links Diligent-BuildSettings PRIVATE for
                # its own compile (it's where PLATFORM_WIN32=1 etc. come from, see
                # third_party/DiligentCore/CMakeLists.txt Diligent-PublicBuildSettings/
                # Diligent-BuildSettings) -- DiligentCore expects the CONSUMING application to
                # link it too (the pattern every DiligentCore sample and its own
                # DiligentCore-IncludeTest use). This library's own sources
                # (NativeWindow.hpp/.cpp, Mesh.hpp, Manager/TextureManager.hpp, ...) include
                # DiligentCore platform headers directly and fail with "Unknown platform"
                # without it. PUBLIC so any executable linking this library gets it
                # transitively too.
                PetrolEngine::Diligent
        PRIVATE
                slang
)

target_include_directories(${PROJECT_NAME}.Render PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src>
        # Shared GUI cbuffer layout (engine/gui_constants.h) lives with the shaders so
        # both C++ and the .slang quad shaders include the one definition.
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/shaders>
        $<INSTALL_INTERFACE:${PETROL_SDK_INCLUDE_INSTALL_DIR}>
)

if(TARGET SlangCopy)
    add_dependencies(${PROJECT_NAME}.Render SlangCopy)
endif()

install(TARGETS ${PROJECT_NAME}.Render
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}   # Windows DLL
        LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR}   # Linux / macOS
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
