# Root CMake build for the Smart Bench Press Analyzer
cmake_minimum_required(VERSION 3.18)
project(bench_analyzer VERSION 1.0 DESCRIPTION "ENSC 351 Smart Bench Press Analyzer" LANGUAGES C CXX)
# Cross-compile with: cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=aarch64-toolchain.cmake

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Werror -Wpedantic -Wextra)
add_compile_options(-fdiagnostics-color)

# Address sanitizer (comment out for faster code or if libasan is missing on the board)
add_compile_options(-fsanitize=address)
add_link_options(-fsanitize=address)

# pthreads
add_compile_options(-pthread)
add_link_options(-pthread)

# OpenCV for the vision code (C++ behind C headers).
# ARM builds use the static OpenCV made by ./build-opencv-arm64.sh (folder opencv-arm64/, not in git).
if(NOT OpenCV_DIR AND CMAKE_C_COMPILER MATCHES "aarch64"
   AND EXISTS "${CMAKE_SOURCE_DIR}/opencv-arm64/lib/cmake/opencv4")
    set(OpenCV_DIR "${CMAKE_SOURCE_DIR}/opencv-arm64/lib/cmake/opencv4")
endif()
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs videoio)
message(STATUS "OpenCV ${OpenCV_VERSION} from ${OpenCV_DIR}")

add_subdirectory(hal)
add_subdirectory(app)
add_subdirectory(tools)
add_subdirectory(test)
