include(FetchContent)

# 1. SDL3: prefer system installation (pkg-config / CMake package), else FetchContent release-3.4.2
find_package(SDL3 QUIET)
if(NOT SDL3_FOUND)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SDL3_PKG QUIET IMPORTED_TARGET sdl3)
    endif()
    if(TARGET PkgConfig::SDL3_PKG)
        add_library(SDL3::SDL3 ALIAS PkgConfig::SDL3_PKG)
        set(SDL3_FOUND TRUE)
    endif()
endif()
if(NOT SDL3_FOUND)
    message(STATUS "SDL3 not found locally; fetching SDL3 release-3.4.2 via FetchContent")
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.2
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(SDL3)
    if(TARGET SDL3::SDL3-static AND NOT TARGET SDL3::SDL3)
        add_library(SDL3::SDL3 ALIAS SDL3::SDL3-static)
    endif()
endif()

# 2. Dear ImGui (MIT license): quick, portable immediate-mode UI over SDL3 (both SDLRenderer3 & SDLGPU3)
option(OPENVCHAT_CLIENT_IMGUI "Build Dear ImGui UI overlay over SDL3" ON)
if(OPENVCHAT_CLIENT_IMGUI)
    FetchContent_Declare(
        imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.92.9b
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(imgui)
    add_library(openvchat_imgui STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp
    )
    target_include_directories(openvchat_imgui PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
    )
    target_link_libraries(openvchat_imgui PUBLIC SDL3::SDL3)
endif()

# 3. Optional OpenSSL for IRC over TLS (port 6697; browsers use wss:// via WebSocket)
option(OPENVCHAT_REQUIRE_TLS "Require OpenSSL support in the native IRC client" OFF)
if(NOT EMSCRIPTEN)
    if(OPENVCHAT_REQUIRE_TLS)
        find_package(OpenSSL 1.1.1 REQUIRED)
    else()
        find_package(OpenSSL 1.1.1 QUIET)
    endif()
endif()

add_library(openvchat_client_core STATIC
    src/accessibility.cpp
    src/config.cpp
    src/originals_setup.cpp
    src/audio.cpp
    src/irc_session.cpp
    src/scene.cpp
    src/renderer_classic.cpp
    src/renderer_modern.cpp
    src/agent_bridge.cpp
    src/ui_imgui.cpp
    src/ui_classic.cpp
    src/classic_art.cpp
    src/client_app.cpp
)

target_include_directories(openvchat_client_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(openvchat_client_core PUBLIC
    OpenVChat::vchat
    SDL3::SDL3
    ZLIB::ZLIB
)

if(OPENVCHAT_CLIENT_IMGUI)
    target_link_libraries(openvchat_client_core PUBLIC openvchat_imgui)
    target_compile_definitions(openvchat_client_core PUBLIC OPENVCHAT_HAS_IMGUI=1)
endif()

if(OpenSSL_FOUND)
    target_link_libraries(openvchat_client_core PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    target_compile_definitions(openvchat_client_core PUBLIC OPENVCHAT_HAS_OPENSSL=1)
    message(STATUS "OpenVChat client: IRC over TLS enabled (OpenSSL)")
else()
    message(STATUS "OpenVChat client: OpenSSL not found; plain IRC enabled, TLS disabled")
endif()

if(WIN32)
    target_link_libraries(openvchat_client_core PRIVATE ws2_32 ole32 advapi32 shell32 crypt32 gdi32)
    target_compile_definitions(openvchat_client_core PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

if(MSVC)
    target_compile_options(openvchat_client_core PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(openvchat_client_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(openvchat-client src/main.cpp)
target_link_libraries(openvchat-client PRIVATE openvchat_client_core)

if(EMSCRIPTEN)
    set_target_properties(openvchat-client PROPERTIES
        SUFFIX ".html"
        OUTPUT_NAME "index"
    )
    target_link_options(openvchat-client PRIVATE
        "-sALLOW_MEMORY_GROWTH=1"
        "-sINITIAL_MEMORY=67108864"
        "-sUSE_ZLIB=1"
        "-sEXPORTED_RUNTIME_METHODS=['FS','UTF8ToString']"
        "-lwebsocket.js"
        "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/web/index.html"
    )
endif()

if(OPENVCHAT_BUILD_TESTS AND BUILD_TESTING AND NOT EMSCRIPTEN)
    add_executable(test_client_e2e tests/test_client_e2e.cpp)
    target_link_libraries(test_client_e2e PRIVATE openvchat_client_core)
    if(MSVC)
        target_compile_options(test_client_e2e PRIVATE /W4 /permissive- /utf-8)
        target_compile_definitions(test_client_e2e PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
    else()
        target_compile_options(test_client_e2e PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME client_e2e COMMAND test_client_e2e)
    if(OpenSSL_FOUND)
        find_package(Python3 COMPONENTS Interpreter QUIET)
        find_program(OPENVCHAT_OPENSSL_CLI openssl)
        if(Python3_Interpreter_FOUND AND OPENVCHAT_OPENSSL_CLI)
            add_executable(test_irc_tls tests/test_irc_tls.cpp)
            target_link_libraries(test_irc_tls PRIVATE openvchat_client_core)
            add_test(NAME irc_tls COMMAND Python3::Interpreter
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_irc_tls.py"
                $<TARGET_FILE:test_irc_tls> "${OPENVCHAT_OPENSSL_CLI}")
            set_tests_properties(irc_tls PROPERTIES TIMEOUT 60)
        endif()
    endif()
    if(OPENVCHAT_CLIENT_IMGUI)
        add_executable(test_classic_ui tests/test_classic_ui.cpp)
        target_link_libraries(test_classic_ui PRIVATE openvchat_client_core)
        add_test(NAME classic_ui COMMAND test_classic_ui)
        set_tests_properties(classic_ui PROPERTIES TIMEOUT 45)
        add_test(NAME classic_ui_scaled COMMAND test_classic_ui)
        set_tests_properties(classic_ui_scaled PROPERTIES TIMEOUT 45
            ENVIRONMENT "OPENVCHAT_TEST_SCALE=1.5")
    endif()
endif()
