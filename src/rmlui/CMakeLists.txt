include(FetchContent)
include_guard()

if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# Keep RmlUi and FreeType static; the engine links them into PetrolEngine.RmlUi.
set(_petrol_rmlui_saved_shared "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF)

# Prefer an existing FreeType package/target, otherwise fetch a known-good release.
if(NOT TARGET Freetype::Freetype)
    find_package(Freetype QUIET)
endif()
if(NOT TARGET Freetype::Freetype)
    set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
    set(FT_REQUIRE_ZLIB OFF CACHE BOOL "" FORCE)
    set(FT_REQUIRE_BZIP2 OFF CACHE BOOL "" FORCE)
    set(FT_REQUIRE_PNG OFF CACHE BOOL "" FORCE)
    set(FT_REQUIRE_HARFBUZZ OFF CACHE BOOL "" FORCE)
    set(FT_REQUIRE_BROTLI OFF CACHE BOOL "" FORCE)
    set(FT_ENABLE_ERROR_STRINGS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(freetype
        URL https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/VER-2-13-3
        URL_HASH SHA256=BC5C898E4756D373E0D991BAB053036C5EB2AA7C0D5C67E8662DDC6DA40C4103)
    FetchContent_MakeAvailable(freetype)
    if(NOT TARGET Freetype::Freetype)
        add_library(Freetype::Freetype INTERFACE IMPORTED)
        set_target_properties(Freetype::Freetype PROPERTIES
            INTERFACE_LINK_LIBRARIES freetype)
    endif()
endif()

set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)
set(RMLUI_LUA_BINDINGS OFF CACHE BOOL "" FORCE)
set(RMLUI_LOTTIE_PLUGIN OFF CACHE BOOL "" FORCE)
set(RMLUI_SVG_PLUGIN OFF CACHE BOOL "" FORCE)
set(RMLUI_FONT_ENGINE "freetype" CACHE STRING "" FORCE)
set(RMLUI_PRECOMPILED_HEADERS OFF CACHE BOOL "" FORCE)
set(RMLUI_COMPILER_OPTIONS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(RmlUi
    URL https://codeload.github.com/mikke89/RmlUi/tar.gz/refs/tags/6.3
    URL_HASH SHA256=D977298BB6147610E5984D5DB85DDF284020D655A8713913F6982074F1DBDEDE)
FetchContent_MakeAvailable(RmlUi)
set(BUILD_SHARED_LIBS "${_petrol_rmlui_saved_shared}")

add_library(PetrolEngine.RmlUi STATIC
    RmlFileInterface.cpp
    RmlFileInterface.hpp
    RmlSystemInterface.cpp
    RmlSystemInterface.hpp
    RmlRenderInterface.cpp
    RmlRenderInterface.hpp
    RmlUiHost.cpp
    RmlUiHost.hpp
)

target_include_directories(PetrolEngine.RmlUi PUBLIC
    "${PROJECT_SOURCE_DIR}/src"
)
target_compile_features(PetrolEngine.RmlUi PUBLIC cxx_std_20)
target_link_libraries(PetrolEngine.RmlUi
    PUBLIC
        PetrolEngine.Core
        RmlUi::RmlUi
        SDL3::SDL3
    PRIVATE
        PetrolEngine.Render
        slang
)
