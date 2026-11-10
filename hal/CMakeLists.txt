# HAL library: hardware modules only. Use headers as #include "hal/buzzer.h"
file(GLOB MY_SOURCES "src/*.c")
add_library(hal STATIC ${MY_SOURCES})
target_include_directories(hal PUBLIC include)

# libgpiod 2.x for buttons and buzzer
target_link_libraries(hal PUBLIC gpiod)
