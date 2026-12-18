cmake_minimum_required(VERSION 3.16)
project(PetrolEngine VERSION 1.0.0)

# Export the compilation database and mirror it into the source root so clangd finds it
# automatically — independent of which build dir the IDE (CLion: build/debug, cmake-build-*)
# configured. Symlink when allowed, copy as fallback (Windows without symlink privilege).
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(EXISTS "${CMAKE_BINARY_DIR}/compile_commands.json")
    file(CREATE_LINK
        "${CMAKE_BINARY_DIR}/compile_commands.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/compile_commands.json"
        COPY_ON_ERROR SYMBOLIC)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(Engine.Configurations)

if(WIN32)
    set(PLATFORM "win32")
elseif(APPLE)
    set(PLATFORM "darwin")
elseif(UNIX)
    set(PLATFORM "linux")
else()
    set(PLATFORM "unknown")
endif()

string(TOLOWER "${CMAKE_BUILD_TYPE}" BUILD_TYPE_LOWER)

# Set default build type to Release if not specified
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Choose the type of build." FORCE)
endif()

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(DEBUG_CONSOLE ON)
endif()

include(Engine.Build)

# Root of the exported C++ module SDK include tree (headers are staged here by `cmake --install`).
set(PETROL_SDK_INCLUDE_DIR "${COMPILE_OUTPUT_FOLDER}/include")
# INSTALL_INTERFACE include directories must not be absolute (CMake rejects paths inside the
# build tree); express the SDK include root relative to the install prefix instead.
file(RELATIVE_PATH PETROL_SDK_INCLUDE_INSTALL_DIR
        "${CMAKE_INSTALL_PREFIX}" "${PETROL_SDK_INCLUDE_DIR}")

# Base subsystems (src/csharp, src/rmlui) stay ON by default; turn them OFF for minimal/headless builds.
option(PETROL_ENABLE_CSHARP "Build base C# runtime (src/csharp) via Coral" ON)
option(PETROL_ENABLE_RMLUI "Build base RmlUi HTML/CSS UI backend (src/rmlui)" ON)

# DiligentCore defaults Release MSVC flags to /GL, which is incompatible with
# CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS' object scan for empty translation units. Match the
# CMakePresets AVX2-only default unless the caller overrides it explicitly.
if(MSVC AND NOT DEFINED DILIGENT_MSVC_RELEASE_COMPILE_OPTIONS)
    set(DILIGENT_MSVC_RELEASE_COMPILE_OPTIONS "/arch:AVX2" CACHE STRING
            "Additional MSVC compile options for release configurations")
endif()

if (WIN32)
    include(Engine.Win32)
endif()

add_subdirectory(third_party)
# Imported wrapper targets isolate exported engine targets from third-party build targets
# (SDL3, pugixml, Diligent) in the CMake SDK export.
include(Engine.ThirdParty)
add_subdirectory(src)
# Exports PetrolEngine::Engine/Core/Render/... and generates find_package(PetrolEngine) data.
include(Engine.Sdk)

enable_testing()
add_subdirectory(tests)
