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

# Aseem: hardware watchdog check (only before install.sh, see deploy/README.md)
add_test_program(watchdog_test watchdog_test.c)
