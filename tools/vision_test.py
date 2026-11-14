#!/usr/bin/env python3
"""vision_test.py: capture frames, lock exposure, find bright markers, report FPS.

Usage: python3 vision_test.py [source] [threshold] [exposure_100us] [seconds] [format]
  source          /dev/video0 (default) or a recorded video file
  threshold       0-255 brightness cutoff for markers (default 200)
  exposure_100us  manual exposure in units of 100 us (default 20 = 2 ms)
  seconds         how long to run (default 10)
  format          YUYV (default) or MJPG; MJPG uses less USB bandwidth

Prints FPS, processing time and the bar marker once per second, and saves
raw.png and overlay.png after about 2 s so you can tune the threshold.
Same behaviour as vision_test.c; use whichever builds first.
"""
import subprocess
import sys
import time

import cv2


def lock_exposure(dev, exposure_100us):
    """Lock the webcam to a short manual exposure. Returns True on success."""
    # Control names changed between kernel versions, so try the new names, then the old ones.
    attempts = [
        ["auto_exposure=1", f"exposure_time_absolute={exposure_100us}"],
        ["exposure_auto=1", f"exposure_absolute={exposure_100us}"],
    ]
    for controls in attempts:
        cmd = ["v4l2-ctl", "-d", dev]
        for c in controls:
            cmd += ["-c", c]
        try:
            result = subprocess.run(cmd, capture_output=True, text=True)
        except FileNotFoundError:
            print("v4l2-ctl not found: sudo apt install v4l-utils", file=sys.stderr)
            return False
        if result.returncode == 0:
            # Optional extras; ignore failures on cameras that lack them.
            for extra in ["white_balance_automatic=0", "white_balance_temperature_auto=0",
                          "exposure_dynamic_framerate=0", "exposure_auto_priority=0"]:
                subprocess.run(["v4l2-ctl", "-d", dev, "-c", extra], capture_output=True)
            print("Exposure locked with:", " ".join(controls))
            return True
    print("Could not lock exposure. Available controls:", file=sys.stderr)
    subprocess.run(["v4l2-ctl", "-d", dev, "-l"])
    return False


def find_markers(gray, thresh, min_area=10, max_area=5000):
    """Return [(x, y, area), ...] for bright spots in a grayscale frame."""
    _, binary = cv2.threshold(gray, thresh, 255, cv2.THRESH_BINARY)
    n, _, stats, centroids = cv2.connectedComponentsWithStats(binary, connectivity=8)
    blobs = []
    for i in range(1, n):                       # label 0 is the background
        area = int(stats[i, cv2.CC_STAT_AREA])
        if min_area <= area <= max_area:        # drop noise and big reflections
            blobs.append((float(centroids[i, 0]), float(centroids[i, 1]), area))
    return blobs


def save_overlay(frame, blobs, bar, thresh):
    cv2.imwrite("raw.png", frame)
    overlay = frame.copy()
    for x, y, _ in blobs:
        cv2.circle(overlay, (round(x), round(y)), 8, (0, 255, 0), 2)
    if bar:
        p = (round(bar[0]), round(bar[1]))
        cv2.circle(overlay, p, 14, (0, 0, 255), 2)
        cv2.putText(overlay, "bar", (p[0] + 16, p[1]), cv2.FONT_HERSHEY_SIMPLEX, 0.6,
                    (0, 0, 255), 2)
    cv2.putText(overlay, f"threshold {thresh}, {len(blobs)} markers", (10, 25),
                cv2.FONT_HERSHEY_SIMPLEX, 0.6, (255, 255, 255), 2)
    cv2.imwrite("overlay.png", overlay)
    print("Saved raw.png and overlay.png")


def main():
    source = sys.argv[1] if len(sys.argv) > 1 else "/dev/video0"
    thresh = int(sys.argv[2]) if len(sys.argv) > 2 else 200
    exposure = int(sys.argv[3]) if len(sys.argv) > 3 else 20
    seconds = float(sys.argv[4]) if len(sys.argv) > 4 else 10
    pixfmt = sys.argv[5].upper() if len(sys.argv) > 5 else "YUYV"
    is_camera = source.startswith("/dev/video")

    if is_camera:
        cap = cv2.VideoCapture(source, cv2.CAP_V4L2)
        cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*pixfmt))
        cap.set(cv2.CAP_PROP_FRAME_WIDTH, 640)
        cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 480)
        cap.set(cv2.CAP_PROP_FPS, 30)
    else:
        cap = cv2.VideoCapture(source)
    if not cap.isOpened():
        sys.exit(f"Cannot open {source}")

    fourcc = int(cap.get(cv2.CAP_PROP_FOURCC))
    fmt = "".join(chr((fourcc >> (8 * i)) & 0xFF) for i in range(4))
    print(f"Opened {source}: {cap.get(cv2.CAP_PROP_FRAME_WIDTH):.0f}x"
          f"{cap.get(cv2.CAP_PROP_FRAME_HEIGHT):.0f}, format {fmt}, "
          f"{cap.get(cv2.CAP_PROP_FPS):.0f} fps reported")

    if is_camera and not lock_exposure(source, exposure):
        print("Warning: exposure not locked; markers may not stand out", file=sys.stderr)

    start = window_start = time.monotonic()
    frames = window_frames = 0
    hits = window_hits = 0                      # frames where at least one marker was found
    proc_sum = 0.0
    frame, blobs, bar = None, [], None
    overlay_saved = False

    while time.monotonic() - start < seconds:
        ok, img = cap.read()
        if not ok or img is None:
            if not is_camera:
                break                           # end of the video file
            print(f"no frame from camera ({time.monotonic() - start:.0f} s in)")
            continue
        frame = img

        t0 = time.monotonic()
        gray = frame if frame.ndim == 2 else cv2.cvtColor(frame, cv2.COLOR_BGR2GRAY)
        blobs = find_markers(gray, thresh)
        # For now the bar marker is the largest bright spot; real identification comes later.
        bar = max(blobs, key=lambda b: b[2]) if blobs else None
        proc_sum += (time.monotonic() - t0) * 1000.0
        frames += 1
        window_frames += 1
        if blobs:
            hits += 1
            window_hits += 1

        window_sec = time.monotonic() - window_start
        if window_sec >= 1.0:
            bar_text = f"({bar[0]:.1f}, {bar[1]:.1f}) area={bar[2]}" if bar else "none"
            print(f"fps={window_frames / window_sec:5.1f}  proc={proc_sum / window_frames:4.1f} ms"
                  f"  found in {100 * window_hits / window_frames:3.0f}% of frames"
                  f"  peak={int(gray.max()):3d}"
                  f"  last: markers={len(blobs):2d} bar={bar_text}")
            window_start = time.monotonic()
            window_frames = window_hits = 0
            proc_sum = 0.0

        # Save the first frame with a marker in it, once a live camera has had 1 s to settle.
        settled = not is_camera or time.monotonic() - start >= 1.0
        if not overlay_saved and blobs and settled:
            save_overlay(frame, blobs, bar, thresh)
            overlay_saved = True

    if not overlay_saved and frame is not None:
        if hits == 0:
            print("No marker found; saving the last frame so you can see what the camera sees")
        save_overlay(frame, blobs, bar, thresh)

    elapsed = time.monotonic() - start
    print(f"Done: {frames} frames in {elapsed:.1f} s (average {frames / elapsed:.1f} fps), "
          f"marker found in {100 * hits / max(frames, 1):.0f}% of frames")
    cap.release()


if __name__ == "__main__":
    main()
