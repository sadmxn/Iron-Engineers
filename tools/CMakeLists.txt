# Bring-up tools for the vision module (not part of the product)
add_executable(vision_test vision_test.c)
target_link_libraries(vision_test PRIVATE vision)

add_custom_command(TARGET vision_test POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$ENV{HOME}/ensc351/public/myApps"
    COMMAND "${CMAKE_COMMAND}" -E copy
        "$<TARGET_FILE:vision_test>"
        "$ENV{HOME}/ensc351/public/myApps/vision_test"
    COMMENT "Copying vision_test to ~/ensc351/public/myApps")
