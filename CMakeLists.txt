cmake_minimum_required(VERSION 3.24)
project(Scribe 
    VERSION 0.0.24
    DESCRIPTION "Audio loopback and replay application for transcription"
    HOMEPAGE_URL "https://github.com/GrahamStrickland/scribe"
    LANGUAGES CXX OBJCXX
)

set(CMAKE_EXPORT_COMPILE_COMMANDS on)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(CMAKE_CXX_FLAGS "-std=c++26 -Wall -Wextra -Werror -Wdocumentation -Wdocumentation-unknown-command")
endif()

option(ENABLE_CLANG_TIDY "Run clang-tidy during compilation" OFF)

if(ENABLE_CLANG_TIDY)
    find_program(CLANG_TIDY_EXE NAMES clang-tidy)
    if(CLANG_TIDY_EXE)
        set(CMAKE_CXX_CLANG_TIDY "${CLANG_TIDY_EXE}")
        set(CMAKE_OBJCXX_CLANG_TIDY "${CLANG_TIDY_EXE}")
        set(CMAKE_OBJC_CLANG_TIDY "${CLANG_TIDY_EXE}")
    else()
        message(WARNING "clang-tidy not found")
    endif()
endif()

option(SCRIBE_ENABLE_ASAN "Build with AddressSanitizer instrumentation" OFF)

if(SCRIBE_ENABLE_ASAN)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        message(FATAL_ERROR
            "SCRIBE_ENABLE_ASAN requires Clang or GCC, but the compiler is "
            "${CMAKE_CXX_COMPILER_ID}.")
    endif()
    message(STATUS "AddressSanitizer instrumentation enabled")
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address)
endif()

option(SCRIBE_ENABLE_TSAN "Build with ThreadSanitizer instrumentation" OFF)

if(SCRIBE_ENABLE_TSAN)
    if(SCRIBE_ENABLE_ASAN)
        message(FATAL_ERROR
            "SCRIBE_ENABLE_TSAN and SCRIBE_ENABLE_ASAN cannot be used together.")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        message(FATAL_ERROR
            "SCRIBE_ENABLE_TSAN requires Clang or GCC, but the compiler is "
            "${CMAKE_CXX_COMPILER_ID}.")
    endif()
    message(STATUS "ThreadSanitizer instrumentation enabled")
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=thread)
endif()

include(CTest)

# Qt is found here so its imported targets are visible to both app/ and tests/.
find_package(Qt6 6.12 REQUIRED COMPONENTS
    Core
    Gui
    Qml
    Quick
    QuickControls2
    Svg
    Multimedia
)
qt_standard_project_setup(REQUIRES 6.12)

# Libraries
add_subdirectory(utils)
add_subdirectory(audio)
add_subdirectory(capture)
add_subdirectory(playback)

# Executable
add_subdirectory(app)

# Tests
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
