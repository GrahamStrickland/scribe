cmake_minimum_required(VERSION 3.25)
project(Scribe 
    VERSION 0.0.27
    DESCRIPTION "Audio loopback and replay application for transcription"
    HOMEPAGE_URL "https://github.com/GrahamStrickland/scribe"
    LANGUAGES CXX
)

if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-Wall -Wextra -Werror
        -Wdocumentation -Wdocumentation-unknown-command)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(-Wall -Wextra -Werror)
endif()

option(SCRIBE_BUILD_APP "Configures with Qt for the full application build" ON)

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

if(SCRIBE_BUILD_APP)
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
endif()

# Libraries
add_subdirectory(utils)
add_subdirectory(audio)
add_subdirectory(capture)
add_subdirectory(playback)

if(SCRIBE_BUILD_APP)
# Executable
    add_subdirectory(app)
endif()

# Tests
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
