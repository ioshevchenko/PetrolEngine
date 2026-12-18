cmake_minimum_required(VERSION 3.13)

# Language-neutral scripting lifetime/callback abstractions shared by scripting backends.
add_library(${PROJECT_NAME}.Scripting STATIC
        ScriptRefRegistry.cpp
        ScriptRefRegistry.hpp
        ScriptCallback.cpp
        ScriptCallback.hpp
        ScriptProbe.hpp
)
# Neutral scripting headers use the historical "scripting/..." include spelling.
target_include_directories(${PROJECT_NAME}.Scripting PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${PETROL_SDK_INCLUDE_INSTALL_DIR}>
)

install(TARGETS ${PROJECT_NAME}.Scripting
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}   # Windows DLL
        LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR}   # Linux / macOS
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
