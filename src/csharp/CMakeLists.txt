include(FetchContent)

set(PETROL_CSHARP_TARGET_FRAMEWORK "net10.0" CACHE STRING "Target framework for the C# module")
set_property(CACHE PETROL_CSHARP_TARGET_FRAMEWORK PROPERTY STRINGS net8.0 net9.0 net10.0 net11.0)
if(NOT PETROL_CSHARP_TARGET_FRAMEWORK MATCHES "^net(8|9|10|11)\\.0$")
    message(FATAL_ERROR "PETROL_CSHARP_TARGET_FRAMEWORK must be net8.0, net9.0, net10.0, or net11.0")
endif()
option(PETROL_BUNDLE_DOTNET_RUNTIME "Copy a private .NET runtime (host/fxr + Microsoft.NETCore.App) into <out>/dotnet" OFF)

find_program(PETROL_DOTNET dotnet)
if(NOT PETROL_DOTNET)
    message(FATAL_ERROR "PETROL_ENABLE_CSHARP requires the .NET SDK")
endif()

set(coral_source "${PROJECT_SOURCE_DIR}/third_party/coral")
if(NOT EXISTS "${coral_source}/Coral.Native")
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(coral
        URL https://codeload.github.com/StudioCherno/Coral/tar.gz/31a0a1b1b4673e678cd09371901f9b66629f14d2
        URL_HASH SHA256=a693ed075a3f9b4e5dd1c5ca1ce34cc3845bca5eda1357f97bf72736d395704b)
    FetchContent_MakeAvailable(coral)
    set(coral_source "${coral_SOURCE_DIR}")
endif()

# nethost from the SDK locates hostfxr at runtime. On Windows the SDK's
# static library uses the Release CRT, so use the import library.
get_filename_component(dotnet_real "${PETROL_DOTNET}" REALPATH)
get_filename_component(dotnet_root "${dotnet_real}" DIRECTORY)
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" processor)
if(processor MATCHES "^(amd64|x86_64)$")
    set(dotnet_arch x64)
elseif(processor MATCHES "^(arm64|aarch64)$")
    set(dotnet_arch arm64)
else()
    message(FATAL_ERROR "Coral requires a supported 64-bit target")
endif()
if(WIN32)
    set(dotnet_rid "win-${dotnet_arch}")
    set(nethost_file nethost.lib)
elseif(APPLE)
    set(dotnet_rid "osx-${dotnet_arch}")
    set(nethost_file libnethost.a)
else()
    set(dotnet_rid "linux-${dotnet_arch}")
    set(nethost_file libnethost.a)
endif()
string(REGEX REPLACE "^net([0-9]+)\\..*$" "\\1" dotnet_major "${PETROL_CSHARP_TARGET_FRAMEWORK}")
file(GLOB nethost_libraries
    "${dotnet_root}/packs/Microsoft.NETCore.App.Host.${dotnet_rid}/${dotnet_major}.*/runtimes/${dotnet_rid}/native/${nethost_file}")
if(NOT nethost_libraries AND UNIX AND NOT APPLE)
    # Distro-packaged .NET SDKs (Fedora, RHEL, Debian/Ubuntu) use distro-specific RIDs
    # such as fedora.44-x64 instead of generic linux-x64.
    file(GLOB nethost_libraries
        "${dotnet_root}/packs/Microsoft.NETCore.App.Host.*-${dotnet_arch}/${dotnet_major}.*/runtimes/*-${dotnet_arch}/native/${nethost_file}")
endif()
if(NOT nethost_libraries)
    message(FATAL_ERROR "Install the .NET ${dotnet_major} SDK host pack for ${dotnet_rid}")
endif()
list(SORT nethost_libraries COMPARE NATURAL ORDER DESCENDING)
list(GET nethost_libraries 0 nethost_library)
get_filename_component(nethost_include "${nethost_library}" DIRECTORY)

file(GLOB coral_native CONFIGURE_DEPENDS "${coral_source}/Coral.Native/Source/Coral/*.cpp")
add_library(Coral.Native STATIC ${coral_native})
target_include_directories(Coral.Native SYSTEM PUBLIC "${coral_source}/Coral.Native/Include")
target_include_directories(Coral.Native PRIVATE "${coral_source}/Coral.Native/Source" "${nethost_include}")
target_precompile_headers(Coral.Native PRIVATE "${coral_source}/Coral.Native/Source/CoralPCH.hpp")
set(coral_compat_header "${CMAKE_CURRENT_SOURCE_DIR}/runtime/CoralCompat.hpp")
if(MSVC)
    target_compile_options(Coral.Native PRIVATE "/FI${coral_compat_header}")
else()
    target_compile_options(Coral.Native PRIVATE "-include" "${coral_compat_header}")
endif()
target_link_libraries(Coral.Native PRIVATE "${nethost_library}" ${CMAKE_DL_LIBS})
if(WIN32)
    target_link_libraries(Coral.Native PRIVATE ole32)
endif()

set(managed_root "${CMAKE_CURRENT_SOURCE_DIR}/managed")
set(coral_output "${CMAKE_CURRENT_BINARY_DIR}/managed/coral")
set(api_output "${CMAKE_CURRENT_BINARY_DIR}/managed/api")
set(debug_overlay_output "${CMAKE_CURRENT_BINARY_DIR}/managed/debug-overlay")
set(coral_project "${coral_source}/Coral.Managed/Coral.Managed-Static.csproj")
set(api_project "${managed_root}/Petrol.Api/Petrol.Api.csproj")
set(coral_dll "${coral_output}/Coral.Managed.dll")
set(coral_config "${coral_output}/Coral.Managed.runtimeconfig.json")
set(api_dll "${api_output}/Petrol.Api.dll")
file(GLOB_RECURSE coral_managed CONFIGURE_DEPENDS "${coral_source}/Coral.Managed/Source/*.cs")
file(GLOB api_sources CONFIGURE_DEPENDS "${managed_root}/Petrol.Api/*.cs")
add_custom_command(
    OUTPUT "${coral_dll}" "${coral_config}"
    COMMAND "${PETROL_DOTNET}" build "${coral_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/coral-artifacts" -o "${coral_output}"
        "-p:TargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}"
        "-p:TargetFrameworks=${PETROL_CSHARP_TARGET_FRAMEWORK}"
        -p:GenerateRuntimeConfigurationFiles=true
    DEPENDS "${coral_project}" ${coral_managed} "${CMAKE_CURRENT_LIST_FILE}"
    VERBATIM)
add_custom_command(
    OUTPUT "${api_dll}"
    COMMAND "${PETROL_DOTNET}" build "${api_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/api-artifacts" -o "${api_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}"
    DEPENDS "${api_project}" ${api_sources} "${CMAKE_CURRENT_LIST_FILE}"
    VERBATIM)
set(debug_overlay_project "${managed_root}/Petrol.DebugOverlay/Petrol.DebugOverlay.csproj")
set(debug_overlay_dll "${debug_overlay_output}/Petrol.DebugOverlay.dll")
file(GLOB debug_overlay_sources CONFIGURE_DEPENDS
    "${managed_root}/Petrol.DebugOverlay/*.cs"
    "${managed_root}/Petrol.DebugOverlay/*.rml"
    "${managed_root}/Petrol.DebugOverlay/*.rcss")
add_custom_command(
    OUTPUT "${debug_overlay_dll}"
    COMMAND "${PETROL_DOTNET}" build "${debug_overlay_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/debug-overlay-artifacts" -o "${debug_overlay_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}" "-p:PetrolApiPath=${api_dll}"
    DEPENDS "${debug_overlay_project}" ${debug_overlay_sources} "${api_dll}" "${CMAKE_CURRENT_LIST_FILE}"
    VERBATIM)
add_custom_target(PetrolEngine.CSharp.DebugOverlay DEPENDS "${debug_overlay_dll}")
set(managed_runtime_files "${coral_dll}" "${coral_config}" "${api_dll}" "${debug_overlay_dll}")
set(native_runtime_files)
if(WIN32)
    list(APPEND native_runtime_files "${nethost_include}/nethost.dll")
endif()
set(runtime_files ${managed_runtime_files} ${native_runtime_files})
set(_managed_copy_commands
    COMMAND "${CMAKE_COMMAND}" -E make_directory
            "${PETROL_RUNTIME_MANAGED_DIR}" "${PETROL_RUNTIME_BIN_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            ${managed_runtime_files} "${PETROL_RUNTIME_MANAGED_DIR}")
if(native_runtime_files)
    list(APPEND _managed_copy_commands
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                ${native_runtime_files} "${PETROL_RUNTIME_BIN_DIR}")
endif()
add_custom_target(PetrolEngine.CSharp.Managed
    ${_managed_copy_commands}
    DEPENDS ${runtime_files}
    VERBATIM)

add_library(PetrolEngine.CSharp STATIC
    runtime/CoralRuntime.cpp
    runtime/CSharpHost.cpp
    runtime/CSharpMount.cpp
    runtime/CSharpResourceBridge.cpp
    runtime/CSharpRuntime.cpp
    runtime/CSharpOverlay.cpp)
target_include_directories(PetrolEngine.CSharp PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(PetrolEngine.CSharp PUBLIC PetrolEngine.Engine PRIVATE Coral.Native)
if(PETROL_ENABLE_RMLUI)
    target_link_libraries(PetrolEngine.CSharp PRIVATE PetrolEngine.RmlUi)
    target_compile_definitions(PetrolEngine.CSharp PRIVATE PETROL_ENABLE_RMLUI)
endif()
add_dependencies(PetrolEngine.CSharp PetrolEngine.CSharp.Managed)
install(FILES ${managed_runtime_files} DESTINATION "${PETROL_INSTALL_MANAGED_BINDIR}")
if(native_runtime_files)
    install(FILES ${native_runtime_files} DESTINATION "${PETROL_INSTALL_RUNTIME_BINDIR}")
endif()

if(PETROL_BUNDLE_DOTNET_RUNTIME)
    set(_petrol_dotnet_fxr_root "${dotnet_root}/host/fxr")
    set(_petrol_dotnet_shared_root "${dotnet_root}/shared/Microsoft.NETCore.App")
    set(_petrol_dotnet_fxr_versions)
    set(_petrol_dotnet_shared_versions)
    file(GLOB _petrol_dotnet_fxr_dirs LIST_DIRECTORIES true "${_petrol_dotnet_fxr_root}/*")
    foreach(_dir IN LISTS _petrol_dotnet_fxr_dirs)
        if(IS_DIRECTORY "${_dir}")
            get_filename_component(_name "${_dir}" NAME)
            if(_name MATCHES "^${dotnet_major}\\.")
                list(APPEND _petrol_dotnet_fxr_versions "${_name}")
            endif()
        endif()
    endforeach()
    file(GLOB _petrol_dotnet_shared_dirs LIST_DIRECTORIES true "${_petrol_dotnet_shared_root}/*")
    foreach(_dir IN LISTS _petrol_dotnet_shared_dirs)
        if(IS_DIRECTORY "${_dir}")
            get_filename_component(_name "${_dir}" NAME)
            if(_name MATCHES "^${dotnet_major}\\.")
                list(APPEND _petrol_dotnet_shared_versions "${_name}")
            endif()
        endif()
    endforeach()
    if(NOT _petrol_dotnet_fxr_versions)
        message(FATAL_ERROR "PETROL_BUNDLE_DOTNET_RUNTIME: host/fxr >= ${dotnet_major}.0 not found in ${dotnet_root}")
    endif()
    if(NOT _petrol_dotnet_shared_versions)
        message(FATAL_ERROR "PETROL_BUNDLE_DOTNET_RUNTIME: shared/Microsoft.NETCore.App >= ${dotnet_major}.0 not found in ${dotnet_root}")
    endif()
    list(SORT _petrol_dotnet_fxr_versions COMPARE NATURAL ORDER DESCENDING)
    list(SORT _petrol_dotnet_shared_versions COMPARE NATURAL ORDER DESCENDING)
    set(_petrol_dotnet_bundle_version "")
    foreach(_ver IN LISTS _petrol_dotnet_shared_versions)
        if(_ver IN_LIST _petrol_dotnet_fxr_versions)
            set(_petrol_dotnet_bundle_version "${_ver}")
            break()
        endif()
    endforeach()
    if(_petrol_dotnet_bundle_version)
        set(_petrol_dotnet_host_version "${_petrol_dotnet_bundle_version}")
        set(_petrol_dotnet_runtime_version "${_petrol_dotnet_bundle_version}")
    else()
        list(GET _petrol_dotnet_fxr_versions 0 _petrol_dotnet_host_version)
        list(GET _petrol_dotnet_shared_versions 0 _petrol_dotnet_runtime_version)
    endif()
    message(STATUS
        "PETROL_BUNDLE_DOTNET_RUNTIME: bundling host/fxr ${_petrol_dotnet_host_version} "
        "and Microsoft.NETCore.App ${_petrol_dotnet_runtime_version} from ${dotnet_root}")
    set(_petrol_dotnet_bundle_root "${PETROL_RUNTIME_ROOT}/dotnet")
    set(_petrol_dotnet_bundle_stamp "${CMAKE_CURRENT_BINARY_DIR}/dotnet-bundle.stamp")
    file(GLOB_RECURSE _petrol_dotnet_bundle_inputs CONFIGURE_DEPENDS
        "${_petrol_dotnet_fxr_root}/${_petrol_dotnet_host_version}/*"
        "${_petrol_dotnet_shared_root}/${_petrol_dotnet_runtime_version}/*")
    add_custom_command(
        OUTPUT "${_petrol_dotnet_bundle_stamp}"
        COMMAND "${CMAKE_COMMAND}" -E rm -rf
                "${_petrol_dotnet_bundle_root}/host" "${_petrol_dotnet_bundle_root}/shared"
        COMMAND "${CMAKE_COMMAND}" -E make_directory
                "${_petrol_dotnet_bundle_root}/host/fxr/${_petrol_dotnet_host_version}"
                "${_petrol_dotnet_bundle_root}/shared/Microsoft.NETCore.App/${_petrol_dotnet_runtime_version}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${_petrol_dotnet_fxr_root}/${_petrol_dotnet_host_version}"
                "${_petrol_dotnet_bundle_root}/host/fxr/${_petrol_dotnet_host_version}"
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${_petrol_dotnet_shared_root}/${_petrol_dotnet_runtime_version}"
                "${_petrol_dotnet_bundle_root}/shared/Microsoft.NETCore.App/${_petrol_dotnet_runtime_version}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${_petrol_dotnet_bundle_stamp}"
        DEPENDS ${_petrol_dotnet_bundle_inputs}
        COMMENT "Staging private .NET runtime to ${_petrol_dotnet_bundle_root}"
        VERBATIM)
    add_custom_target(PetrolEngine.CSharp.DotNetRuntime ALL DEPENDS "${_petrol_dotnet_bundle_stamp}")
    add_dependencies(PetrolEngine.CSharp.Managed PetrolEngine.CSharp.DotNetRuntime)
    install(DIRECTORY "${_petrol_dotnet_fxr_root}/${_petrol_dotnet_host_version}/"
            DESTINATION "dotnet/host/fxr/${_petrol_dotnet_host_version}")
    install(DIRECTORY "${_petrol_dotnet_shared_root}/${_petrol_dotnet_runtime_version}/"
            DESTINATION "dotnet/shared/Microsoft.NETCore.App/${_petrol_dotnet_runtime_version}")
endif()

set(test_project "${managed_root}/Petrol.TestMode/Petrol.TestMode.csproj")
set(test_output "${CMAKE_CURRENT_BINARY_DIR}/test-mode")
file(GLOB test_sources CONFIGURE_DEPENDS "${managed_root}/Petrol.TestMode/*.cs")
add_custom_command(
    OUTPUT "${test_output}/Petrol.TestMode.dll"
    COMMAND "${PETROL_DOTNET}" build "${test_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/test-artifacts" -o "${test_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}" "-p:PetrolApiPath=${api_dll}"
    DEPENDS "${test_project}" ${test_sources} "${api_dll}"
    VERBATIM)
add_custom_target(PetrolEngine.CSharp.TestMode DEPENDS "${test_output}/Petrol.TestMode.dll")
set_property(TARGET PetrolEngine.CSharp.TestMode PROPERTY PETROL_MANAGED_ASSEMBLY
    "${test_output}/Petrol.TestMode.dll")

set(test_mount_project "${managed_root}/Petrol.TestMount/Petrol.TestMount.csproj")
set(test_mount_output "${CMAKE_CURRENT_BINARY_DIR}/test-mount")
file(GLOB test_mount_sources CONFIGURE_DEPENDS "${managed_root}/Petrol.TestMount/*.cs")
add_custom_command(
    OUTPUT "${test_mount_output}/Petrol.TestMount.dll"
    COMMAND "${PETROL_DOTNET}" build "${test_mount_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/test-mount-artifacts" -o "${test_mount_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}" "-p:PetrolApiPath=${api_dll}"
    DEPENDS "${test_mount_project}" ${test_mount_sources} "${api_dll}"
    VERBATIM)
add_custom_target(PetrolEngine.CSharp.TestMount DEPENDS "${test_mount_output}/Petrol.TestMount.dll")
set_property(TARGET PetrolEngine.CSharp.TestMount PROPERTY PETROL_MANAGED_ASSEMBLY
    "${test_mount_output}/Petrol.TestMount.dll")

set(scene_test_mount_project "${managed_root}/Petrol.SceneTestMount/Petrol.SceneTestMount.csproj")
set(scene_test_mount_output "${CMAKE_CURRENT_BINARY_DIR}/scene-test-mount")
file(GLOB scene_test_mount_sources CONFIGURE_DEPENDS "${managed_root}/Petrol.SceneTestMount/*.cs")
add_custom_command(
    OUTPUT "${scene_test_mount_output}/Petrol.SceneTestMount.dll"
    COMMAND "${PETROL_DOTNET}" build "${scene_test_mount_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/scene-test-mount-artifacts" -o "${scene_test_mount_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}" "-p:PetrolApiPath=${api_dll}"
    DEPENDS "${scene_test_mount_project}" ${scene_test_mount_sources} "${api_dll}"
    VERBATIM)
add_custom_target(PetrolEngine.CSharp.SceneTestMount DEPENDS "${scene_test_mount_output}/Petrol.SceneTestMount.dll")
set_property(TARGET PetrolEngine.CSharp.SceneTestMount PROPERTY PETROL_MANAGED_ASSEMBLY
    "${scene_test_mount_output}/Petrol.SceneTestMount.dll")

set(scene_test_mode_project "${managed_root}/Petrol.SceneTestMode/Petrol.SceneTestMode.csproj")
set(scene_test_mode_output "${CMAKE_CURRENT_BINARY_DIR}/scene-test-mode")
file(GLOB scene_test_mode_sources CONFIGURE_DEPENDS "${managed_root}/Petrol.SceneTestMode/*.cs")
add_custom_command(
    OUTPUT "${scene_test_mode_output}/Petrol.SceneTestMode.dll"
    COMMAND "${PETROL_DOTNET}" build "${scene_test_mode_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/scene-test-mode-artifacts" -o "${scene_test_mode_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}" "-p:PetrolApiPath=${api_dll}"
    DEPENDS "${scene_test_mode_project}" ${scene_test_mode_sources} "${api_dll}"
    VERBATIM)
add_custom_target(PetrolEngine.CSharp.SceneTestMode DEPENDS "${scene_test_mode_output}/Petrol.SceneTestMode.dll")
set_property(TARGET PetrolEngine.CSharp.SceneTestMode PROPERTY PETROL_MANAGED_ASSEMBLY
    "${scene_test_mode_output}/Petrol.SceneTestMode.dll")

set(scene_fallback_mode_project "${managed_root}/Petrol.SceneFallbackMode/Petrol.SceneFallbackMode.csproj")
set(scene_fallback_mode_output "${CMAKE_CURRENT_BINARY_DIR}/scene-fallback-mode")
file(GLOB scene_fallback_mode_sources CONFIGURE_DEPENDS "${managed_root}/Petrol.SceneFallbackMode/*.cs")
add_custom_command(
    OUTPUT "${scene_fallback_mode_output}/Petrol.SceneFallbackMode.dll"
    COMMAND "${PETROL_DOTNET}" build "${scene_fallback_mode_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/scene-fallback-mode-artifacts" -o "${scene_fallback_mode_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}" "-p:PetrolApiPath=${api_dll}"
    DEPENDS "${scene_fallback_mode_project}" ${scene_fallback_mode_sources} "${api_dll}"
    VERBATIM)
add_custom_target(PetrolEngine.CSharp.SceneFallbackMode DEPENDS "${scene_fallback_mode_output}/Petrol.SceneFallbackMode.dll")
set_property(TARGET PetrolEngine.CSharp.SceneFallbackMode PROPERTY PETROL_MANAGED_ASSEMBLY
    "${scene_fallback_mode_output}/Petrol.SceneFallbackMode.dll")

set(sandbox_bad_project "${managed_root}/Petrol.SandboxViolations/Petrol.SandboxViolations.csproj")
set(sandbox_bad_output "${CMAKE_CURRENT_BINARY_DIR}/sandbox-violations")
file(GLOB sandbox_bad_sources CONFIGURE_DEPENDS "${managed_root}/Petrol.SandboxViolations/*.cs")
add_custom_command(
    OUTPUT "${sandbox_bad_output}/Petrol.SandboxViolations.dll"
    COMMAND "${PETROL_DOTNET}" build "${sandbox_bad_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/sandbox-violations-artifacts" -o "${sandbox_bad_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}" "-p:PetrolApiPath=${api_dll}"
    DEPENDS "${sandbox_bad_project}" ${sandbox_bad_sources} "${api_dll}"
    VERBATIM)
add_custom_target(PetrolEngine.CSharp.SandboxViolations ALL
    DEPENDS "${sandbox_bad_output}/Petrol.SandboxViolations.dll")
set_property(TARGET PetrolEngine.CSharp.SandboxViolations PROPERTY PETROL_MANAGED_ASSEMBLY
    "${sandbox_bad_output}/Petrol.SandboxViolations.dll")

set(sandbox_tests_project "${managed_root}/Petrol.SandboxTests/Petrol.SandboxTests.csproj")
set(sandbox_tests_output "${CMAKE_CURRENT_BINARY_DIR}/sandbox-tests")
file(GLOB sandbox_tests_sources CONFIGURE_DEPENDS "${managed_root}/Petrol.SandboxTests/*.cs")
add_custom_command(
    OUTPUT "${sandbox_tests_output}/Petrol.SandboxTests.dll"
    COMMAND "${PETROL_DOTNET}" build "${sandbox_tests_project}" -c Release
        --artifacts-path "${CMAKE_CURRENT_BINARY_DIR}/sandbox-tests-artifacts" -o "${sandbox_tests_output}"
        "-p:PetrolTargetFramework=${PETROL_CSHARP_TARGET_FRAMEWORK}" "-p:PetrolApiPath=${api_dll}"
    DEPENDS "${sandbox_tests_project}" ${sandbox_tests_sources} "${api_dll}"
    VERBATIM)
add_custom_target(PetrolEngine.CSharp.SandboxTests ALL
    DEPENDS "${sandbox_tests_output}/Petrol.SandboxTests.dll"
            PetrolEngine.CSharp.TestMode
            PetrolEngine.CSharp.DebugOverlay
            PetrolEngine.CSharp.SandboxViolations)
set_property(TARGET PetrolEngine.CSharp.SandboxTests PROPERTY PETROL_MANAGED_ASSEMBLY
    "${sandbox_tests_output}/Petrol.SandboxTests.dll")
set_property(TARGET PetrolEngine.CSharp.DebugOverlay PROPERTY PETROL_MANAGED_ASSEMBLY
    "${debug_overlay_dll}")
