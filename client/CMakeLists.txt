include(FetchContent)

# 1. SDL3: prefer system installation (pkg-config / CMake package), else FetchContent release-3.4.2.
# Emscripten brings an SDL3 too, but an old one that types every letter twice.
if(NOT EMSCRIPTEN)
    find_package(SDL3 QUIET)
endif()
if(NOT SDL3_FOUND AND NOT EMSCRIPTEN)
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
    target_compile_definitions(openvchat_imgui PUBLIC IMGUI_USE_WCHAR32)     # emoji are beyond U+FFFF
endif()

# 3. Optional OpenSSL for IRC over TLS (port 6697; browsers use wss:// via WebSocket)
if(NOT EMSCRIPTEN)
    find_package(OpenSSL 1.1.1 QUIET)
endif()

# Emoji come with the program, so that everyone sees the same ones: assets/emoji.bin as eight-byte numbers.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS assets/emoji.bin)
file(SIZE ${CMAKE_CURRENT_SOURCE_DIR}/assets/emoji.bin EMOJI_SIZE)
file(READ assets/emoji.bin EMOJI HEX)
string(REGEX REPLACE "(..)(..)(..)(..)(..)(..)(..)(..)" "0x\\8\\7\\6\\5\\4\\3\\2\\1,\n" EMOJI "${EMOJI}00000000000000")
string(REGEX REPLACE "\n0*$" "\n" EMOJI "${EMOJI}")
file(CONFIGURE OUTPUT emoji_file.cpp CONTENT "// Made from client/assets/emoji.bin by client/CMakeLists.txt.
#include <cstddef>
extern const unsigned long long kEmojiFile[];
extern const size_t kEmojiFileSize;
const unsigned long long kEmojiFile[] = {
@EMOJI@};
const size_t kEmojiFileSize = @EMOJI_SIZE@;
" @ONLY)

add_library(openvchat_client_core STATIC
    ${CMAKE_CURRENT_BINARY_DIR}/emoji_file.cpp
    src/emoji.cpp
    src/fonts.cpp
    src/ui_emoji.cpp
    src/web_text.cpp
    src/accessibility.cpp
    src/config.cpp
    src/originals_setup.cpp
    src/audio.cpp
    src/irc_session.cpp
    src/net_util.cpp
    src/text.cpp
    src/tls_stream.cpp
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

option(OPENVCHAT_CLIENT_REQUIRE_TLS "Stop if there is no OpenSSL, instead of building without TLS" OFF)
if(OPENVCHAT_CLIENT_REQUIRE_TLS AND NOT OpenSSL_FOUND)
    message(FATAL_ERROR "OpenSSL was not found, and OPENVCHAT_CLIENT_REQUIRE_TLS is on")
endif()
if(OpenSSL_FOUND)
    target_link_libraries(openvchat_client_core PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    target_compile_definitions(openvchat_client_core PUBLIC OPENVCHAT_HAS_OPENSSL=1)
    message(STATUS "OpenVChat client: IRC over TLS enabled (OpenSSL)")
else()
    message(STATUS "OpenVChat client: OpenSSL not found; plain IRC enabled, TLS disabled")
endif()

if(WIN32)
    target_link_libraries(openvchat_client_core PRIVATE ws2_32 crypt32 ole32 advapi32 shell32 gdi32)
    target_compile_definitions(openvchat_client_core PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

if(MSVC)
    target_compile_options(openvchat_client_core PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(openvchat_client_core PRIVATE -Wall -Wextra -Wpedantic)
    if(EMSCRIPTEN)
        target_compile_options(openvchat_client_core PRIVATE -Wno-dollar-in-identifier-extension)     # EM_ASM's $0
    endif()
endif()

add_executable(openvchat-client src/main.cpp)
target_link_libraries(openvchat-client PRIVATE openvchat_client_core)
target_compile_definitions(openvchat-client PRIVATE OPENVCHAT_VERSION="${PROJECT_VERSION}")
if(MSVC)
    # Makes every path and argument UTF-8, so that folders in any language work.
    target_sources(openvchat-client PRIVATE openvchat-client.manifest)
endif()

if(EMSCRIPTEN)
    set_target_properties(openvchat-client PROPERTIES
        SUFFIX ".html"
        OUTPUT_NAME "index"
    )
    target_link_options(openvchat-client PRIVATE
        "-sALLOW_MEMORY_GROWTH=1"
        "-sSTACK_SIZE=1048576"
        "-sINITIAL_MEMORY=67108864"
        "-sUSE_ZLIB=1"
        "-sEXPORTED_RUNTIME_METHODS=['FS','UTF8ToString','ccall']"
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

    if(OPENVCHAT_CLIENT_IMGUI)
        set(pictures ${CMAKE_CURRENT_BINARY_DIR}/pictures)
        file(MAKE_DIRECTORY ${pictures}/classic ${pictures}/classic-150)
        foreach(name test_client_ui test_classic_ui)
            add_executable(${name} tests/${name}.cpp)
            target_link_libraries(${name} PRIVATE openvchat_client_core)
            if(MSVC)
                target_compile_options(${name} PRIVATE /W4 /permissive- /utf-8)
                target_compile_definitions(${name} PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
            else()
                target_compile_options(${name} PRIVATE -Wall -Wextra -Wpedantic)
            endif()
        endforeach()
        add_test(NAME client_ui COMMAND test_client_ui ${pictures})
        add_test(NAME classic_ui COMMAND test_classic_ui)
        add_test(NAME classic_ui_scaled COMMAND test_classic_ui)
        set_tests_properties(classic_ui PROPERTIES TIMEOUT 300 ENVIRONMENT "OPENVCHAT_TEST_DIALOG_DIR=${pictures}/classic")
        set_tests_properties(classic_ui_scaled PROPERTIES TIMEOUT 300
            ENVIRONMENT "OPENVCHAT_TEST_SCALE=1.5;OPENVCHAT_TEST_DIALOG_DIR=${pictures}/classic-150")
    endif()
endif()
