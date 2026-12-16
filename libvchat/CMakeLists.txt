include(FetchContent)

find_package(ZLIB QUIET)
if(NOT ZLIB_FOUND)
    message(STATUS "ZLIB not found via find_package; fetching zlib v1.3.1 via FetchContent")
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        zlib
        GIT_REPOSITORY https://github.com/madler/zlib.git
        GIT_TAG v1.3.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(zlib)
    if(TARGET zlibstatic AND NOT TARGET ZLIB::ZLIB)
        add_library(ZLIB::ZLIB ALIAS zlibstatic)
        target_include_directories(zlibstatic PUBLIC
            "${zlib_SOURCE_DIR}"
            "${zlib_BINARY_DIR}"
        )
    endif()
endif()

add_library(vchat STATIC
    src/binary.cpp
    src/wdb.cpp
    src/png8.cpp
    src/gif.cpp
    src/vwp.cpp
    src/avatar.cpp
    src/palette.cpp
    src/hotlinks.cpp
    src/chatproto.cpp
    src/worldfolder.cpp
)

add_library(OpenVChat::vchat ALIAS vchat)

target_include_directories(vchat
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(vchat PRIVATE ZLIB::ZLIB)

if(MSVC)
    target_compile_options(vchat PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(vchat PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(vchat PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(OPENVCHAT_BUILD_TESTS AND BUILD_TESTING)
    add_subdirectory(tests)
endif()
