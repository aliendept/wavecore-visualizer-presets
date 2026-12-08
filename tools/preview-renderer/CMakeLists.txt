cmake_minimum_required(VERSION 3.21)
project(WavecorePreviewRenderer LANGUAGES CXX)

find_package(projectM4 CONFIG REQUIRED)
find_package(OpenGL REQUIRED)

set(WEBP_LIBRARY "" CACHE FILEPATH "Full path to the libwebp dylib")
if(NOT EXISTS "${WEBP_LIBRARY}")
    message(FATAL_ERROR "Set WEBP_LIBRARY to the arm64 libwebp dylib")
endif()

add_executable(preview-renderer renderer.cpp)
target_compile_features(preview-renderer PRIVATE cxx_std_17)
target_compile_definitions(preview-renderer PRIVATE GL_SILENCE_DEPRECATION)
target_link_libraries(preview-renderer PRIVATE libprojectM::projectM OpenGL::GL "${WEBP_LIBRARY}")
