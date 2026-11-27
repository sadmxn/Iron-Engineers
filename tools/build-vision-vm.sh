#!/bin/sh
# build-vision-vm.sh - builds the vision test programs for the Debian VM itself (x86, not ARM),
# so the camera code can be tried without the board:
#
#   sudo apt install -y g++ libopencv-dev     # once
#   sh tools/build-vision-vm.sh
#   ./build-vm/vision_selftest                # the arch maths, no camera needed
#   ./build-vm/vision_test sim                # the whole module on its test picture
#   ./build-vm/vision_test /dev/video0        # with the webcam connected to the VM
#   (live feed: http://localhost:8080 in the VM's browser)
#
# Only the vision module and the camera HAL are compiled, so libgpiod is not needed.
set -e
cd "$(dirname "$0")/.."
OUT=build-vm
mkdir -p $OUT
INC="-Iapp/include -Iapp/src -Ihal/include"
WARN="-Wall -Wextra -Wpedantic -Werror"

g++ -O2 -g -std=c++17 -pthread $WARN $INC test/vision_selftest.cpp \
    app/src/vision_detect.cpp app/src/vision_sim.cpp -o $OUT/vision_selftest

gcc -O2 -g -std=c11 $WARN $INC -c hal/src/camera.c -o $OUT/camera.o
gcc -O2 -g -std=c11 $WARN $INC -c test/vision_test.c -o $OUT/vision_test.o
CV_INC=$(pkg-config --cflags opencv4 | sed 's/-I/-isystem /g')   # no warnings from OpenCV's headers
g++ -O2 -g -std=c++17 -pthread $WARN $INC $CV_INC \
    app/src/vision.cpp app/src/vision_detect.cpp app/src/vision_feed.cpp app/src/vision_sim.cpp \
    $OUT/camera.o $OUT/vision_test.o $(pkg-config --libs opencv4) -o $OUT/vision_test

echo "built $OUT/vision_selftest and $OUT/vision_test"
