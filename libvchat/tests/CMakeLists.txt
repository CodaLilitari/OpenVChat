add_executable(test_libvchat test_libvchat.cpp)
target_link_libraries(test_libvchat PRIVATE OpenVChat::vchat)
target_compile_definitions(test_libvchat PRIVATE LETTERS_FILE="${CMAKE_CURRENT_SOURCE_DIR}/letters.txt")
if(MSVC)
    target_compile_options(test_libvchat PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(test_libvchat PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(test_libvchat PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(vchat_tool vchat_tool.cpp)
target_link_libraries(vchat_tool PRIVATE OpenVChat::vchat)
if(MSVC)
    target_compile_options(vchat_tool PRIVATE /W4 /permissive- /utf-8)
    target_compile_definitions(vchat_tool PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
else()
    target_compile_options(vchat_tool PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME libvchat_unit COMMAND test_libvchat)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_FOUND)
    add_test(
        NAME libvchat_cross_check
        COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/cross_check.py" $<TARGET_FILE:vchat_tool>
    )
endif()
