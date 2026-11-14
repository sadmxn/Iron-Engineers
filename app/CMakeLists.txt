# Application: bench press logic, uses the HAL
file(GLOB MY_SOURCES "src/*.c")
add_executable(bench_analyzer ${MY_SOURCES})
target_include_directories(bench_analyzer PRIVATE include)
target_link_libraries(bench_analyzer LINK_PRIVATE hal)

# Copy the ARM executable to the shared folder
add_custom_command(TARGET bench_analyzer POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$ENV{HOME}/ensc351/public/myApps"
    COMMAND "${CMAKE_COMMAND}" -E copy
        "$<TARGET_FILE:bench_analyzer>"
        "$ENV{HOME}/ensc351/public/myApps/bench_analyzer"
    COMMENT "Copying ARM executable to ~/ensc351/public/myApps")

# Vision: marker tracking, zones (C++ with OpenCV, plain C header). Use as #include "vision.h"
add_library(vision STATIC src/vision.cpp)
target_include_directories(vision PUBLIC include)
target_link_libraries(vision PUBLIC hal)
target_link_libraries(bench_analyzer LINK_PRIVATE vision)
