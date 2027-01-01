# Catch2 tests
include(FetchContent)

FetchContent_Declare(
  Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG        6ee0826dcae55ed1e06b2c5701981221e979e1e6 # v3.15.0
  FIND_PACKAGE_ARGS
)
set(_scribe_cxx_clang_tidy "${CMAKE_CXX_CLANG_TIDY}")
set(CMAKE_CXX_CLANG_TIDY "")
FetchContent_MakeAvailable(Catch2)
set(CMAKE_CXX_CLANG_TIDY "${_scribe_cxx_clang_tidy}")
list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)

add_executable(logging_test utils/logging_test.cpp)
target_link_libraries(logging_test Catch2::Catch2WithMain utils)
catch_discover_tests(logging_test ADD_TAGS_AS_LABELS)

if(APPLE)
    add_executable(macos_logging_test utils/macos/macos_logging_test.cpp)
    target_include_directories(macos_logging_test PRIVATE
        ${PROJECT_SOURCE_DIR}/utils/macos
    )
    target_link_libraries(macos_logging_test Catch2::Catch2WithMain utils)
    catch_discover_tests(macos_logging_test ADD_TAGS_AS_LABELS)
endif()

add_executable(time_format_test utils/time_format_test.cpp)
target_link_libraries(time_format_test Catch2::Catch2WithMain utils)
catch_discover_tests(time_format_test ADD_TAGS_AS_LABELS)

add_executable(spsc_ring_buffer_test utils/spsc_ring_buffer_test.cpp)
target_include_directories(spsc_ring_buffer_test PRIVATE
    ${PROJECT_SOURCE_DIR}/utils/include
)
target_link_libraries(spsc_ring_buffer_test Catch2::Catch2WithMain)
catch_discover_tests(spsc_ring_buffer_test ADD_TAGS_AS_LABELS)

add_executable(audio_engine_test audio/audio_engine_test.cpp)
target_include_directories(audio_engine_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(audio_engine_test Catch2::Catch2WithMain audio)
catch_discover_tests(audio_engine_test ADD_TAGS_AS_LABELS)

add_executable(wav_writer_test audio/wav_writer_test.cpp)
target_include_directories(wav_writer_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(wav_writer_test Catch2::Catch2WithMain audio)
catch_discover_tests(wav_writer_test ADD_TAGS_AS_LABELS)

add_executable(capture_context_test
    capture/common/capture_context_test.cpp
    capture/common/capture_drain_test.cpp
)
target_include_directories(capture_context_test PRIVATE
    ${PROJECT_SOURCE_DIR}/capture/common
)
target_link_libraries(capture_context_test Catch2::Catch2WithMain capture)
catch_discover_tests(capture_context_test ADD_TAGS_AS_LABELS)

if(APPLE)
    add_executable(capture_adapter_test capture/macos/capture_adapter_test.mm)
    target_include_directories(capture_adapter_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/capture/common
        ${PROJECT_SOURCE_DIR}/capture/common
        ${PROJECT_SOURCE_DIR}/capture/macos
    )
    target_link_libraries(capture_adapter_test Catch2::Catch2WithMain capture)
    catch_discover_tests(capture_adapter_test ADD_TAGS_AS_LABELS)

    add_executable(audio_capture_manager_test capture/macos/audio_capture_manager_test.mm)
    target_include_directories(audio_capture_manager_test PRIVATE
        ${PROJECT_SOURCE_DIR}/capture/common
        ${PROJECT_SOURCE_DIR}/capture/macos
    )
    target_link_libraries(audio_capture_manager_test Catch2::Catch2WithMain capture)
    catch_discover_tests(audio_capture_manager_test ADD_TAGS_AS_LABELS)
endif()

add_executable(playback_test playback/playback_test.cpp)
target_link_libraries(playback_test Catch2::Catch2WithMain playback)
catch_discover_tests(playback_test ADD_TAGS_AS_LABELS)

if(SCRIBE_BUILD_APP)
    # App (QML UI) tests
    # support/ holds the fake capture backend and WAV helpers shared by these tests.
    add_executable(audio_manager_test app/audio_manager_test.cpp)
    target_include_directories(audio_manager_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(audio_manager_test Catch2::Catch2WithMain scribe_lib)
    catch_discover_tests(audio_manager_test ADD_TAGS_AS_LABELS)

    add_executable(recording_controller_test app/recording_controller_test.cpp)
    target_include_directories(recording_controller_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
    target_link_libraries(recording_controller_test Catch2::Catch2WithMain scribe_lib)
    catch_discover_tests(recording_controller_test ADD_TAGS_AS_LABELS)

    # Loads the full ScribeUI module offscreen to catch QML errors at test time.
    add_executable(qml_load_test app/qml_load_test.cpp)
    target_link_libraries(qml_load_test
        Catch2::Catch2WithMain
        scribe_libplugin
        Qt6::Gui
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::Svg
        Qt6::Multimedia
    )
    if(APPLE)
        catch_discover_tests(qml_load_test
            PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_MEDIA_BACKEND=darwin"
            ADD_TAGS_AS_LABELS
        )
    else()
        catch_discover_tests(qml_load_test
            PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ADD_TAGS_AS_LABELS
        )
    endif()
endif()
