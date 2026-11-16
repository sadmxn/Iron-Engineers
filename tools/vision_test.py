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
import numpy as np

from dataclasses import dataclass


@dataclass
class Params:
    """Marker detection settings. Roles: red tape = bar, white tape = rack, white dots = back."""
    min_area: int = 2         # px; a bright speck smaller than this is sensor noise
    max_area: int = 150       # px; a solid blob bigger than this is glare or a lamp, not a dot
    group_px: int = 15        # dots closer than this belong to the same marker
    min_dots: int = 1         # dots needed for a marker...
    min_group_area: int = 8   # ...and total px needed, so lone noise specks are dropped
    red_ratio: float = 1.5    # red: R at least this many times max(G, B)...
    red_margin: int = 40      # ...and at least this much brighter than max(G, B)
    dot_size: int = 25        # px; a white marker no wider than this is a dot (back), wider = tape (rack)
    clip: int = 250           # every channel above this = clipped to white, colour lost


@dataclass
class Marker:
    x: float
    y: float
    area: int                 # total px of its dots
    dots: int                 # number of dots grouped into it
    extent: float             # width of the group in px
    bgr: tuple                # mean colour of its pixels
    color: str                # "red" or "white"
    role: str                 # "bar", "rack" or "back"
    clipped: bool             # all channels saturated: colour cannot be trusted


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


def bright_image(frame):
    """Brightest colour channel per pixel, so red tape counts as bright as white tape."""
    return frame.max(axis=2) if frame.ndim == 3 else frame


def find_dots(frame, thresh, p=Params()):
    """Return ([(x, y, area, b, g, r), ...], mask) for small bright dots.

    Retroreflective tape is made of tiny prism cells, so at a short exposure each piece of
    tape shows up as a patch of separate dots. Blobs bigger than p.max_area (glare from the
    ring light on a shiny surface, room lights) are rejected.
    """
    bright = bright_image(frame)
    _, binary = cv2.threshold(bright, thresh, 255, cv2.THRESH_BINARY)
    n, labels, stats, centroids = cv2.connectedComponentsWithStats(binary, connectivity=8)
    areas = stats[:, cv2.CC_STAT_AREA]
    keep = (areas >= p.min_area) & (areas <= p.max_area)
    keep[0] = False                              # label 0 is the background
    mask = (keep[labels] * 255).astype(np.uint8)
    flat = labels.ravel()
    if frame.ndim == 3:                          # mean colour of each component
        sums = [np.bincount(flat, weights=frame[:, :, c].ravel(), minlength=n) for c in range(3)]
    else:
        g = np.bincount(flat, weights=frame.ravel(), minlength=n)
        sums = [g, g, g]
    dots = []
    for i in np.nonzero(keep)[0]:
        a = int(areas[i])
        dots.append((float(centroids[i, 0]), float(centroids[i, 1]), a,
                     sums[0][i] / a, sums[1][i] / a, sums[2][i] / a))
    return dots, mask


def classify(x, y, area, count, extent, b, g, r, p):
    """Label one marker: red = bar; white and small = back dot; white and large = rack tape."""
    other = max(b, g)
    clipped = min(b, g, r) >= p.clip
    red = (not clipped) and r >= p.red_ratio * other and r - other >= p.red_margin
    color = "red" if red else "white"
    role = "bar" if red else ("back" if extent <= p.dot_size else "rack")
    return Marker(x, y, area, count, extent, (b, g, r), color, role, clipped)


def group_dots(dots, shape, p=Params()):
    """Group dots closer than p.group_px into markers, each labelled with colour and role."""
    if not dots:
        return []
    canvas = np.zeros(shape[:2], np.uint8)
    radius = max(1, p.group_px // 2)
    for d in dots:                               # dots within group_px of each other overlap
        cv2.circle(canvas, (round(d[0]), round(d[1])), radius, 255, -1)
    _, labels = cv2.connectedComponents(canvas, connectivity=8)
    groups = {}
    for d in dots:
        groups.setdefault(int(labels[round(d[1]), round(d[0])]), []).append(d)
    markers = []
    for members in groups.values():
        total = sum(d[2] for d in members)
        if len(members) < p.min_dots or total < p.min_group_area:
            continue
        cx = sum(d[0] * d[2] for d in members) / total
        cy = sum(d[1] * d[2] for d in members) / total
        b, g, r = (sum(d[3 + c] * d[2] for d in members) / total for c in range(3))
        xs, ys = [d[0] for d in members], [d[1] for d in members]
        dot_w = 2 * (max(d[2] for d in members) / np.pi) ** 0.5
        extent = max(max(xs) - min(xs), max(ys) - min(ys)) + dot_w
        markers.append(classify(cx, cy, total, len(members), extent, b, g, r, p))
    return markers


def detect_markers(frame, thresh, p=Params()):
    """Return (markers, dots, mask) for one frame."""
    dots, mask = find_dots(frame, thresh, p)
    return group_dots(dots, frame.shape, p), dots, mask


def pick_bar(markers):
    """The bar is the biggest red marker."""
    reds = [m for m in markers if m.role == "bar"]
    return max(reds, key=lambda m: (m.dots, m.area)) if reds else None


def save_overlay(frame, blobs, bar, thresh):
    cv2.imwrite("raw.png", frame)
    overlay = frame.copy()
    colors = {"bar": (0, 0, 255), "rack": (255, 255, 255), "back": (0, 255, 255)}
    for m in blobs:
        cv2.circle(overlay, (round(m.x), round(m.y)), 8, colors[m.role], 2)
    if bar:
        p = (round(bar.x), round(bar.y))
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
        gray = bright_image(frame)
        blobs, _, _ = detect_markers(frame, thresh)
        bar = pick_bar(blobs)
        proc_sum += (time.monotonic() - t0) * 1000.0
        frames += 1
        window_frames += 1
        if bar:
            hits += 1
            window_hits += 1

        window_sec = time.monotonic() - window_start
        if window_sec >= 1.0:
            bar_text = f"({bar.x:.1f}, {bar.y:.1f}) dots={bar.dots}" if bar else "none"
            roles = {r: sum(m.role == r for m in blobs) for r in ("rack", "back")}
            print(f"fps={window_frames / window_sec:5.1f}  proc={proc_sum / window_frames:4.1f} ms"
                  f"  bar found in {100 * window_hits / window_frames:3.0f}% of frames"
                  f"  peak={int(gray.max()):3d}"
                  f"  last: markers={len(blobs):2d} bar={bar_text}"
                  f" rack={roles['rack']} back={roles['back']}")
            window_start = time.monotonic()
            window_frames = window_hits = 0
            proc_sum = 0.0

        # Save the first frame with a marker in it, once a live camera has had 1 s to settle.
        settled = not is_camera or time.monotonic() - start >= 1.0
        if not overlay_saved and bar and settled:
            save_overlay(frame, blobs, bar, thresh)
            overlay_saved = True

    if not overlay_saved and frame is not None:
        if hits == 0:
            print("No marker found; saving the last frame so you can see what the camera sees")
        save_overlay(frame, blobs, bar, thresh)

    elapsed = time.monotonic() - start
    print(f"Done: {frames} frames in {elapsed:.1f} s (average {frames / elapsed:.1f} fps), "
          f"bar (red marker) found in {100 * hits / max(frames, 1):.0f}% of frames")
    cap.release()


if __name__ == "__main__":
    main()
