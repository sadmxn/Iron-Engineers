# Root CMake build for the Smart Bench Press Analyzer
cmake_minimum_required(VERSION 3.18)
project(bench_analyzer VERSION 1.0 DESCRIPTION "ENSC 351 Smart Bench Press Analyzer" LANGUAGES C)
# Add CXX to LANGUAGES above once the OpenCV vision code (.cpp) is added,
# and pass -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ when configuring.

set(CMAKE_C_STANDARD 11)
add_compile_options(-Wall -Werror -Wpedantic -Wextra)
add_compile_options(-fdiagnostics-color)

# Address sanitizer (comment out for faster code or if libasan is missing on the board)
add_compile_options(-fsanitize=address)
add_link_options(-fsanitize=address)

# pthreads
add_compile_options(-pthread)
add_link_options(-pthread)

add_subdirectory(hal)
add_subdirectory(app)
