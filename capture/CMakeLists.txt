add_library(capture STATIC 
    ${CMAKE_CURRENT_SOURCE_DIR}/common/capture_context.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/common/capture_drain.cpp
)
target_link_libraries(capture PUBLIC utils)

if(APPLE)
    target_sources(capture PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/macos/capture_adapter.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/macos/AudioCaptureManager.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/macos/core_audio_capture_backend.mm
    )
    target_link_libraries(capture PRIVATE
        "-framework CoreAudio"
        "-framework Foundation"
        "-framework CoreFoundation"
    )
endif()

target_compile_features(capture PUBLIC cxx_std_26)

target_include_directories(capture 
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/common
)

if(APPLE)
    target_include_directories(capture PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/macos)
endif()
