#
# Add sources
#

set(SERVER_MAIN_SOURCES
    Main.c
)

target_sources(ngserver
    PRIVATE
        ${SERVER_MAIN_SOURCES}
)

target_compile_features(ngserver
    PRIVATE
        c_std_11
)

add_library(ServerCommon INTERFACE)

target_include_directories(ServerCommon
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
        ServerCommon
        Util
        vxl
)
