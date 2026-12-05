# Smart Bench Press Analyzer (ENSC 351, The Iron Engineers)

Layout:

- `hal/` : hardware modules only (`#include "hal/xxx.h"`). Built as a static library.
- `app/` : bench press logic (session, display, menu, vision, ...). Builds `bench_analyzer`.
- `tools/` : scripts for the VM (`plot_motion.py`, `build-vision-vm.sh`).
- `test/` : test programs, one small executable each (`add_test_program()` in `test/CMakeLists.txt`).
- `deploy/` : the systemd service and its install script (see "Run on boot" below).

New `.c` files in `hal/src` or `app/src` are picked up automatically, but re-run
the configure step (or `rm -rf build`) after adding or renaming files.
`.cpp` files (the vision module) are **not** picked up automatically: add them in that
folder's `CMakeLists.txt`, and give each one a plain C header (`extern "C"`) so the
C code can call it.

## One-time setup (Debian VM)
    sudo apt install -y git cmake g++-aarch64-linux-gnu

The static OpenCV for the board is already in the repo (`opencv-arm64/`), so there is
nothing to build first. Only the vision module's live feed uses it (drawing and JPEG);
it is linked statically, so nothing needs to be installed on the board for it.
`build-opencv-arm64.sh` rebuilds it (15-30 min) if a different OpenCV is ever needed.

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
`vision_selftest`, `ui_test`, `joystick_test`, `menu_test`, `i2c_test`, `tof_test` and
`watchdog_test`. Shawn's `accel_test`, `accel_calibrate` and `motion_test` stay in `build/`.

The build is optimised (`-O2`) and **AddressSanitizer is off**: the board runs four
real-time threads on a small CPU, and ASan makes every one of them 2-3 times slower, so
timing measured with it means nothing. To hunt a memory bug, build a second copy with it:

    cmake -S . -B build-asan -DCMAKE_TOOLCHAIN_FILE=aarch64-toolchain.cmake -DBENCH_ASAN=ON

(that copy needs `sudo apt install libasan8` on the board; the normal one does not).
`-DBENCH_OPT=-Og` gives a build that is easier to step through in gdb.

## Run (BeagleY-AI)
On a board with the service installed (next section), `bench_analyzer` is already
running. To run it by hand instead, stop the service first (this is safe, the board
does not reboot):

    scp ~/ensc351/public/myApps/bench_analyzer <you>@192.168.7.2:~/
    ssh <you>@192.168.7.2
    sudo systemctl stop bench_analyzer      # only if the service is installed
    sudo ./bench_analyzer [camera]
    # default: /dev/video1; "none" runs without vision; "sim" uses vision's built-in
    # test picture (no camera, no lifter: the arch on the OLED sweeps 10-40 deg)

It prints one status line per second: mode, reps, velocity, tilt, ToF bar height, arch,
camera frame rate and number of back dots, and how much CPU the whole program uses
(in % of one core; the board has four).
Ctrl+C stops it cleanly. A second copy refuses to start while one is already running.

**Session summary.** When it stops (Ctrl+C or `systemctl stop`), every thread is shut down
and then a summary is printed and saved as `session_YYYY-MM-DD_HH-MM-SS.txt` next to the
program: date and time, session time and time lifting, reps and sets, average tilt,
average rep speed (best, slowest, first, last) with whether the reps were **consistent**,
and the average arch. Consistent means the rep-to-rep variation is 10 % or less and the
slowest rep is within the menu's velocity-loss limit of the best one. A rep's speed is
only measured if the bar pauses briefly at the top (that is when the motion thread
finishes a press). If the program cannot write next to itself, the file goes to
`/var/lib/bench_analyzer/`, then `/tmp`; `BENCH_REPORT_DIR=<folder>` picks the folder.

Run from the NFS folder, `sudo` cannot write there (the NFS export maps root to nobody),
so the summary lands in `/var/lib/bench_analyzer/` and **`vision.conf` cannot be saved**.
Fix once on the VM: `chmod 777 ~/ensc351/public/myApps`.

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
    sudo nano /etc/default/bench_analyzer    # which camera, then: sudo systemctl restart bench_analyzer

Full details: `deploy/README.md`.

### Vision tests
Find the webcam: use the lowest `videoN` whose name says UGREEN (`video0` is the
board's video codec, not a camera):

    for d in /sys/class/video4linux/video*; do echo "$d: $(cat $d/name)"; done

If only `video0` is listed and `dmesg` says `No valid video chain found`, the webcam
connected at USB 1.1 speed, where it offers no video. Check the board's USB hub:
`cat /sys/bus/usb/devices/1-1/speed` must print `480`. Ours sometimes started at `12`
after boot, with nothing wrong with the webcam. Resetting the USB controller usually
brings it back to 480 (repeat if needed; unplug the webcam first and plug it in after):

    X=$(basename /sys/bus/platform/drivers/xhci-hcd/xhci-hcd.*.auto)
    echo $X | sudo tee /sys/bus/platform/drivers/xhci-hcd/unbind; sleep 2
    echo $X | sudo tee /sys/bus/platform/drivers/xhci-hcd/bind; sleep 5
    cat /sys/bus/usb/devices/1-1/speed

Then run, for example:

    ./vision_test /dev/video1 205 21 0
    # args: device, threshold (0-255), exposure (100 us units), seconds (0 = until Ctrl+C)

Once a second it prints the frame rate, the processing time per frame, the CPU used by
the vision thread and by the whole program (% of one core), the number of back dots and
the arch, and it saves `overlay.png` about 3 s in. Expect 30 fps, well under a
millisecond per frame and a few percent of one core. While it runs, the live feed with
every tuning control is at `http://192.168.7.2:8080` (see "Vision module" below).

Two more that need no camera, on the board or anywhere else:

    ./vision_test sim       # the whole module on its built-in test picture (arch sweeps 10-40 deg)
    ./vision_selftest       # arch maths on pictures with known answers; ends with ALL PASSED
                            # and the time one 640x480 frame takes on this CPU

The same two programs can be built for the VM itself (x86), to work on the vision code
without the board, with the built-in picture or a webcam connected to the VM:

    sudo apt install -y g++ libopencv-dev     # once
    sh tools/build-vision-vm.sh               # makes build-vm/vision_test and build-vm/vision_selftest
    ./build-vm/vision_test sim                # live feed: http://localhost:8080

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

## Wiring
| Part       | Pin / port                                   |
|------------|----------------------------------------------|
| Buzzer     | GPIO5, header pin 29 (via 2N2222)            |
| START      | GPIO6, header pin 31 to GND                  |
| Webcam     | USB-A (UGREEN 2K, used at 640x480 YUYV)      |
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

Flashlight attached on top of the Webcam (No wiring connections)

## Owners
Shawn (motion), Sadman (vision and session summary), Carter (safety and session), Aseem (UI and integration).
Work on your own branch, merge to `main` only when it builds. All work was merged into main through pull requests 
("Create a merge commit", not squash), so the branches keep one history.

## Code attribution
- hal/src/gpio.c, buzzer.c, buttons.c, timing.c and their headers: written with AI
  assistance (Claude), reviewed, tested on hardware and integrated by Carter.
  
- app/src/session.c, app/include/session.h: written by Carter, with design guidance and code review from Claude. The ToF-only bar zone (Nov 26) and the rep-speed sync (Nov 28) were added by Sadman; see his lines below.

- hal/src/camera.c, app/src/vision*.cpp and vision*.h, app/include/vision.h, hal/include/hal/camera.h, test/vision_test.c, test/vision_selftest.cpp, build-opencv-arm64.sh and aarch64-toolchain.cmake: written with AI assistance (Claude), reviewed and integrated by Sadman.
  The arch-only rewrite of Nov 26 (with the ToF-only bar zone in session.c, the optimised build defaults, the service's camera argument and tools/build-vision-vm.sh) was written by an AI agent (Cursor) at Sadman's guidance and direction,
  tested by it on a Debian 12 VM and an emulated ARM board (virtual cameras, simulated sensors); Sadman then tested and tuned it on the BeagleY-AI (about 29 fps, under 1 ms per frame).
  
- app/src/session_report.c, app/include/session_report.h, the session-summary calls in
  app/src/main.c, and the Nov 28 changes to app/src/motion.c (publishing each rep's peak speed),
  app/src/session.c (rep-speed sync) and app/shared_state.* (rep_peak_count): Written by Sadman with design guidance and code review from AI (Claude).
  Tested on a PC with simulated sensors under AddressSanitizer, LeakSanitizer and ThreadSanitizer, and on the BeagleY-AI (summary file and clean shutdown).
  
- hal/src/i2c_bus.c, oled.c, app/src/display.c, test/ui_test.c, their headers,
  test/CMakeLists.txt and the Nov 13 additions to app/shared_state.*: written with AI
  assistance (Claude), reviewed, tested on the BeagleY-AI and integrated by Aseem.
  
- hal/src/joystick.c, watchdog.c, app/src/menu.c, main.c, service.c,
  test/joystick_test.c, menu_test.c, watchdog_test.c, their headers, the files in
  deploy/ and the Nov 14 additions to app/shared_state.*: written with AI assistance
  (Claude), reviewed, tested on the BeagleY-AI and integrated by Aseem.
  
- hal/src/tof.c, hal/include/hal/tof.h, hal/src/vl53l1x/vl53l1_platform.c (Linux platform functions), test/i2c_test.c and test/tof_test.c: written by Carter, with design guidance and code review from AI (Claude). Tested on the BeagleY-AI with the VL53L1X.

- hal/src/vl53l1x/ and hal/include/vl53l1x/ (except the platform functions above): ST VL53L1X Ultra Lite Driver (STSW-IMG009 v3.5.5), STMicroelectronics, BSD open source licence SLA0103 (see hal/src/vl53l1x/LICENSE_ST.txt). Used unchanged.

- app/src/motion.c, hal/src/accel.c, hal/src/adc.c, their headers, test/accel_test.c, test/accel_calibrate.c, test/motion_test.c and tools/plot_motion.py: written with AI assistance (Claude), reviewed, tested on the BeagleY-AI and integrated by Shawn. The MCP3208 driver (adc.c) is based on Shawn's Assignment 2 ADC code. The TILT and SLOW warnings and Motion_resetSet() in motion.c were added by Aseem (Nov 21), and publishing each rep's peak speed by Sadman (Nov 28).

- Project layout and CMake files are based on the ENSC 351 A1/A2 starter.

## Vision module
The camera does one thing: it measures the lifter's back arch. Reps and the bar zone
come from the ToF sensor, velocity from the accelerometer; vision reports no bar zone.

**What it measures.** Three (or more) white retroreflective dots down the lifter's side,
seen from the side of the bench. The module joins them in order along the body and
reports how much that line is bent at its most raised dot: 0 deg = flat, and with the
middle dot halfway, 30 deg means it sits about 13 % of the shoulder-hip distance above
the line between the other two (5-7 cm on most people). That number goes to the OLED
("Arch 27.4 deg") and to the session's posture warning (menu: "Arch limit").

**Setting up**
- Dots: one on the side of the chest just below the armpit, one on the side of the lowest
  ribs (the highest point of the lower back when arched), one on the side of the hip. Put
  them where they form a straight line when lying flat.
- Camera: side-on to the bench, lens at about the height of the bench pad, upright (not
  rotated), with the flashlight above the camera: retroreflective tape only glows when the
  light comes from the camera's position.

**Live feed and tuning.** While the module runs (in `bench_analyzer` or `vision_test`),
`http://192.168.7.2:8080` in the VM's browser shows the camera picture with the dots, the
skeleton and the arch drawn on it, and under it the frame rate, the time per frame and the
vision thread's CPU use.

| Control | Key | What it does |
|---|---|---|
| Threshold | `+` `-` | how bright a pixel must be to count (same 0-255 scale as before) |
| Exposure | `]` `[` | camera exposure in 100 us; short enough that only the dots are bright |
| Grouping distance | `k` `j` | dots closer than this are one marker (one piece of tape) |
| Dot size | `.` `,` | markers wider than this are not back dots: drawn grey, "ignored" |
| Drag on the picture | | search window: dots are only looked for inside it. Right-click or `c`: whole picture |
| Mask view | `m` | white = accepted dot pixels, grey = bright but rejected (too big or too small) |
| Marker sizes | `i` | width and area next to each marker, for choosing the dot size |
| Snapshot | `s` | saves the annotated picture next to the program |
| Save settings | `w` | writes `vision.conf` next to the program |

`vision.conf` is loaded at every start by whichever program it sits next to and overrides
the built-in values (threshold 205, exposure 21, grouping 15, dot size 25). For the service
that is `/usr/local/bin/vision.conf`: tune on the service's own live feed and press `w`.
Run by hand from the NFS folder, `w` only works after the `chmod` under "Session summary".
Values tuned before the arch-only change still apply (same threshold scale, same sizes);
if the dots look dimmer in the mask view than they used to, lower the threshold a step.

**How it behaves**
- Once the dots are found they are followed from frame to frame, so a glint on the bar or
  a plate passing through the picture is not taken for a joint (drawn grey, "extra").
- If a dot is hidden (an arm or a plate in front of it) the last arch is kept for up to
  1 s; after that the OLED shows "Arch -- no markers" and no posture warning is given.
- "TOO BRIGHT" on the feed and in the status line means the picture has too many bright
  areas to be a marker scene: shorten the exposure or raise the threshold.
- If the camera is unplugged, `cam LOST` shows in the status line and the module opens it
  again when it comes back; the rest of the program is not affected.

**Why it is cheap, and how to check on the board.** Frames are read straight from the
camera's buffers (the brightness byte of YUYV, no copy, no colour conversion); a 640x480
frame is scanned in well under a millisecond with nothing allocated; there is one vision
thread and it runs at a lower priority (nice 10) than the motion, session and display
threads. The live feed costs nothing until a browser connects, then sends 10 pictures a
second from a thread at the lowest priority. To see it on the board:

    ./vision_selftest                        # ms per frame on this CPU, no camera needed
    ./vision_test /dev/video1 205 21 30      # fps, ms per frame, CPU of the vision thread
    sudo ./bench_analyzer                    # "cam ok 30.0 fps 3 dots | cpu NN%" every second
    top -H -p $(pidof bench_analyzer)        # per thread: "vision" and "vision-feed" are named

Files: `hal/src/camera.c` (V4L2 capture), `app/src/vision.cpp` (thread, settings),
`vision_detect.cpp` (dots and arch from one frame), `vision_feed.cpp` (live feed; the only
user of OpenCV), `vision_sim.cpp` (test picture). Other modules use `vision.h` only.
