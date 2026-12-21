add_library(${PROJECT_NAME}.Input SHARED
        Controller.hpp
        InputLayout.hpp
        InputLayout.cpp
        VirtualController.hpp
        VirtualController.cpp
        InputSystem.hpp
        InputSystem.cpp
        KeyboardController.cpp
        KeyboardController.hpp
        MouseController.cpp
        MouseController.hpp
        GamepadController.cpp
        GamepadController.hpp
)

target_link_libraries(${PROJECT_NAME}.Input PUBLIC
        ${PROJECT_NAME}.Core
        PetrolEngine::SDL3
)

target_include_directories(${PROJECT_NAME}.Input PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:${PETROL_SDK_INCLUDE_INSTALL_DIR}>
)
