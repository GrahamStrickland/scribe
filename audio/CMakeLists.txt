add_library(audio STATIC 
    ${CMAKE_CURRENT_SOURCE_DIR}/audio_engine.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/wav_writer.cpp
)

target_compile_features(audio PUBLIC cxx_std_26)

target_link_libraries(audio PUBLIC utils)

target_include_directories(audio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
