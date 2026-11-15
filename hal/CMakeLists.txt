# HAL library: hardware modules only. Use headers as #include "hal/buzzer.h"
file(GLOB MY_SOURCES "src/*.c")
add_library(hal STATIC ${MY_SOURCES})
target_include_directories(hal PUBLIC include)

# libgpiod 2.x for buttons and buzzer
target_link_libraries(hal PUBLIC gpiod m)

# Camera: OpenCV + V4L2 in C++, plain C header. Use as #include "hal/camera.h"
target_sources(hal PRIVATE src/camera.cpp)
target_include_directories(hal SYSTEM PUBLIC ${OpenCV_INCLUDE_DIRS})
target_link_libraries(hal PUBLIC ${OpenCV_LIBS})
