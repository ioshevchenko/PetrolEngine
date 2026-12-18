cmake_minimum_required(VERSION 3.13)

add_library(${PROJECT_NAME}.Physics SHARED
        main.cpp
        PhysicsWorld.cpp
        PhysicsWorld.hpp
        PhysicsOptions.hpp
        CharacterMover.cpp
        CharacterMover.hpp)

# Core is PUBLIC so consumers (world/scripting) get the `src/` include path (core/Math/...) that
# PhysicsWorld.hpp needs; Jolt is PRIVATE so the JPH headers stay internal to this module (the
# public PhysicsWorld API is deliberately Jolt-free).
target_link_libraries(${PROJECT_NAME}.Physics PUBLIC ${PROJECT_NAME}.Core PRIVATE Jolt::Jolt)

install(TARGETS ${PROJECT_NAME}.Physics
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}   # Windows DLL
        LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR}   # Linux / macOS
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
