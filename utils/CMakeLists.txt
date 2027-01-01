if(APPLE)
    add_library(utils STATIC 
        ${CMAKE_CURRENT_SOURCE_DIR}/logging.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/macos/macos_logging.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/include/time_format.h
    )
else() 
    add_library(utils STATIC 
        ${CMAKE_CURRENT_SOURCE_DIR}/logging.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/include/time_format.h
    )
endif()

target_compile_features(utils PUBLIC cxx_std_26)

target_include_directories(utils PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

if(APPLE)
    target_include_directories(utils PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/macos)
endif()

# Enabled automatically for Debug builds, or explicitly via
# -DSCRIBE_LOG_STDERR=ON.
option(SCRIBE_LOG_STDERR "Mirror Scribe log output to stderr" OFF)
target_compile_definitions(utils PRIVATE
    $<$<OR:$<BOOL:${SCRIBE_LOG_STDERR}>,$<CONFIG:Debug>>:SCRIBE_LOG_STDERR>)
