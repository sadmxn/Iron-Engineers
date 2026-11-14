#!/usr/bin/env python3
"""Plot a motion CSV: acceleration, integrated velocity, and still (zero-velocity reset) periods.

Usage:  python3 tools/plot_motion.py reps.csv            (opens a window)
        python3 tools/plot_motion.py reps.csv out.png    (saves an image for the report)
"""
import csv
import sys

import matplotlib
if len(sys.argv) > 2:
    matplotlib.use("Agg")
import matplotlib.pyplot as plt


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)

    t, acc, vel, still, tilt = [], [], [], [], []
    with open(sys.argv[1]) as f:
        for row in csv.DictReader(f):
            t.append(int(row["t_ms"]) / 1000.0)
            acc.append(float(row["accel_up_mps2"]))
            vel.append(float(row["velocity_mps"]))
            still.append(int(row["still"]))
            tilt.append(float(row["tilt_deg"]))

    if len(t) < 2:
        print("Not enough samples in the file.")
        sys.exit(1)

    duration = t[-1] - t[0]
    rate = (len(t) - 1) / duration if duration > 0 else 0
    print(f"{len(t)} samples over {duration:.1f} s ({rate:.1f} Hz)")

    fig, (ax1, ax2, ax3) = plt.subplots(3, 1, sharex=True, figsize=(11, 8))

    ax1.plot(t, acc, linewidth=0.8)
    ax1.set_ylabel("Vertical accel (m/s²)")
    ax1.set_title("Bar motion: acceleration, integrated velocity, zero-velocity resets")

    ax2.plot(t, vel, linewidth=1.0)
    ax2.axhline(0, color="grey", linewidth=0.5)
    ax2.set_ylabel("Velocity (m/s)")

    ax3.plot(t, tilt, linewidth=0.8)
    ax3.set_ylabel("Tilt (deg)")
    ax3.set_xlabel("Time (s)")

    # Shade still periods (where velocity is reset to zero) on every plot.
    start = None
    for i, s in enumerate(still + [0]):
        if s and start is None:
            start = t[i]
        elif not s and start is not None:
            end = t[i - 1]
            for ax in (ax1, ax2, ax3):
                ax.axvspan(start, end, color="green", alpha=0.12, linewidth=0)
            start = None

    ax1.text(0.01, 0.92, "green = still, velocity reset to 0", transform=ax1.transAxes, fontsize=9)
    fig.tight_layout()

    if len(sys.argv) > 2:
        fig.savefig(sys.argv[2], dpi=150)
        print(f"Saved {sys.argv[2]}")
    else:
        plt.show()


if __name__ == "__main__":
    main()