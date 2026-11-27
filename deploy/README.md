# Running bench_analyzer as a service (Aseem)

On the board, bench_analyzer runs as the systemd service `bench_analyzer`. It
starts on boot with no login, and it is restarted automatically.

## How it recovers

| Problem | What catches it | Result |
|---|---|---|
| bench_analyzer exits or crashes | systemd (`Restart=always`) | restarted after 3 s |
| bench_analyzer hangs (main loop, motion thread or display thread stuck) | systemd watchdog (`WatchdogSec=10`): bench_analyzer sends `WATCHDOG=1` once a second, only while its threads are making progress | killed and restarted, about 13 s |
| systemd or the kernel hangs | hardware watchdog (K3 RTI, 60 s), petted by systemd (`RuntimeWatchdogSec=60s`) | board resets, service starts on boot |

Why systemd holds the hardware watchdog and bench_analyzer doesn't: on the
BeagleY-AI the K3 RTI watchdog has `nowayout = 1`. Once a program opens it,
it can never be turned off. If bench_analyzer held it, every
`systemctl stop` (for example, to run a test program) would reset the board
60 s later. systemd keeps it open for as long as the board is up.

## Files

| File | Installed to | What it is |
|---|---|---|
| `bench_analyzer.service` | `/etc/systemd/system/` | the service |
| `bench_analyzer.default` | `/etc/default/bench_analyzer` | which camera to use |
| `10-bench-watchdog.conf` | `/etc/systemd/system.conf.d/` | systemd pets the hardware watchdog |
| `install.sh` | (run it) | installs or updates everything and restarts the service |

## Install or update (board)

Copy the new `bench_analyzer` binary and the four files above into one folder
on the board (e.g. `~/bench_deploy`). Then run:

    sudo sh ~/bench_deploy/install.sh

Run the same command again after every new build. Your
`/etc/default/bench_analyzer` settings are kept, and so is the camera tuning
saved from the live feed page (`/usr/local/bin/vision.conf`, next to the
installed program).

## Everyday commands (board)

    sudo systemctl status bench_analyzer     # running? last log lines
    journalctl -u bench_analyzer -f          # live output, Ctrl+C to leave
    journalctl -u bench_analyzer -b -1       # output from before the last reboot
    sudo systemctl stop bench_analyzer       # stop until next boot
    sudo systemctl start bench_analyzer
    sudo systemctl disable bench_analyzer    # don't start on boot
    sudo systemctl enable bench_analyzer     # start on boot again
    sudo nano /etc/default/bench_analyzer    # change settings, then: sudo systemctl restart bench_analyzer

**Stop the service before running any test program** (ui_test, joystick_test,
motion_test, vision_test, i2c_test, a manual `sudo ./bench_analyzer`, ...),
because they all use the same hardware. A manual bench_analyzer refuses to
start while the service is running. Stopping the service is safe: it does not
reset the board.

Run by hand, bench_analyzer has no watchdog, so gdb breakpoints are fine.

## Hardware watchdog test (board, once)

`sudo ./watchdog_test` pets `/dev/watchdog` for 5 s, then stops, and the board
resets. It only works before `install.sh` hands the watchdog to systemd.
After that it prints "already in use", which is expected.

## Code attribution

watchdog.c/.h, watchdog_test.c, service.c/.h, the health check and lock code
in main.c, and the files in deploy/ were written with AI assistance (Claude),
then reviewed, tested on hardware and integrated by Aseem.
