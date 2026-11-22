# Smart Bench Press Analyzer (ENSC 351, The Iron Engineers)

Same layout as the A1/A2 starter:

- `hal/` : hardware modules only (`#include "hal/xxx.h"`). Built as a static library.
- `app/` : bench press logic (session, display, menu, vision, ...). Builds `bench_analyzer`.
- `tools/` : bring-up and test programs, not part of the product (`vision_test`).
- `test/` : hardware test programs, one small executable each (`add_test_program()` in `test/CMakeLists.txt`).
- `deploy/` : the systemd service and its install script (see "Run on boot" below).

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

### Debian 12 VMs only: libgpiod 2.x
Debian 12 ships libgpiod 1.6, but `hal/src/gpio.c` needs 2.x. Build libgpiod 2.1.3
for ARM as a static library once (source: `libgpiod-2.1.3.tar.xz` from
https://mirrors.edge.kernel.org/pub/software/libs/libgpiod/), from inside its folder:

    ./configure --host=aarch64-linux-gnu --prefix=$HOME/ensc351/gpiod-arm64 \
        --enable-static --disable-shared --disable-tools --disable-bindings-cxx
    make && make install

Then add these two options to the `cmake -S . -B build ...` line below:

    -DCMAKE_C_FLAGS="-isystem $HOME/ensc351/gpiod-arm64/include" -DCMAKE_EXE_LINKER_FLAGS="-L$HOME/ensc351/gpiod-arm64/lib"

It is linked statically, so the board needs nothing extra.

## Build (Debian VM)
    cd ~/ensc351/work/Iron-Engineers
    rm -rf build
    cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=aarch64-toolchain.cmake
    cmake --build build -j$(nproc)

These are copied to `~/ensc351/public/myApps/`: `bench_analyzer`, `vision_test`,
`ui_test`, `joystick_test`, `menu_test` and `watchdog_test`. Shawn's `accel_test`,
`accel_calibrate` and `motion_test` stay in `build/`.

AddressSanitizer is on by default (`-fsanitize=address`). If the board reports
`libasan.so not found`, install `libasan8` on the board or comment out the two ASan
lines in the root `CMakeLists.txt`.

## Run (BeagleY-AI)
On a board with the service installed (next section), `bench_analyzer` is already
running. To run it by hand instead, stop the service first (this is safe, the board
does not reboot):

    scp ~/ensc351/public/myApps/bench_analyzer <you>@192.168.7.2:~/
    ssh <you>@192.168.7.2
    sudo systemctl stop bench_analyzer      # only if the service is installed
    sudo ./bench_analyzer [camera] [rackLineY] [chestLineY]
    # defaults: /dev/video1 150 220; camera "none" runs without vision

It prints one status line per second (mode, reps, velocity, tilt, bar zone, camera).
Ctrl+C stops it cleanly. A second copy refuses to start while one is already running.

**Stop the service before running any test program** below too (`vision_test`,
`ui_test`, `motion_test`, `i2c_test`, ...): they use the same hardware.

## Run on boot (systemd service + watchdog)
`bench_analyzer` runs as the systemd service `bench_analyzer`: it starts on boot
with no login and recovers by itself.

| Problem | What catches it | Result |
|---|---|---|
| Crash or exit | systemd (`Restart=always`) | restarted after 3 s |
| Hang (main loop, motion or display thread stuck for 3 s) | systemd watchdog (`WatchdogSec=10`): `bench_analyzer` pings it once a second only while its threads make progress | killed and restarted, about 13 s |
| systemd or the kernel hangs | hardware watchdog (K3 RTI, 60 s), petted by systemd | board resets, service starts on boot |

`bench_analyzer` never opens `/dev/watchdog` itself: the board's watchdog can never
be stopped once opened (`nowayout = 1`), so systemd holds it.

Install or update (copy `bench_analyzer` and the four files in `deploy/` into one
folder on the board first; run it again after every new build):

    sudo sh ~/bench_deploy/install.sh

Everyday commands (board):

    sudo systemctl status bench_analyzer     # running? last log lines
    journalctl -u bench_analyzer -f          # live output, Ctrl+C to leave
    sudo systemctl stop bench_analyzer       # stop until next boot (safe)
    sudo systemctl disable bench_analyzer    # don't start on boot
    sudo nano /etc/default/bench_analyzer    # camera and zone lines, then: sudo systemctl restart bench_analyzer

Full details: `deploy/README.md`.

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

### Display, joystick and menu tests (OLED)
    sudo ./ui_test
    # about 42 s scripted fake set that shows every screen
    sudo ./joystick_test
    # prints raw X/Y (0-4095, about 2048 at rest) and every UP/DOWN/LEFT/RIGHT/PRESS event
    sudo ./menu_test
    # the joystick menu on the OLED: press to open, up/down to move, left/right to change

### Watchdog test
    sudo ./watchdog_test
    # pets /dev/watchdog for 5 s, then stops: the board resets about 30-90 s later

Only works on a board where the service has never been installed (afterwards systemd
holds the watchdog and it prints "already in use").

## Wiring so far
| Part       | Pin / port                                   |
|------------|----------------------------------------------|
| Buzzer     | GPIO5, header pin 29 (via 2N2222)            |
| START      | GPIO6, header pin 31 to GND                  |
| Webcam     | USB-A (UGREEN 2K, used at 640x480 YUYV)      |
| Ring light | separate USB charger, lens in centre of ring |
| OLED       | VCC pin 1 (3.3 V), GND pin 6, SDA pin 3, SCL pin 5 (`/dev/i2c-1`, 0x3C) |
| VL53L1X ToF | same I2C bus as the OLED (pins 3 and 5), address 0x29 |
| MCP3208 ADC | SPI0 CE0 (`/dev/spidev0.0`): DIN pin 19, DOUT pin 21, CLK pin 23, CS pin 24, 3.3 V only |
| Accelerometer (ADXL335) | MCP3208 CH0-CH2 |
| Joystick   | VRx MCP3208 CH3, VRy CH4, +5V pin to 3.3 V, GND, SW GPIO26 header pin 37 (internal pull-up) |

MCP3208 (notch up, pin 1 top-left, pins 1-8 down the left, 9-16 up the right):

| Chip pin | Name | Goes to |
|---|---|---|
| 1, 2, 3 | CH0-CH2 | Accelerometer |
| 4, 5 | CH3, CH4 | Joystick VRx, VRy |
| 6, 7, 8 | CH5-CH7 | Unused |
| 9, 14 | DGND, AGND | GND |
| 10, 11, 12, 13 | CS, DIN, DOUT, CLK | Header pins 24, 19, 21, 23 |
| 15, 16 | VREF, VDD | 3.3 V |

GPIOs already taken: 2, 3 (I2C), 5 (buzzer), 6 (START), 8-11 (SPI), 26 (joystick press).

## Owners
Shawn (motion), Sadman (vision), Carter (safety and session), Aseem (UI and integration).
Work on your own branch, merge to `main` only when it builds. New work starts from
`integration`; it goes into `main` by pull request with "Create a merge commit"
(not squash), so the branches keep one history.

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
- hal/src/joystick.c, watchdog.c, app/src/menu.c, main.c, service.c,
  test/joystick_test.c, menu_test.c, watchdog_test.c, their headers, the files in
  deploy/ and the Nov 14 additions to app/shared_state.*: written with AI assistance
  (Claude), reviewed, tested on the BeagleY-AI and integrated by Aseem.
- hal/src/tof.c, hal/include/hal/tof.h, hal/src/vl53l1x/vl53l1_platform.c (Linux platform functions), test/i2c_test.c and test/tof_test.c: written by Carter, with design guidance and code review from AI (Claude). Tested on the BeagleY-AI with the VL53L1X.
- hal/src/vl53l1x/ and hal/include/vl53l1x/ (except the platform functions above): ST VL53L1X Ultra Lite Driver (STSW-IMG009 v3.5.5), STMicroelectronics, BSD open source licence SLA0103 (see hal/src/vl53l1x/LICENSE_ST.txt). Used unchanged.
- Project layout and CMake files are based on the ENSC 351 A1/A2 starter.

## Vision module
Webcam + retroreflective markers: red tape = bar, white tape = rack, white dots = back.
Reports the bar's zone (above rack / mid / below chest); the live tool also draws the back
skeleton and measures the arch. Full guide: [VISION.md](VISION.md).

    python3 tools/vision_live.py /dev/video0 205 21 --red-ratio 2.0      # live tuning view (VM)
    ./vision_test /dev/video1 205 21 0 150 220 2.0                       # on the Beagle
    # while it runs: live feed at http://192.168.7.2:8080 in the VM's browser
