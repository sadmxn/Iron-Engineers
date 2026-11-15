#!/bin/sh
# install.sh  (Aseem)
# Run ON THE BOARD, from a folder holding bench_analyzer and the deploy files:
#   sudo sh install.sh
# Installs (or updates) the program, the service and systemd's hardware
# watchdog setting, enables the service on boot and (re)starts it.
# Safe to run again after every new build.
set -e
cd "$(dirname "$0")"

if [ "$(id -u)" -ne 0 ]; then
    echo "Run it with sudo:  sudo sh install.sh"
    exit 1
fi
for f in bench_analyzer bench_analyzer.service bench_analyzer.default 10-bench-watchdog.conf; do
    if [ ! -f "$f" ]; then
        echo "Missing $f next to install.sh"
        exit 1
    fi
done

systemctl stop bench_analyzer.service 2>/dev/null || true

install -m 755 bench_analyzer /usr/local/bin/bench_analyzer
install -m 644 bench_analyzer.service /etc/systemd/system/bench_analyzer.service
if [ -f /etc/default/bench_analyzer ]; then
    echo "Keeping your existing /etc/default/bench_analyzer"
else
    install -m 644 bench_analyzer.default /etc/default/bench_analyzer
fi

# systemd holds the hardware watchdog from now on (every boot)
mkdir -p /etc/systemd/system.conf.d
install -m 644 10-bench-watchdog.conf /etc/systemd/system.conf.d/10-bench-watchdog.conf
systemctl daemon-reexec
systemctl show -p RuntimeWatchdogUSec

systemctl daemon-reload
systemctl enable bench_analyzer.service
systemctl restart bench_analyzer.service
sleep 3
systemctl --no-pager status bench_analyzer.service | head -n 12
