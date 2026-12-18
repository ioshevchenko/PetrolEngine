cmake_minimum_required(VERSION 3.13)

add_library(${PROJECT_NAME}.Network SHARED
        IRequestHandler.hpp
        CurlRequestHandler.cpp
        CurlRequestHandler.hpp
        HttpResponse.hpp
        NetworkState.hpp
        NetworkState.cpp
        CompositeP2PTransport.cpp
        CompositeP2PTransport.hpp
        IP2PTransport.hpp
        IPv4Endpoint.cpp
        IPv4Endpoint.hpp
        LanDiscovery.cpp
        LanDiscovery.hpp
        UdpP2PTransport.cpp
        UdpP2PTransport.hpp
        UdpSocketPlatform.hpp
)

install(TARGETS ${PROJECT_NAME}.Network
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}   # Windows DLL
        LIBRARY DESTINATION ${CMAKE_INSTALL_BINDIR}   # Linux / macOS
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

target_link_libraries(${PROJECT_NAME}.Network PRIVATE
        ${PROJECT_NAME}.Core
        libcurl
)

target_include_directories(${PROJECT_NAME}.Network PUBLIC
        $<BUILD_INTERFACE:${CMAKE_SOURCE_DIR}/third_party/curl/include>
        $<INSTALL_INTERFACE:${PETROL_SDK_INCLUDE_INSTALL_DIR}>
)
