# Smart Bench Press Analyzer (ENSC 351, The Iron Engineers)

Same layout as the A1/A2 starter:

- `hal/` : hardware modules only (`#include "hal/xxx.h"`). Built as a static library.
- `app/` : bench press logic (session, display, menu, ...). Builds `bench_analyzer`.

New `.c` files in `hal/src` or `app/src` are picked up automatically, but re-run
the configure step (or `rm -rf build`) after adding or renaming files.

## Build (Debian VM)
    cd ~/ensc351/work/bench_analyzer
    rm -rf build
    cmake -S . -B build -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc
    cmake --build build

The binary is copied to `~/ensc351/public/myApps/bench_analyzer`.

## Run (BeagleY-AI)
    scp ~/ensc351/public/myApps/bench_analyzer carter@192.168.7.2:~/
    ssh carter@192.168.7.2
    sudo ./bench_analyzer

## Wiring so far
| Part     | Pin                   |
|----------|-----------------------|
| Buzzer   | GPIO5, header pin 29 (via 2N2222) |
| START    | GPIO6, header pin 31 to GND       |

## Owners
Shawn (motion), Sadman (vision), Carter (safety and session), Aseem (UI and integration).
Work on your own branch, merge to `main` only when it builds.

## Code attribution
- hal/src/gpio.c, buzzer.c, buttons.c, timing.c and their headers: written with AI
  assistance (Claude), reviewed, tested on hardware and integrated by Carter.
  To be revised.
- Project layout and CMake files are based on the ENSC 351 A1/A2 starter.