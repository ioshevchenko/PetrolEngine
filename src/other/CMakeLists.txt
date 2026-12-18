cmake_minimum_required(VERSION 3.13)

add_library(${PROJECT_NAME}.Other STATIC
        Other.cpp
        Utility.hpp
        BinaryReader.hpp
)
set_target_properties(${PROJECT_NAME}.Other PROPERTIES LINKER_LANGUAGE CXX)

install(TARGETS ${PROJECT_NAME}.Other
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}   # Windows DLL
        LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR}   # Linux / macOS
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
