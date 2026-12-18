add_subdirectory(./slang)

# Static
set(BUILD_SHARED_LIBS OFF)

set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(zlib)

add_subdirectory(pugixml EXCLUDE_FROM_ALL)
add_subdirectory(curl EXCLUDE_FROM_ALL)
add_subdirectory(./DiligentCore EXCLUDE_FROM_ALL)

# Shared
set(BUILD_SHARED_LIBS ON)
add_subdirectory(SDL3 EXCLUDE_FROM_ALL)
add_subdirectory(Jolt/Build EXCLUDE_FROM_ALL)
