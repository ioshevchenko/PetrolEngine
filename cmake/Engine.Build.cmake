include_guard()

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Optional dedicated artifact root for build-tree runtime outputs. Without it every Release build
# configuration writes to <repo>/bin/<arch>/<CONFIG>. Install destinations stay relative
# (GNUInstallDirs: bin/, lib/, include/) so `cmake --install --prefix <dir>` is relocatable.
set(PETROL_ARTIFACT_DIR "" CACHE PATH
        "Override output directory for built binaries and runtime files")
if(PETROL_ARTIFACT_DIR)
    set(PETROL_RUNTIME_ROOT "${PETROL_ARTIFACT_DIR}")
else()
    set(PETROL_RUNTIME_ROOT "${CMAKE_SOURCE_DIR}/bin/${CMAKE_SYSTEM_PROCESSOR}/$<CONFIG>")
endif()
# Backwards-compatible name used by a few diagnostics/third-party scripts.
set(COMPILE_OUTPUT_FOLDER "${PETROL_RUNTIME_ROOT}")

if(WIN32)
    set(PETROL_RUNTIME_PLATFORM_DIR "win64")
elseif(APPLE)
    set(PETROL_RUNTIME_PLATFORM_DIR "macos")
else()
    set(PETROL_RUNTIME_PLATFORM_DIR "linux64")
endif()

# Runtime layout (mirrors s&box / Source 2):
#   <root>/PetrolEngine.exe
#   <root>/bin/<plat>/     native engine + third-party DLLs
#   <root>/bin/managed/    Coral.Managed + Petrol.Api + Petrol.DebugOverlay
#   <root>/core/shaders/   core shaders
#   <root>/modules/        dynamic modules
#   <root>/cache/, logs/, user_data/
set(PETROL_RUNTIME_BIN_DIR "${PETROL_RUNTIME_ROOT}/bin/${PETROL_RUNTIME_PLATFORM_DIR}")
set(PETROL_RUNTIME_MANAGED_DIR "${PETROL_RUNTIME_ROOT}/bin/managed")
set(PETROL_RUNTIME_SHADERS_DIR "${PETROL_RUNTIME_ROOT}/core/shaders")

# Install-tree equivalents (relative to CMAKE_INSTALL_PREFIX).
set(PETROL_INSTALL_RUNTIME_BINDIR "${CMAKE_INSTALL_BINDIR}/${PETROL_RUNTIME_PLATFORM_DIR}")
set(PETROL_INSTALL_MANAGED_BINDIR "${CMAKE_INSTALL_BINDIR}/managed")
set(PETROL_INSTALL_SHADERS_DIR "core/shaders")

# Native shared libraries and executables default into bin/<plat>. The launcher and tests override
# their own output directory explicitly. Import/static libraries stay in the build tree, never in
# the runtime output folder. Debug symbols also stay out of the runtime tree.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PETROL_RUNTIME_BIN_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${PETROL_RUNTIME_BIN_DIR}")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/pdb")
set(CMAKE_COMPILE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/pdb")
# Multi-config generators (Visual Studio) otherwise append an extra per-config
# subdirectory when COMPILE_OUTPUT_FOLDER has no $<CONFIG> (for example with
# PETROL_ARTIFACT_DIR pointed at a fixed SDK folder), while custom copy commands
# use the unmodified directory. Pin per-config output directories to the same root.
foreach(_petrol_config Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${_petrol_config}" _petrol_config_upper)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_petrol_config_upper}
            "${PETROL_RUNTIME_BIN_DIR}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_petrol_config_upper}
            "${PETROL_RUNTIME_BIN_DIR}")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_petrol_config_upper}
            "${CMAKE_BINARY_DIR}/lib")
    set(CMAKE_PDB_OUTPUT_DIRECTORY_${_petrol_config_upper}
            "${CMAKE_BINARY_DIR}/pdb")
    set(CMAKE_COMPILE_PDB_OUTPUT_DIRECTORY_${_petrol_config_upper}
            "${CMAKE_BINARY_DIR}/pdb")
endforeach()
set(BUILD_SHARED_LIBS ON)

add_compile_definitions(
        $<$<CONFIG:Debug>:_DEBUG>
        $<$<CONFIG:Release,Distribution>:NDEBUG>
)
