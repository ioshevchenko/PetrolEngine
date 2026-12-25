add_library(${PROJECT_NAME}.Physics SHARED
        main.cpp
        PhysicsWorld.cpp
        PhysicsWorld.hpp
        PhysicsOptions.hpp
        CharacterController.cpp
        CharacterController.hpp)

# Core is PUBLIC so consumers (world/scripting) get the `src/` include path (core/Math/...) that
# PhysicsWorld.hpp needs; Jolt is PRIVATE so the JPH headers stay internal to this module (the
# public PhysicsWorld API is deliberately Jolt-free).
target_link_libraries(${PROJECT_NAME}.Physics
        PUBLIC ${PROJECT_NAME}.Core
        PRIVATE $<BUILD_INTERFACE:Jolt::Jolt>
)

if(WIN32)
    install(FILES "$<TARGET_FILE:Jolt::Jolt>" DESTINATION "${PETROL_INSTALL_RUNTIME_BINDIR}")
else()
    install(FILES "$<TARGET_FILE:Jolt::Jolt>" DESTINATION "${CMAKE_INSTALL_LIBDIR}")
endif()
