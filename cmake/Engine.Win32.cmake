include_guard()

set(CURL_USE_SCHANNEL ON)

if(CMAKE_GENERATOR MATCHES "Ninja")
    get_filename_component(RC_DIR "${CMAKE_RC_COMPILER}" DIRECTORY)
    get_filename_component(RC_DIRPARENT "${RC_DIR}" DIRECTORY)
    get_filename_component(WINSDK_VERSION "${RC_DIRPARENT}" NAME)
    get_filename_component(WINSDK_BIN_DIR "${RC_DIRPARENT}" DIRECTORY)
    get_filename_component(WINSDK_BASE "${WINSDK_BIN_DIR}" DIRECTORY)
    set(WINSDK_INCLUDE_DIR "${WINSDK_BASE}/Include/${WINSDK_VERSION}")
    set(CMAKE_RC_FLAGS "${CMAKE_RC_FLAGS} /I\"${WINSDK_INCLUDE_DIR}/um\" /I\"${WINSDK_INCLUDE_DIR}/shared\" /I\"${WINSDK_INCLUDE_DIR}/winrt\"")
endif()
