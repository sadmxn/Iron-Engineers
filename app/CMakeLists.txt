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

# Vision: back arch from the camera (C++, plain C header). Use as #include "vision.h"
#   vision.cpp         thread, settings, the C interface
#   vision_detect.cpp  markers and arch from one frame (no OpenCV, no camera)
#   vision_feed.cpp    live feed for a browser: the only file that uses OpenCV
#   vision_sim.cpp     synthetic picture, for running without a camera
add_library(vision STATIC
    src/vision.cpp
    src/vision_detect.cpp
    src/vision_feed.cpp
    src/vision_sim.cpp)
target_include_directories(vision PUBLIC include PRIVATE src)
target_include_directories(vision SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(vision PUBLIC hal ${OpenCV_LIBS})
target_link_libraries(bench_analyzer LINK_PRIVATE vision)
