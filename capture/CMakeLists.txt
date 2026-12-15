add_library(capture STATIC 
    ${CMAKE_CURRENT_SOURCE_DIR}/audiocapturemanager.mm
    ${CMAKE_CURRENT_SOURCE_DIR}/capturecontext.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/coreaudiocapturebackend.mm
)

target_compile_features(capture PUBLIC cxx_std_23)

target_include_directories(capture PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(capture PUBLIC
    "-framework CoreAudio"
    "-framework Foundation"
    "-framework CoreFoundation"
    utils
    audio
)
