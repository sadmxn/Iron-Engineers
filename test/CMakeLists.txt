# Hardware test programs (not part of bench_analyzer).
# Each one is its own small executable copied to ~/ensc351/public/myApps.
# When merging other branches that also add tests here, just keep every
# add_test_program() line.

function(add_test_program NAME)
    add_executable(${NAME} ${ARGN})
    target_include_directories(${NAME} PRIVATE ${CMAKE_SOURCE_DIR}/app/include)
    target_link_libraries(${NAME} PRIVATE hal)
    add_custom_command(TARGET ${NAME} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$ENV{HOME}/ensc351/public/myApps"
        COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:${NAME}>"
                "$ENV{HOME}/ensc351/public/myApps/${NAME}")
endfunction()

# Aseem: display module, scripted fake set (no joystick)
add_test_program(ui_test ui_test.c
    ${CMAKE_SOURCE_DIR}/app/src/shared_state.c
    ${CMAKE_SOURCE_DIR}/app/src/display.c
    ${CMAKE_SOURCE_DIR}/app/src/menu.c)

# Aseem: joystick wiring / direction check
add_test_program(joystick_test joystick_test.c)

# Aseem: joystick menu on the OLED
add_test_program(menu_test menu_test.c
    ${CMAKE_SOURCE_DIR}/app/src/shared_state.c
    ${CMAKE_SOURCE_DIR}/app/src/display.c
    ${CMAKE_SOURCE_DIR}/app/src/menu.c)

# Carter: shared I2C bus check, reads the VL53L1X model ID (expect 0xEA 0xCC)
add_test_program(i2c_test i2c_test.c)

# Carter: VL53L1X distance readings through the ULD driver
add_test_program(tof_test tof_test.c)
# Aseem: hardware watchdog check (only before install.sh, see deploy/README.md)
add_test_program(watchdog_test watchdog_test.c)

# Sadman: vision module on its own (camera or "sim", back dots, arch, live feed on port 8080)
add_test_program(vision_test vision_test.c)
target_link_libraries(vision_test PRIVATE vision)

# Sadman: vision maths on synthetic pictures with known answers, plus the time one frame
# takes on this CPU. Needs no camera; the file's first lines show how to build it on the VM.
add_test_program(vision_selftest vision_selftest.cpp
    ${CMAKE_SOURCE_DIR}/app/src/vision_detect.cpp
    ${CMAKE_SOURCE_DIR}/app/src/vision_sim.cpp)
target_include_directories(vision_selftest PRIVATE ${CMAKE_SOURCE_DIR}/app/src)
