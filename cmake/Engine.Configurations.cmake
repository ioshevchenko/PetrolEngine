include_guard()

set(CMAKE_CONFIGURATION_TYPES
        Debug
        Release
        RelWithDebInfo
)

set(DEFAULT_BUILD_TYPE Release)

message(DEBUG "CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")
if (NOT CMAKE_BUILD_TYPE)
    message(WARNING "CMAKE_BUILD_TYPE isn't defined, setting it to ${DEFAULT_BUILD_TYPE}.")
    set(CMAKE_BUILD_TYPE ${DEFAULT_BUILD_TYPE})
endif()

set(CMAKE_BUILD_TYPE "${CMAKE_BUILD_TYPE}" CACHE STRING "The type of the build." FORCE)

set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS ${CMAKE_CONFIGURATION_TYPES})