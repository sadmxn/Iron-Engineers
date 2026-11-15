# Smart Bench Press Analyzer (ENSC 351, The Iron Engineers)

Same layout as the A1/A2 starter:

- `hal/` : hardware modules only (`#include "hal/xxx.h"`). Built as a static library.
- `app/` : bench press logic (session, display, menu, vision, ...). Builds `bench_analyzer`.
- `tools/` : bring-up and test programs, not part of the product (`vision_test`).

New `.c` files in `hal/src` or `app/src` are picked up automatically, but re-run
the configure step (or `rm -rf build`) after adding or renaming files.
`.cpp` files (OpenCV code) are **not** picked up automatically: add them in that
folder's `CMakeLists.txt`, and give each one a plain C header (`extern "C"`) so the
C code can call it.

## One-time setup (Debian VM)
    sudo apt install -y git cmake g++-aarch64-linux-gnu
    cd ~/ensc351/work/Iron-Engineers
    bash build-opencv-arm64.sh     # static OpenCV for the board, into ./opencv-arm64 (15-30 min)

`opencv/`, `opencv-arm64/` and `build-opencv-arm64/` are git-ignored, so every
teammate builds them once. Without `opencv-arm64/`, CMake stops at `find_package(OpenCV)`.
OpenCV is linked statically, so nothing needs to be installed on the board for it.

## Build (Debian VM)
    cd ~/ensc351/work/Iron-Engineers
    rm -rf build
    cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=aarch64-toolchain.cmake
    cmake --build build -j$(nproc)

Both binaries are copied to `~/ensc351/public/myApps/`: `bench_analyzer` and `vision_test`.

AddressSanitizer is on by default (`-fsanitize=address`). If the board reports
`libasan.so not found`, install `libasan8` on the board or comment out the two ASan
lines in the root `CMakeLists.txt`.

## Run (BeagleY-AI)
    scp ~/ensc351/public/myApps/bench_analyzer carter@192.168.7.2:~/
    ssh carter@192.168.7.2
    sudo ./bench_analyzer

### Vision test
Find the webcam: use the lowest `videoN` whose name says UGREEN (`video0` is the
board's video codec, not a camera):

    for d in /sys/class/video4linux/video*; do echo "$d: $(cat $d/name)"; done

Then run, for example:

    ./vision_test /dev/video1 150 50 20 150 220
    # args: device, threshold (0-255), exposure (100 us units), seconds, rack line y, chest line y

It prints fps, processing time, marker count, bar position and zone once a second,
and saves `overlay.png` about 3 s in. Retroreflective tape only glows when the light
comes from the camera's position, so keep the lens in the centre of the ring light.
Tested at 29 fps and 2.7 ms of processing per frame.

`tools/vision_test.py` does the same in Python (needs `python3-opencv` and
`v4l-utils`), and `tools/make_test_clip.py` makes a synthetic marker video for
testing without a camera.

### Display test (OLED)
    sudo ./ui_test
    # about 42 s scripted fake set that shows every screen

## Wiring so far
| Part       | Pin / port                                   |
|------------|----------------------------------------------|
| Buzzer     | GPIO5, header pin 29 (via 2N2222)            |
| START      | GPIO6, header pin 31 to GND                  |
| Webcam     | USB-A (UGREEN 2K, used at 640x480 YUYV)      |
| Ring light | separate USB charger, lens in centre of ring |
| OLED       | VCC pin 1 (3.3 V), GND pin 6, SDA pin 3, SCL pin 5 (`/dev/i2c-1`, 0x3C) |

## Owners
Shawn (motion), Sadman (vision), Carter (safety and session), Aseem (UI and integration).
Work on your own branch, merge to `main` only when it builds.

## Code attribution
- hal/src/gpio.c, buzzer.c, buttons.c, timing.c and their headers: written with AI
  assistance (Claude), reviewed, tested on hardware and integrated by Carter.
  To be revised.
- hal/src/camera.cpp, app/src/vision.cpp, their headers, tools/vision_test.c,
  tools/vision_test.py, tools/make_test_clip.py, build-opencv-arm64.sh and
  aarch64-toolchain.cmake: written with AI assistance (Claude), reviewed, tested on
  the BeagleY-AI and integrated by Sadman.
- hal/src/i2c_bus.c, oled.c, app/src/display.c, test/ui_test.c, their headers,
  test/CMakeLists.txt and the Nov 13 additions to app/shared_state.*: written with AI
  assistance (Claude), reviewed, tested on the BeagleY-AI and integrated by Aseem.
- Project layout and CMake files are based on the ENSC 351 A1/A2 starter.

## Running on boot (systemd service + watchdog)
See deploy/README.md. Short version (board): `sudo sh ~/bench_deploy/install.sh` installs and starts it. Run `sudo systemctl stop bench_analyzer` before running any test program.
