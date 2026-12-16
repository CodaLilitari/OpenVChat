cmake_minimum_required(VERSION 3.20)
project(OpenVChat VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(OPENVCHAT_BUILD_LIBVCHAT "Build portable 64-bit libvchat format & protocol library" ON)
option(OPENVCHAT_BUILD_CLIENT "Build standalone 64-bit SDL3 client" OFF)
option(OPENVCHAT_BUILD_TESTS "Build C++ tests" ON)

include(CTest)

if(OPENVCHAT_BUILD_LIBVCHAT)
    add_subdirectory(libvchat)
endif()
