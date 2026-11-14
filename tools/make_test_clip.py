#!/usr/bin/env python3
"""make_test_clip.py: write a synthetic marker video for testing without a camera.

Usage: python3 make_test_clip.py [output] [seconds]
  output   file to write (default test_clip.avi)
  seconds  clip length (default 10)

The clip looks like a low-exposure frame under the ring light: dark background,
three fixed bright dots (rack and body markers) and one bigger "bar" dot moving
up and down like reps. Replay it with:
  ./build/vision_test test_clip.avi 200 20 10 100 380
"""
import math
import sys

import cv2
import numpy as np

W, H, FPS = 640, 480, 30


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "test_clip.avi"
    seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 10

    # MJPG in AVI is built into OpenCV, so this needs no FFmpeg on either end.
    writer = cv2.VideoWriter(out, cv2.VideoWriter_fourcc(*"MJPG"), FPS, (W, H))
    if not writer.isOpened():
        sys.exit(f"Cannot write {out}")

    rng = np.random.default_rng(1)
    for i in range(int(seconds * FPS)):
        t = i / FPS
        frame = rng.integers(0, 40, (H, W), dtype=np.uint8)       # dark, noisy background
        for x, y in [(80, 100), (560, 100), (320, 420)]:          # fixed markers
            cv2.circle(frame, (x, y), 6, 255, -1)
        bar_y = int(240 + 160 * math.sin(2 * math.pi * t / 3))     # one rep every 3 s
        cv2.circle(frame, (320, bar_y), 12, 255, -1)               # bar marker (largest)
        writer.write(cv2.cvtColor(frame, cv2.COLOR_GRAY2BGR))

    writer.release()
    print(f"Wrote {out}: {int(seconds * FPS)} frames, {W}x{H} at {FPS} fps")


if __name__ == "__main__":
    main()
