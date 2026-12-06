# Smart Bench Press Analyzer by The Iron Engineers©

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
Ctrl+C stops it cleanly and saves a session summary (see "Session summary" below).
A second copy refuses to start while one is already running.

**Stop the service before running any test program** below too (`vision_test`,
`ui_test`, `motion_test`, `i2c_test`, ...): they use the same hardware.

## Run on boot (systemd service + watchdog)
`bench_analyzer` runs as the systemd service `bench_analyzer`: it starts on boot
with no login and recovers by itself.

| Problem | What catches it | Result |
|---|---|---|
| Crash or exit | systemd (`Restart=always`) | restarted after 3 s |
| Hang (main loop, motion, session or display thread stuck for 3 s) | systemd watchdog (`WatchdogSec=10`): `bench_analyzer` pings it once a second only while its threads make progress | killed and restarted, about 13 s |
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

## How the program fits together
`bench_analyzer` (`app/src/main.c`) runs a handful of threads that never call each other:
each one writes its latest values to one shared struct and reads everyone else's from it.

| Thread | Runs | Reads | Writes to shared state |
|---|---|---|---|
| motion | 100 times a second | accelerometer (MCP3208 CH0-CH2) | velocity, tilt, each rep's peak speed |
| session | every 50 ms | ToF sensor, START button, shared state | bar height, mode, reps, warnings, last set |
| vision | about 30 frames a second | camera | nothing directly: main copies its arch |
| display | joystick every 30 ms, screen every 200 ms | shared state, joystick | menu settings |
| main | every 50 ms | vision and shared state | arch and "markers visible"; status line once a second |

(Vision also has a `vision-feed` thread that serves the live page.)

**Shared state** (`app/src/shared_state.c`): one struct (`BenchState`) behind one mutex. A
producer calls a setter (`SharedState_setMotion()`, `SharedState_setRepCount()`, ...); a
reader takes a copy of the whole struct with `SharedState_get()`, so it never holds the
lock while it works and always sees one consistent moment. The menu settings and the
last set's summary are kept there too.

**Start and stop.** main starts the modules in the order they depend on each other (shared
state, I2C bus, ADC, accelerometer and motion, vision, ToF, buzzer, buttons and session,
display last) and stops them in reverse. A missing camera, display, ToF sensor, buzzer or
button is reported and the rest keeps running. A lock file (`/run/bench_analyzer.lock`)
stops a second copy. Ctrl+C or `systemctl stop` (SIGTERM) only sets a flag: the main loop
sees it, every thread is stopped and joined, then the session summary is written.

**Health check.** The motion, session and display threads each count their loop passes.
If one stops counting for 3 s, main prints which one and stops pinging the systemd
watchdog, so systemd restarts the program (see "Run on boot").

Files: `app/src/main.c`, `app/src/shared_state.c`, `app/src/service.c` (systemd notify
messages, written by hand so libsystemd is not needed), `hal/src/timing.c`.

## Motion module (accelerometer)
Measures the bar's vertical speed and its tilt from an ADXL335 accelerometer clipped to
the end of the bar, read through the MCP3208 ADC.

**How it works**
- A thread reads the accelerometer 100 times a second. It sleeps until fixed deadlines
  (`clock_nanosleep` on absolute times), so the rate never drifts; a sample that misses its
  deadline is counted as an overrun.
- Raw ADC counts become g with two numbers per axis: g = (raw - offset) / countsPerG
  (`DEFAULT_CALIBRATION` in `hal/src/accel.c`).
- **Still detection:** the bar is still when, over the last 50 samples (0.5 s), the size of
  the acceleration varies by less than 0.03 g and averages within 0.15 g of 1 g.
- **While still:** velocity is set to 0 (a zero-velocity update), and the module learns
  which way gravity points and how big 1 g reads on this sensor.
- **While moving:** vertical acceleration = |a| minus |a| at rest. Using the size of the
  reading instead of one fixed axis means the sensor rolling with the bar is not mistaken
  for acceleration. Anything under 0.02 g is ignored so noise does not add up, and the
  rest is integrated into velocity. If the bar never holds still for 8 s, velocity is reset
  to 0, because by then it has drifted.
- **No velocity until the first still period:** after start the bar has to be held still once
  (about 2 s on the rack) so the module knows which way is down. Until then velocity reads
  exactly 0.00.
- **Rep speed:** when the bar goes still after moving, the fastest upward speed of that
  movement is the rep's peak speed, if it is at least 0.25 m/s. It goes to shared state
  for the session's SLOW warning, the "Last set" screen and the session summary.
- **Tilt:** the gravity direction, smoothed so movement does not shake it, gives the angle
  of the bar from horizontal. `MOTION_BAR_AXIS` in `motion.c` says which sensor axis runs
  along the bar (0 = X); change it if the sensor is mounted differently.

**Calibration.** `accel_calibrate` walks through six positions (each axis straight up, then
straight down), averages 2 s of readings in each and rejects a position if the sensor
moved. For each axis, offset = (up + down) / 2 and countsPerG = (up - down) / 2. It prints
a block to paste into `DEFAULT_CALIBRATION`. At rest the total should then read 0.99 to
1.01 g in any orientation.

**How to check** (these stay in `build/`; copy them to the board yourself):

    sudo ./accel_test              # raw counts and g for X, Y and Z
    sudo ./accel_calibrate         # the guided six-position calibration
    sudo ./motion_test             # STILL and vel +0.00 at rest, samples +100 a second, overruns 0
    sudo ./motion_test reps.csv    # also logs every sample to a CSV file
    python3 tools/plot_motion.py reps.csv          # on the VM: acceleration, velocity, still periods
    python3 tools/plot_motion.py reps.csv out.png  # same, saved as a picture

Files: `app/src/motion.c`, `hal/src/accel.c`, `hal/src/adc.c` (MCP3208 over SPI,
`/dev/spidev0.0`, 250 kHz), `test/accel_test.c`, `test/accel_calibrate.c`,
`test/motion_test.c`, `tools/plot_motion.py`.

## Session module (ToF sensor, reps, pin alarm, warnings)
Works out what the lifter is doing from the bar's height, counts reps, sounds the pin
alarm and gives the form warnings.

**Bar height.** A VL53L1X time-of-flight sensor on the floor under the bar, pointing up,
reads the distance to the bar every 50 ms (long-distance mode, 50 ms timing budget;
readings the sensor marks as invalid are skipped). The height puts the bar in a zone:

| Zone | Bar height | Constant in `session.c` |
|---|---|---|
| Rack | 900 mm or more | `RACK_THRESHOLD_MM` |
| Chest | 800 mm or less | `CHEST_THRESHOLD_MM` |
| Middle | in between | |

A zone only counts after three readings in a row agree (150 ms), so one noisy reading
cannot count a rep. Measure your own rack and chest heights with `tof_test` and set the
thresholds a little inside them: rack threshold a little below the rack reading, chest
threshold a little above the chest reading.

**States** (shown on the OLED and in the status line):

| State | Starts when | What happens |
|---|---|---|
| RACKED | the program starts, or 5 s after a set ends | waits; the menu can be opened |
| LIFTING | the bar leaves the rack zone, or START (GPIO6) is pressed | a rep counts each time the bar reaches the chest zone and comes back up to the rack zone (short beep) |
| PIN ALARM | the bar stays in the chest zone, moving less than 25 mm, for the pin-alarm time (menu, default 3 s) | the buzzer pulses every 250 ms and the OLED flashes PINNED! until the bar is back in the rack zone |
| DONE | the bar has been in the rack zone for 10 s, or the pin alarm ended | long beep; reps, best, average and slowest rep speed and the set time are saved for the menu's "Last set" |

**Warnings** (only while LIFTING; a double beep when one turns on, and the OLED's warning
line shows it until it clears):
- `! TILT`: the bar's tilt is more than the tilt limit (menu, default 5 deg).
- `! ARCH`: the back dots are visible and the arch is more than the arch limit (menu,
  default 30 deg).
- `! SLOW`: the last rep's peak speed is more than the velocity-loss limit (menu, default
  20 %) below the set's fastest rep.

**Rep speed.** The ToF counts a rep while the bar is still rising, but the motion module only
knows that rep's peak speed once the bar stops at the top, about half a second later. So
each counted rep waits up to 3 s for the next peak the motion module publishes; a rep
with no pause at the top gets no speed.

**How to check**

    sudo ./i2c_test     # reads the VL53L1X model ID over the shared I2C bus: 0xea 0xcc
    sudo ./tof_test     # 250 distance readings in mm

Files: `app/src/session.c`, `hal/src/tof.c` and `hal/src/vl53l1x/` (ST's driver),
`hal/src/i2c_bus.c` (the shared I2C bus: one mutex, so the OLED and the ToF sensor never
talk over each other), `hal/src/buzzer.c`, `hal/src/buttons.c`, `hal/src/gpio.c` (libgpiod 2).

## Display and menu (OLED, joystick)
Shows the live numbers on a 128x64 SSD1306 OLED and lets the lifter change the limits
with a joystick.

**How it works.** The display thread reads the joystick every 30 ms and redraws the screen
from shared state every 200 ms (straight away after a joystick input). No other module
touches the OLED: they update shared state and the screen follows. Text is drawn into a
framebuffer in RAM and sent over I2C in one flush. The screen has 8 lines of 21
characters; lines 0-1 are the yellow band.

| State | Screen |
|---|---|
| RACKED | BENCH READY, "Unrack bar to start", the last set's reps |
| LIFTING | warning line ("Form OK", or for example "! SLOW ARCH"), big rep count, live velocity, last rep's peak speed, arch (or "Arch -- no markers"), tilt |
| PIN ALARM | flashing "PINNED!" and "HELP: LIFT THE BAR" |
| DONE | "SET DONE - SAVED", the reps and the last rep's speed |

**Menu.** Press the joystick while the bar is racked. Up and down pick an item, left and
right change it, and the change takes effect at once:

| Item | Range (step) | Default |
|---|---|---|
| Pin alarm | 1-10 s (0.5) | 3 s |
| Vel loss | 5-50 % (5) | 20 % |
| Arch limit | 10-60 deg (1) | 30 deg |
| Tilt limit | 1-15 deg (0.5) | 5 deg |
| Last set | press: reps, best, average and slowest speed, time | |
| Exit | press: back to the live screen | |

The menu closes by itself after 30 s without input and the moment a lift starts, so it can
never hide the live screen or the pin alarm. The settings go back to the defaults when the
program restarts.

**Joystick.** Read through the MCP3208 (X on CH3, Y on CH4, about 2048 at rest); the push
button is GPIO26. Holding a direction repeats it after 0.5 s, then every 0.15 s, so values
scroll. If up and down are swapped, flip the `#define` in `joystick.h`.

**How to check**

    sudo ./ui_test         # 42 s scripted set that shows every screen
    sudo ./joystick_test   # raw X/Y and every UP/DOWN/LEFT/RIGHT/PRESS event
    sudo ./menu_test       # the menu on its own

Files: `app/src/display.c`, `app/src/menu.c`, `hal/src/oled.c`, `hal/src/joystick.c`,
`hal/src/i2c_bus.c`.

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

## Session summary
When the program stops (Ctrl+C or `systemctl stop`), every thread is shut down first, then
a summary of the whole run is printed and saved as `session_YYYY-MM-DD_HH-MM-SS.txt` next
to the program. For example (made-up numbers):

    Smart Bench Press Analyzer - session summary
    ============================================
    Date              : Saturday 2026-11-28
    Start / end time  : 19:24:32 - 19:25:06 MST
    Bench session time: 34 s (program running)
    Time lifting      : 19 s (bar off the rack)

    Number of reps    : 10 in 2 sets
    Average tilt      : 2.5 deg (max 3.0 deg, while lifting)
    Average velocity  : 0.48 m/s peak per rep (10 of 10 reps measured)
      best / slowest  : 0.54 / 0.30 m/s (slowest 44 % below best)
      first / last    : 0.50 / 0.30 m/s
      rep-to-rep CV   : 14.5 %
      Reps consistent : NO (speed varied a lot from rep to rep; slowest rep lost too much speed)
    Average arch angle: 35.0 deg (max 40.0 deg, back markers seen 75 % of the time, while lifting)

**How it works**
- main's loop hands it the shared state and the motion status every 50 ms. It keeps only
  running totals (no samples are stored and nothing is allocated, so there is nothing to
  free), and only the main thread touches it, so it needs no lock.
- **Reps and sets:** every increase of the session's rep count is added to a total (the
  count starts again at 0 for each set); a set is counted each time the bar comes off the
  rack.
- **Tilt and arch** are averaged only while the bar is off the rack (over the whole run if no
  set was ever detected). The arch only uses frames where the back dots were seen.
- **Rep speed:** each counted rep takes the next peak speed the motion module finishes
  within 3 s, so a rep needs a short pause at the top to be measured ("10 of 10 reps
  measured").
- **Consistent** means the rep-to-rep variation (coefficient of variation, CV) is 10 % or
  less and the slowest rep is within the menu's velocity-loss limit of the fastest one.
- It is written after every thread has stopped and the buzzer is off. If the program
  cannot write next to itself, the file goes to `/var/lib/bench_analyzer/`, then `/tmp`;
  `BENCH_REPORT_DIR=<folder>` picks the folder.

Run from the NFS folder, `sudo` cannot write there (the NFS export maps root to nobody),
so the summary lands in `/var/lib/bench_analyzer/` and **`vision.conf` cannot be saved**.
Fix once on the VM: `chmod 777 ~/ensc351/public/myApps`.

Files: `app/src/session_report.c`, `app/include/session_report.h`.
