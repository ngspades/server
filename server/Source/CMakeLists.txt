#
# Add sources
#

set(SPADESX_SOURCES
    Main.c
)
# netlib's join code (p2p.c, with its log hook host.c): --join-code is read
# by its rule. Not on the Switch, whose game already links them (it links
# this server in as a library)
if(NOT SERVER_SWITCH_HOST)
    list(APPEND SPADESX_SOURCES ${NGNET_COMMON_SOURCES})
endif()

target_sources(SpadesX
    PRIVATE
        ${SPADESX_SOURCES}
)

target_compile_features(SpadesX
    PRIVATE
        c_std_11
)

add_library(SpadesXCommon INTERFACE)

target_include_directories(SpadesXCommon
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/Extern
        ${PROJECT_SOURCE_DIR}/Extern/tomlc99
        ${PROJECT_SOURCE_DIR}/../common/enet/include
        ${PROJECT_SOURCE_DIR}/../common/enet-compat
        ${PROJECT_SOURCE_DIR}/../common
)

add_subdirectory(Util)
add_subdirectory(Server)

target_link_libraries(Server
    PRIVATE
        SpadesXCommon
        Util
        vxl
)
