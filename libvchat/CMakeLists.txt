if(NOT TARGET ZLIB::ZLIB)
    find_package(ZLIB REQUIRED)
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
    src/letters.cpp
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

if(OPENVCHAT_BUILD_TESTS AND BUILD_TESTING AND NOT EMSCRIPTEN)
    add_subdirectory(tests)
endif()
