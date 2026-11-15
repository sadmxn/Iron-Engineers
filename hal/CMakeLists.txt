# HAL library: hardware modules only. Use headers as #include "hal/buzzer.h"
# src/vl53l1x and include/vl53l1x: ST VL53L1X Ultra Lite Driver (STSW-IMG009 v3.5.5),
# ST BSD open source licence SLA0103 (see src/vl53l1x/LICENSE_ST.txt).
# vl53l1_platform.c: Linux platform functions filled in by Carter.
file(GLOB MY_SOURCES "src/*.c" "src/vl53l1x/*.c")
add_library(hal STATIC ${MY_SOURCES})
target_include_directories(hal PUBLIC include include/vl53l1x)

# libgpiod 2.x for buttons and buzzer
target_link_libraries(hal PUBLIC gpiod m)

# Camera: OpenCV + V4L2 in C++, plain C header. Use as #include "hal/camera.h"
target_sources(hal PRIVATE src/camera.cpp)
target_include_directories(hal SYSTEM PUBLIC ${OpenCV_INCLUDE_DIRS})
target_link_libraries(hal PUBLIC ${OpenCV_LIBS})
