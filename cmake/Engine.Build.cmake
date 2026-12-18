include_guard()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Optional dedicated artifact root. Without it every Release build configuration writes to
# <repo>/bin/<arch>/Release, which makes it impossible to tell which build produced an EXE when
# multiple build dirs coexist. Pass -DPETROL_ARTIFACT_DIR=<dir> for an isolated staging tree.
set(PETROL_ARTIFACT_DIR "" CACHE PATH
        "Override output directory for built binaries and runtime files")
if(PETROL_ARTIFACT_DIR)
    set(COMPILE_OUTPUT_FOLDER "${PETROL_ARTIFACT_DIR}")
else()
    set(COMPILE_OUTPUT_FOLDER "${CMAKE_SOURCE_DIR}/bin/${CMAKE_SYSTEM_PROCESSOR}/$<CONFIG>")
endif()
set(CMAKE_INSTALL_BINDIR "${COMPILE_OUTPUT_FOLDER}")
set(CMAKE_INSTALL_LIBDIR "${COMPILE_OUTPUT_FOLDER}")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${COMPILE_OUTPUT_FOLDER}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${COMPILE_OUTPUT_FOLDER}")
set(CMAKE_PDB_OUTPUT_DIRECTORY "${COMPILE_OUTPUT_FOLDER}")
set(CMAKE_COMPILE_PDB_OUTPUT_DIRECTORY "${COMPILE_OUTPUT_FOLDER}")
# Multi-config generators (Visual Studio) otherwise append an extra per-config
# subdirectory when COMPILE_OUTPUT_FOLDER has no $<CONFIG> (for example with
# PETROL_ARTIFACT_DIR pointed at a fixed SDK folder), while custom copy commands
# use the unmodified directory. Pin per-config output directories to the same root.
foreach(_petrol_config Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${_petrol_config}" _petrol_config_upper)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_petrol_config_upper} "${COMPILE_OUTPUT_FOLDER}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_petrol_config_upper} "${COMPILE_OUTPUT_FOLDER}")
    set(CMAKE_PDB_OUTPUT_DIRECTORY_${_petrol_config_upper} "${COMPILE_OUTPUT_FOLDER}")
    set(CMAKE_COMPILE_PDB_OUTPUT_DIRECTORY_${_petrol_config_upper} "${COMPILE_OUTPUT_FOLDER}")
endforeach()
set(BUILD_SHARED_LIBS ON)

add_compile_definitions(
        $<$<CONFIG:Debug>:_DEBUG>
        $<$<CONFIG:Release,Distribution>:NDEBUG>
)
