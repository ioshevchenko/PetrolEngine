add_library(${PROJECT_NAME}.Core SHARED
        Math/Vector3.hpp
        Math/Vector3.cpp
        Math/Quaternion.hpp
        Math/Quaternion.cpp
        Math/Hash64.cpp
        Math/Hash64.hpp
        Idstring.cpp
        Idstring.hpp
        Language.cpp
        Language.hpp
        Utf8.cpp
        Utf8.h
        LaunchArguments.cpp
        LaunchArguments.hpp
        ModuleContext.cpp
        ModuleContext.hpp
        ScriptUiBridge.cpp
        ScriptUiBridge.hpp
        Singleton.hpp
        SingletonStorage.cpp
        SingletonStorage.hpp
        Manager/PackageManager.cpp
        Manager/PackageManager.hpp
        Color.cpp
        Color.hpp
        AutoCreatedSingleton.hpp
        Timer/Timer.hpp
        Timer/ChildTimer.hpp
        Timer/TimerManager.hpp
        Timer/TimerManager.cpp
        Package/MappedFile.cpp
        Package/MappedFile.h
        Package/IPackageSource.hpp
        Package/ResourceUri.hpp
        Package/ResourceUri.cpp
        Package/ResourceIdentity.hpp
        Package/ResourceIdentity.cpp
        Package/DirectoryPackageSource.hpp
        Package/DirectoryPackageSource.cpp
        Package/MountManager.hpp
        Package/MountManager.cpp
        ResourceResolver.hpp
        ResourceResolver.cpp
        Package/GameDiscovery.hpp
        Package/GameDiscovery.cpp
        Package/IGameMount.hpp
        Package/GameMountRegistry.hpp
        Package/GameMountRegistry.cpp
        XmlReader.hpp
        XmlReader.cpp
        PugiXmlReader.hpp
        PugiXmlReader.cpp
        Math/MD5.hpp
        Math/MD5.cpp
        EventManager.cpp
        EventManager.hpp
        Math/FNVHash.hpp
        Diagnostics/HangWatchdog.hpp
        Diagnostics/HangWatchdog.cpp
        Diagnostics/FrameProfiler.hpp
        Diagnostics/FrameProfiler.cpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationTypes.hpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationAssets.hpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationAssets.cpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationExpression.hpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationExpression.cpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationFormat.cpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationFormat.hpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationLoader.cpp
        ${CMAKE_SOURCE_DIR}/src/animation/AnimationLoader.hpp
)

target_compile_definitions(${PROJECT_NAME}.Core PRIVATE PETROLENGINE_CORE_BUILDING)

target_include_directories(${PROJECT_NAME}.Core INTERFACE
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${PETROL_SDK_INCLUDE_INSTALL_DIR}>
)
target_include_directories(${PROJECT_NAME}.Core PRIVATE
        ${CMAKE_SOURCE_DIR}/src
)

target_link_libraries(${PROJECT_NAME}.Core PRIVATE pugixml)

# HangWatchdog symbolizes the stalled thread's stack through dbghelp.
if (WIN32)
    target_link_libraries(${PROJECT_NAME}.Core PRIVATE dbghelp advapi32)
endif ()
