# Slang Shader Compiler — pre-built SDK (shared library)
# Download from: https://github.com/shader-slang/slang/releases
# Extract so that lib/, include/, and bin/ are under SLANG_ROOT.
# SLANG_ROOT may be passed with -DSLANG_ROOT=<path>, set through the SLANG_ROOT
# environment variable, or left to fall back to this directory (third_party/slang).

if(NOT DEFINED SLANG_ROOT OR "${SLANG_ROOT}" STREQUAL "")
    if(DEFINED ENV{SLANG_ROOT} AND NOT "$ENV{SLANG_ROOT}" STREQUAL "")
        set(SLANG_ROOT "$ENV{SLANG_ROOT}")
    else()
        set(SLANG_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()
get_filename_component(SLANG_ROOT "${SLANG_ROOT}" ABSOLUTE)

add_library(slang SHARED IMPORTED GLOBAL)

if(NOT EXISTS "${SLANG_ROOT}/include/slang.h")
    message(FATAL_ERROR
        "Slang SDK not found in ${SLANG_ROOT}. Download from:\n"
        "  https://github.com/shader-slang/slang/releases\n"
        "and pass -DSLANG_ROOT=<path>, set the SLANG_ROOT environment variable, or extract\n"
        "into ${CMAKE_CURRENT_SOURCE_DIR}/ so that include/slang.h exists.")
endif()

set_target_properties(slang PROPERTIES
    INTERFACE_INCLUDE_DIRECTORIES "${SLANG_ROOT}/include"
)

if(WIN32)
    set_target_properties(slang PROPERTIES
        IMPORTED_LOCATION "${SLANG_ROOT}/bin/slang.dll"
        IMPORTED_IMPLIB   "${SLANG_ROOT}/lib/slang.lib"
    )

    set(_slang_runtime_dlls
        "${SLANG_ROOT}/bin/slang.dll"
        "${SLANG_ROOT}/bin/slang-rt.dll"
        "${SLANG_ROOT}/bin/slang-compiler.dll"
    )
    add_custom_target(SlangCopy ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${_slang_runtime_dlls}
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMENT "Copying Slang DLLs"
        VERBATIM
    )
    install(FILES ${_slang_runtime_dlls} DESTINATION "${PETROL_INSTALL_RUNTIME_BINDIR}")
elseif(APPLE)
    set_target_properties(slang PROPERTIES
        IMPORTED_LOCATION "${SLANG_ROOT}/lib/libslang.dylib"
    )
else()
    set_target_properties(slang PROPERTIES
        IMPORTED_LOCATION "${SLANG_ROOT}/lib/libslang.so"
    )
    file(GLOB _slang_linux_libs "${SLANG_ROOT}/lib/libslang*.so*")
    if(_slang_linux_libs)
        install(FILES ${_slang_linux_libs} DESTINATION "${PETROL_INSTALL_RUNTIME_BINDIR}")
    endif()
endif()
