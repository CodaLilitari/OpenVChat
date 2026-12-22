cmake_minimum_required(VERSION 3.20)
project(OpenVChat VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(OPENVCHAT_BUILD_LIBVCHAT "Build portable 64-bit libvchat format & protocol library" ON)
option(OPENVCHAT_BUILD_CLIENT "Build standalone 64-bit SDL3 client" OFF)
option(OPENVCHAT_BUILD_TESTS "Build C++ tests" ON)

include(CTest)
include(FetchContent)

if(EMSCRIPTEN)
    # Without this, a file that cannot be read stops the whole page: Emscripten leaves exceptions out.
    add_compile_options(-fwasm-exceptions)
    add_link_options(-fwasm-exceptions)
    add_library(ZLIB::ZLIB INTERFACE IMPORTED)
    set_target_properties(ZLIB::ZLIB PROPERTIES
        INTERFACE_COMPILE_OPTIONS "-sUSE_ZLIB=1"
        INTERFACE_LINK_OPTIONS "-sUSE_ZLIB=1"
    )
else()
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
endif()

if(OPENVCHAT_BUILD_LIBVCHAT)
    add_subdirectory(libvchat)
endif()

if(OPENVCHAT_BUILD_CLIENT)
    add_subdirectory(client)
endif()
