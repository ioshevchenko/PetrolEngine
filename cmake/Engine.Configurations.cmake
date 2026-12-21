include_guard()

set(_petrol_config_types
        Debug
        Release
        RelWithDebInfo
)

if(CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_CONFIGURATION_TYPES "${_petrol_config_types}" CACHE STRING
            "Available build configurations" FORCE)
else()
    set(DEFAULT_BUILD_TYPE Release)
    message(DEBUG "CMAKE_BUILD_TYPE: ${CMAKE_BUILD_TYPE}")
    if(NOT CMAKE_BUILD_TYPE)
        message(STATUS "CMAKE_BUILD_TYPE isn't defined, setting it to ${DEFAULT_BUILD_TYPE}.")
        set(CMAKE_BUILD_TYPE "${DEFAULT_BUILD_TYPE}" CACHE STRING "The type of the build." FORCE)
    endif()
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS ${_petrol_config_types})
endif()
