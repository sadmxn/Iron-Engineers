# Root CMake build for the Smart Bench Press Analyzer
cmake_minimum_required(VERSION 3.18)
project(bench_analyzer VERSION 1.0 DESCRIPTION "ENSC 351 Smart Bench Press Analyzer" LANGUAGES C CXX)
# Cross-compile with: cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=aarch64-toolchain.cmake

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Werror -Wpedantic -Wextra)
add_compile_options(-fdiagnostics-color)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Optimised by default: this is a real-time program on a small CPU, and unoptimised code makes
# every thread several times slower. assert() stays on. For stepping through code in gdb,
# configure with -DBENCH_OPT=-Og.
set(BENCH_OPT "-O2" CACHE STRING "Optimisation flags")
add_compile_options(${BENCH_OPT} -g)

# Address sanitizer: a debugging tool, off by default. It slows every memory access down and
# keeps handing out fresh memory, so the program is 2-3x slower and timing measurements made
# with it mean nothing. To hunt a memory bug:  cmake ... -DBENCH_ASAN=ON
# (the board then needs libasan8: sudo apt install libasan8)
option(BENCH_ASAN "Build with AddressSanitizer (debugging only, slow)" OFF)
if(BENCH_ASAN)
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address)
endif()

# pthreads
add_compile_options(-pthread)
add_link_options(-pthread)

# OpenCV, only for the vision module's live feed (drawing, JPEG/PNG encoding).
# ARM builds use the prebuilt static OpenCV in opencv-arm64/ (made by ./build-opencv-arm64.sh).
if(NOT OpenCV_DIR AND CMAKE_C_COMPILER MATCHES "aarch64"
   AND EXISTS "${CMAKE_SOURCE_DIR}/opencv-arm64/lib/cmake/opencv4")
    set(OpenCV_DIR "${CMAKE_SOURCE_DIR}/opencv-arm64/lib/cmake/opencv4")
endif()
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs)
message(STATUS "OpenCV ${OpenCV_VERSION} from ${OpenCV_DIR}")

add_subdirectory(hal)
add_subdirectory(app)
add_subdirectory(test)

# Motion track: standalone accelerometer test (has its own main, kept out of app/)
add_executable(accel_test
    test/accel_test.c
    hal/src/adc.c
    hal/src/accel.c
)
target_include_directories(accel_test PRIVATE ${CMAKE_SOURCE_DIR}/hal/include)
target_link_libraries(accel_test m)

add_executable(accel_calibrate
    test/accel_calibrate.c
    hal/src/adc.c
    hal/src/accel.c
)
target_include_directories(accel_calibrate PRIVATE ${CMAKE_SOURCE_DIR}/hal/include)
target_link_libraries(accel_calibrate m)

# Motion track: motion thread test (velocity, tilt, CSV logging)
add_executable(motion_test
    test/motion_test.c
    app/src/motion.c
    app/src/shared_state.c
    hal/src/adc.c
    hal/src/accel.c
    hal/src/timing.c
)
target_include_directories(motion_test PRIVATE
    ${CMAKE_SOURCE_DIR}/hal/include
    ${CMAKE_SOURCE_DIR}/app/include
)
target_link_libraries(motion_test m pthread)
