add_library(${PROJECT_NAME}.Video SHARED
        VideoDecoder.cpp
        VideoDecoder.hpp
)

# The public header (VideoDecoder.hpp) is FFmpeg-free, so consumers (ui) include
# it via the src root without needing libav* in their include path.
target_include_directories(${PROJECT_NAME}.Video PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${PETROL_SDK_INCLUDE_INSTALL_DIR}>
)

# FFmpeg lookup order:
#   1. -DFFMPEG_ROOT=<path> or the FFMPEG_ROOT environment variable
#   2. local, git-ignored third_party/ffmpeg/
#   3. system paths / pkg-config (Linux/macOS)
set(_ffmpeg_root "")
if(DEFINED FFMPEG_ROOT AND NOT "${FFMPEG_ROOT}" STREQUAL "")
    set(_ffmpeg_root "${FFMPEG_ROOT}")
elseif(DEFINED ENV{FFMPEG_ROOT} AND NOT "$ENV{FFMPEG_ROOT}" STREQUAL "")
    set(_ffmpeg_root "$ENV{FFMPEG_ROOT}")
elseif(EXISTS "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/include")
    # Only use a local third_party/ffmpeg/ drop if its libraries match the target OS
    # (prevents a Windows third_party/ffmpeg/ drop from shadowing Linux pkg-config in WSL).
    if(WIN32)
        file(GLOB _ffmpeg_local_libs "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/lib/*avcodec*.lib")
    else()
        file(GLOB _ffmpeg_local_libs
                "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/lib/libavcodec.so*"
                "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/lib/libavcodec.dylib"
                "${CMAKE_SOURCE_DIR}/third_party/ffmpeg/lib/libavcodec.a")
    endif()
    if(_ffmpeg_local_libs)
        set(_ffmpeg_root "${CMAKE_SOURCE_DIR}/third_party/ffmpeg")
    endif()
endif()

if(_ffmpeg_root)
    get_filename_component(_ffmpeg_root "${_ffmpeg_root}" ABSOLUTE)
    find_path(AVCODEC_INCLUDE_DIR NAMES libavcodec/avcodec.h
            PATHS "${_ffmpeg_root}/include" NO_DEFAULT_PATH)
    find_library(AVCODEC_LIBRARY NAMES avcodec
            PATHS "${_ffmpeg_root}/lib" NO_DEFAULT_PATH)

    find_path(AVFORMAT_INCLUDE_DIR NAMES libavformat/avformat.h
            PATHS "${_ffmpeg_root}/include" NO_DEFAULT_PATH)
    find_library(AVFORMAT_LIBRARY NAMES avformat
            PATHS "${_ffmpeg_root}/lib" NO_DEFAULT_PATH)

    find_path(AVUTIL_INCLUDE_DIR NAMES libavutil/avutil.h
            PATHS "${_ffmpeg_root}/include" NO_DEFAULT_PATH)
    find_library(AVUTIL_LIBRARY NAMES avutil
            PATHS "${_ffmpeg_root}/lib" NO_DEFAULT_PATH)

    find_path(SWSCALE_INCLUDE_DIR NAMES libswscale/swscale.h
            PATHS "${_ffmpeg_root}/include" NO_DEFAULT_PATH)
    find_library(SWSCALE_LIBRARY NAMES swscale
            PATHS "${_ffmpeg_root}/lib" NO_DEFAULT_PATH)
else()
    set(FFMPEG_PC_INCLUDE_DIRS "")
    set(FFMPEG_PC_LIBRARY_DIRS "")
    if(UNIX)
        find_package(PkgConfig QUIET)
        if(PKG_CONFIG_FOUND)
            pkg_check_modules(FFMPEG_PC QUIET libavcodec libavformat libavutil libswscale)
        endif()
    endif()

    find_path(AVCODEC_INCLUDE_DIR NAMES libavcodec/avcodec.h HINTS ${FFMPEG_PC_INCLUDE_DIRS})
    find_library(AVCODEC_LIBRARY NAMES avcodec HINTS ${FFMPEG_PC_LIBRARY_DIRS})

    find_path(AVFORMAT_INCLUDE_DIR NAMES libavformat/avformat.h HINTS ${FFMPEG_PC_INCLUDE_DIRS})
    find_library(AVFORMAT_LIBRARY NAMES avformat HINTS ${FFMPEG_PC_LIBRARY_DIRS})

    find_path(AVUTIL_INCLUDE_DIR NAMES libavutil/avutil.h HINTS ${FFMPEG_PC_INCLUDE_DIRS})
    find_library(AVUTIL_LIBRARY NAMES avutil HINTS ${FFMPEG_PC_LIBRARY_DIRS})

    find_path(SWSCALE_INCLUDE_DIR NAMES libswscale/swscale.h HINTS ${FFMPEG_PC_INCLUDE_DIRS})
    find_library(SWSCALE_LIBRARY NAMES swscale HINTS ${FFMPEG_PC_LIBRARY_DIRS})
endif()

if(NOT AVCODEC_INCLUDE_DIR OR NOT AVFORMAT_INCLUDE_DIR OR NOT AVUTIL_INCLUDE_DIR OR NOT SWSCALE_INCLUDE_DIR
        OR NOT AVCODEC_LIBRARY OR NOT AVFORMAT_LIBRARY OR NOT AVUTIL_LIBRARY OR NOT SWSCALE_LIBRARY)
    message(FATAL_ERROR
        "FFmpeg shared development build was not found.\n"
        "Download an FFmpeg shared build (with include/, lib/ and on Windows bin/), for example from\n"
        "  https://www.gyan.dev/ffmpeg/builds/  or  https://github.com/BtbN/FFmpeg-Builds/releases\n"
        "and either:\n"
        "  - pass -DFFMPEG_ROOT=<path-to-ffmpeg-root> to CMake,\n"
        "  - set the FFMPEG_ROOT environment variable, or\n"
        "  - unpack it into ${CMAKE_SOURCE_DIR}/third_party/ffmpeg/\n"
        "The root must contain include/libavcodec/avcodec.h, include/libavformat/avformat.h,\n"
        "include/libavutil/avutil.h, include/libswscale/swscale.h and the matching libraries in lib/.")
endif()

message(STATUS "FFMPEG_ROOT = ${_ffmpeg_root}")
message(STATUS "COMPILE_OUTPUT_FOLDER = ${COMPILE_OUTPUT_FOLDER}")

target_include_directories(${PROJECT_NAME}.Video PRIVATE
        ${AVCODEC_INCLUDE_DIR}
        ${AVFORMAT_INCLUDE_DIR}
        ${AVUTIL_INCLUDE_DIR}
        ${SWSCALE_INCLUDE_DIR}
)

# PRIVATE: the public VideoDecoder.hpp API is FFmpeg-free, so consumers do not need
# libav* on their link line (and the CMake SDK export must not leak absolute FFmpeg paths).
target_link_libraries(${PROJECT_NAME}.Video PRIVATE
        ${AVCODEC_LIBRARY}
        ${AVFORMAT_LIBRARY}
        ${AVUTIL_LIBRARY}
        ${SWSCALE_LIBRARY}
)

if(WIN32)
    if(NOT _ffmpeg_root OR NOT EXISTS "${_ffmpeg_root}/bin")
        message(FATAL_ERROR
            "FFmpeg runtime directory not found: ${_ffmpeg_root}/bin\n"
            "Use an FFmpeg shared build whose root contains include/, lib/ and bin/, and pass\n"
            "-DFFMPEG_ROOT=<path-to-ffmpeg-root> (or unpack it into ${CMAKE_SOURCE_DIR}/third_party/ffmpeg/).")
    endif()
    file(GLOB FFMPEG_RUNTIME_DLLS "${_ffmpeg_root}/bin/*.dll")
    if(NOT FFMPEG_RUNTIME_DLLS)
        message(FATAL_ERROR
            "No FFmpeg runtime DLLs found in ${_ffmpeg_root}/bin.\n"
            "Expected avcodec-*.dll, avformat-*.dll, avutil-*.dll, swscale-*.dll and swresample-*.dll.")
    endif()
    add_custom_target(FFmpegCopy ALL
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    ${FFMPEG_RUNTIME_DLLS}
                    "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
            COMMENT "Copying FFmpeg runtime DLLs from ${_ffmpeg_root}/bin to ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
            VERBATIM
    )
    add_dependencies(${PROJECT_NAME}.Video FFmpegCopy)
    install(FILES ${FFMPEG_RUNTIME_DLLS} DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()
