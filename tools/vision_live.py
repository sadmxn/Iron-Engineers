#!/usr/bin/env python3
"""vision_live.py: live camera view with colour-coded marker tracking drawn on top.

Marker roles (decided by colour and size):
  red tape    -> bar   (red circle, with its zone)
  white tape  -> rack  (white box; a fixed reference)
  white dots  -> back  (red joints joined by yellow lines, with the arch angle)

Two modes:
  window (default)  opens a live window; for the VM with the webcam attached
  --http PORT       streams to a web browser; for the BeagleY-AI (no screen)

Usage:
  python3 vision_live.py [source] [threshold] [exposure_100us] [--rack Y] [--chest Y] [options]
Examples:
  python3 vision_live.py /dev/video0 180 11 --rack 150 --chest 220              (VM window)
  python3 vision_live.py /dev/video1 180 11 --rack 150 --chest 220 --http 8080  (Beagle)

Window keys:
  q quit            +/- threshold        ]/[ exposure        k/j group distance
  ./, dot size      r/e red ratio        m mask view         p spine lines on/off
  1/2 rack line up/down   3/4 chest line up/down   (5 px per press)
Mouse: left-click places the rack line, right-click places the chest line.
On quit, the --rack/--chest values are printed so you can reuse them.
  i colour info     f fullscreen         s save snapshot
The window opens at 1.5x the camera size (--scale to change) and can be resized by dragging.
Tuning: "dot size" splits white markers into dots (back) and tape (rack); "red ratio" is how
much redder than green/blue a marker must be to count as red tape. Press i to see each
marker's R/G/B ratio and width, then set the two values between what you see.
If a marker shows CLIP, its pixels are saturated white and its colour cannot be read:
lower the exposure.
"""
import argparse
import http.server
import math
import socketserver
import sys
import threading
import time
from dataclasses import replace

import cv2

from vision_test import Params, bright_image, detect_markers, lock_exposure, pick_bar

ZONE_COLORS = {"above rack": (255, 200, 0), "mid": (200, 200, 200), "below chest": (0, 200, 255)}


def zone_for(y, rack, chest):
    if rack is None or chest is None:
        return "no zones"
    if y < rack:
        return "above rack"
    if y > chest:
        return "below chest"
    return "mid"


def order_spine(points):
    """Order back points along the body (lying on the bench: left to right)."""
    xs, ys = [p[0] for p in points], [p[1] for p in points]
    along_x = (max(xs) - min(xs)) >= (max(ys) - min(ys))
    return sorted(points, key=lambda p: p[0] if along_x else p[1])


def arch_of(joints):
    """Arch of an ordered spine: (bend angle in degrees, depth in px, index of the apex joint).

    Depth = how far the most curved joint sits from the straight line joining the two end
    joints. Bend = 180 minus the angle at that joint between the two ends (0 = flat back).
    """
    if len(joints) < 3:
        return None
    (x0, y0), (x1, y1) = joints[0], joints[-1]
    length = math.hypot(x1 - x0, y1 - y0) or 1.0
    depths = [abs((x1 - x0) * (y0 - y) - (x0 - x) * (y1 - y0)) / length for x, y in joints[1:-1]]
    k = 1 + depths.index(max(depths))
    ax, ay = joints[k]
    a = math.atan2(y0 - ay, x0 - ax)
    b = math.atan2(y1 - ay, x1 - ax)
    angle = abs(math.degrees(a - b)) % 360
    angle = min(angle, 360 - angle)
    return 180.0 - angle, max(depths), k


def draw_spine(out, joints):
    """OpenPose-style back: yellow bones between red joints, plus the arch readout."""
    for (xa, ya), (xb, yb) in zip(joints, joints[1:]):
        cv2.line(out, (round(xa), round(ya)), (round(xb), round(yb)), (0, 255, 255), 3, cv2.LINE_AA)
    for x, y in joints:
        cv2.circle(out, (round(x), round(y)), 7, (0, 0, 255), -1, cv2.LINE_AA)
    arch = arch_of(joints)
    if arch:
        bend, depth, k = arch
        x, y = joints[k]
        cv2.putText(out, f"arch {bend:.0f} deg, {depth:.0f} px", (round(x) + 12, round(y) + 26),
                    cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 255), 2)
    return arch


def annotate(frame, thresh, exposure, fps, rack, chest, p, show_mask=False, spine=True,
             info=False):
    """Detect and classify markers, then draw them onto a copy of the frame (or the mask)."""
    markers, dots, mask = detect_markers(frame, thresh, p)
    bar = pick_bar(markers)
    if show_mask:
        out = cv2.cvtColor(mask, cv2.COLOR_GRAY2BGR)
    else:
        out = frame.copy() if frame.ndim == 3 else cv2.cvtColor(frame, cv2.COLOR_GRAY2BGR)
    w = out.shape[1]
    if rack is not None:
        cv2.line(out, (0, rack), (w, rack), (255, 200, 0), 2)
        cv2.putText(out, "rack line", (5, rack - 5), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (255, 200, 0), 1)
    if chest is not None:
        cv2.line(out, (0, chest), (w, chest), (0, 200, 255), 2)
        cv2.putText(out, "chest line", (5, chest - 5), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (0, 200, 255), 1)
    for d in dots:                                             # every accepted dot
        cv2.circle(out, (round(d[0]), round(d[1])), 2, (0, 255, 0), 1)

    back = [m for m in markers if m.role == "back"]
    racks = [m for m in markers if m.role == "rack"]
    clipped = [m for m in markers if m.clipped]

    for m in racks:                                            # white tape: rack
        x, y, h = round(m.x), round(m.y), max(10, round(m.extent / 2) + 4)
        cv2.rectangle(out, (x - h, y - h), (x + h, y + h), (255, 255, 255), 2)
        cv2.putText(out, "rack", (x + h + 4, y), cv2.FONT_HERSHEY_SIMPLEX, 0.5, (255, 255, 255), 1)

    arch = None
    if back:                                                   # white dots: back
        joints = order_spine([(m.x, m.y) for m in back])
        if spine:
            arch = draw_spine(out, joints)
        else:
            for x, y in joints:
                cv2.circle(out, (round(x), round(y)), 6, (0, 255, 255), 1)

    zone = "none"
    for m in markers:                                          # other red markers (not the bar)
        if m.role == "bar" and m is not bar:
            cv2.circle(out, (round(m.x), round(m.y)), 10, (0, 0, 180), 1)
    if bar:                                                    # red tape: bar
        pt = (round(bar.x), round(bar.y))
        zone = zone_for(bar.y, rack, chest)
        cv2.circle(out, pt, 16, (0, 0, 255), 3)
        cv2.putText(out, f"BAR {zone}", (pt[0] + 20, pt[1] + 6), cv2.FONT_HERSHEY_SIMPLEX, 0.6,
                    ZONE_COLORS.get(zone, (0, 0, 255)), 2)

    for m in clipped:                                          # colour unreadable
        x, y = round(m.x), round(m.y)
        cv2.rectangle(out, (x - 14, y - 14), (x + 14, y + 14), (255, 0, 255), 1)
        cv2.putText(out, "CLIP", (x - 14, y - 18), cv2.FONT_HERSHEY_SIMPLEX, 0.4, (255, 0, 255), 1)

    if info:                                                   # per-marker colour and size
        for m in markers:
            b, g, r = m.bgr
            ratio = r / max(1.0, max(b, g))
            cv2.putText(out, f"R/GB {ratio:.2f} w{m.extent:.0f}", (round(m.x) - 30, round(m.y) + 30),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.4, (255, 255, 255), 1)

    lines = (f"  rack {rack} chest {chest}" if rack is not None and chest is not None
             else "  click: L=rack R=chest")
    line1 = (f"{fps:4.1f} fps  thr {thresh}  exp {exposure}  group {p.group_px}  "
             f"dot<= {p.dot_size}px  red>= {p.red_ratio:.1f}x" + lines + ("  [MASK]" if show_mask else ""))
    line2 = (f"bar: {'yes ' + zone if bar else 'NOT FOUND'}   rack: {len(racks)}   back: {len(back)}   "
             + (f"arch {arch[0]:.0f} deg / {arch[1]:.0f} px" if arch else
                ("arch: need 3+ back dots" if spine else ""))
             + (f"   CLIPPED x{len(clipped)}: lower exposure" if clipped else ""))
    cv2.rectangle(out, (0, 0), (w, 46), (0, 0, 0), -1)
    cv2.putText(out, line1, (8, 18), cv2.FONT_HERSHEY_SIMPLEX, 0.48, (255, 255, 255), 1)
    cv2.putText(out, line2, (8, 38), cv2.FONT_HERSHEY_SIMPLEX, 0.48,
                (0, 255, 255) if bar else (0, 128, 255), 1)
    return out


class Camera:
    """Grabs frames and keeps the newest annotated image (and JPEG for the web stream)."""

    def __init__(self, args):
        self.args = args
        self.is_camera = args.source.startswith("/dev/video")
        if self.is_camera:
            self.cap = cv2.VideoCapture(args.source, cv2.CAP_V4L2)
            self.cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*args.fmt))
            self.cap.set(cv2.CAP_PROP_FRAME_WIDTH, 640)
            self.cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 480)
            self.cap.set(cv2.CAP_PROP_FPS, 30)
        else:
            self.cap = cv2.VideoCapture(args.source)
        if not self.cap.isOpened():
            sys.exit(f"Cannot open {args.source}")
        if self.is_camera and args.exposure > 0:
            lock_exposure(args.source, args.exposure)
        self.thresh, self.exposure = args.threshold, args.exposure
        self.p = Params(group_px=args.group, min_dots=args.min_dots, max_area=args.max_dot,
                        dot_size=args.dot_size, red_ratio=args.red_ratio)
        self.show_mask, self.spine, self.info = False, True, False
        self.rack, self.chest = args.rack, args.chest     # movable from the window
        self.lock = threading.Lock()
        self.image, self.jpeg = None, None
        self.running = True
        self.fps, self._n, self._t0 = 0.0, 0, time.monotonic()

    def set_exposure(self, value):
        self.exposure = max(1, value)
        if self.is_camera:
            lock_exposure(self.args.source, self.exposure)

    def step(self):
        ok, frame = self.cap.read()
        if not ok or frame is None:
            if not self.is_camera:                      # loop video files
                self.cap.set(cv2.CAP_PROP_POS_FRAMES, 0)
            return False
        self._n += 1
        dt = time.monotonic() - self._t0
        if dt >= 1.0:
            self.fps, self._n, self._t0 = self._n / dt, 0, time.monotonic()
        img = annotate(frame, self.thresh, self.exposure, self.fps, self.rack,
                       self.chest, self.p, self.show_mask, self.spine, self.info)
        with self.lock:
            self.image = img
        if not self.is_camera:
            time.sleep(1 / 30)                          # replay files at about real speed
        return True

    def run_jpeg_loop(self):
        while self.running:
            if self.step():
                with self.lock:
                    ok, buf = cv2.imencode(".jpg", self.image, [cv2.IMWRITE_JPEG_QUALITY, 70])
                    if ok:
                        self.jpeg = buf.tobytes()


def run_window(cam, scale=1.5):
    print("Keys: q quit, +/- threshold, ]/[ exposure, k/j group, ./, dot size, r/e red ratio, "
          "m mask, p spine, i colour info, f fullscreen, s snapshot,\n"
          "      1/2 rack line up/down, 3/4 chest line up/down; "
          "mouse: left-click = rack line, right-click = chest line")
    # Resizable window: starts at `scale` times the camera size; drag its edges to resize.
    cv2.namedWindow("vision_live", cv2.WINDOW_NORMAL | cv2.WINDOW_KEEPRATIO)

    def on_mouse(event, x, y, flags, param):
        # y is in camera pixels even when the window is scaled
        if event == cv2.EVENT_LBUTTONDOWN:
            cam.rack = max(0, min(479, y))
        elif event == cv2.EVENT_RBUTTONDOWN:
            cam.chest = max(0, min(479, y))
    cv2.setMouseCallback("vision_live", on_mouse)
    sized, fullscreen = False, False
    while True:
        cam.step()
        with cam.lock:
            img = cam.image
        if img is not None:
            cv2.imshow("vision_live", img)
            if not sized:
                h, w = img.shape[:2]
                cv2.resizeWindow("vision_live", int(w * scale), int(h * scale))
                sized = True
        key = cv2.waitKey(1) & 0xFF
        p = cam.p
        if key == ord("q"):
            break
        if key == ord("f"):
            fullscreen = not fullscreen
            cv2.setWindowProperty("vision_live", cv2.WND_PROP_FULLSCREEN,
                                  cv2.WINDOW_FULLSCREEN if fullscreen else cv2.WINDOW_NORMAL)
        if key in (ord("1"), ord("2")):          # rack line up / down
            base = cam.rack if cam.rack is not None else 150
            cam.rack = max(0, min(479, base + (-5 if key == ord("1") else 5)))
        elif key in (ord("3"), ord("4")):        # chest line up / down
            base = cam.chest if cam.chest is not None else 220
            cam.chest = max(0, min(479, base + (-5 if key == ord("3") else 5)))
        elif key in (ord("+"), ord("=")):
            cam.thresh = min(255, cam.thresh + 10)
        elif key in (ord("-"), ord("_")):
            cam.thresh = max(0, cam.thresh - 10)
        elif key == ord("]"):
            cam.set_exposure(cam.exposure + 10)
        elif key == ord("["):
            cam.set_exposure(cam.exposure - 10)
        elif key == ord("k"):
            cam.p = replace(p, group_px=min(80, p.group_px + 2))
        elif key == ord("j"):
            cam.p = replace(p, group_px=max(2, p.group_px - 2))
        elif key == ord("."):
            cam.p = replace(p, dot_size=min(200, p.dot_size + 5))
        elif key == ord(","):
            cam.p = replace(p, dot_size=max(5, p.dot_size - 5))
        elif key == ord("r"):
            cam.p = replace(p, red_ratio=round(min(5.0, p.red_ratio + 0.1), 1))
        elif key == ord("e"):
            cam.p = replace(p, red_ratio=round(max(1.0, p.red_ratio - 0.1), 1))
        elif key == ord("m"):
            cam.show_mask = not cam.show_mask
        elif key == ord("p"):
            cam.spine = not cam.spine
        elif key == ord("i"):
            cam.info = not cam.info
        elif key == ord("s") and img is not None:
            name = f"snapshot_{int(time.time())}.png"
            cv2.imwrite(name, img)
            print("saved", name)
    cv2.destroyAllWindows()
    p = cam.p
    print("Settings to reuse:\n  python3 tools/vision_live.py "
          f"{cam.args.source} {cam.thresh} {cam.exposure}"
          + (f" --rack {cam.rack}" if cam.rack is not None else "")
          + (f" --chest {cam.chest}" if cam.chest is not None else "")
          + f" --group {p.group_px} --dot-size {p.dot_size} --red-ratio {p.red_ratio}")


PAGE = b"""<!doctype html><html><head><meta charset="utf-8"><title>vision_live</title>
<style>body{margin:0;background:#111;color:#ddd;font:14px sans-serif;text-align:center}
img{max-width:100%;margin-top:8px}</style></head>
<body><img src="/stream" alt="live camera"><p>vision_live: refresh if the picture stops</p></body></html>"""


def run_http(cam, port):
    threading.Thread(target=cam.run_jpeg_loop, daemon=True).start()

    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def do_GET(self):
            if self.path == "/":
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.end_headers()
                self.wfile.write(PAGE)
                return
            if self.path != "/stream":
                self.send_error(404)
                return
            self.send_response(200)
            self.send_header("Content-Type", "multipart/x-mixed-replace; boundary=frame")
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            try:
                while True:
                    jpeg = cam.jpeg
                    if jpeg:
                        self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                                         + str(len(jpeg)).encode() + b"\r\n\r\n" + jpeg + b"\r\n")
                    time.sleep(1 / 15)              # 15 fps to the browser is plenty for aiming
            except (BrokenPipeError, ConnectionResetError):
                pass

    class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
        daemon_threads = True
        allow_reuse_address = True

    srv = Server(("0.0.0.0", port), Handler)
    print(f"Streaming on port {port}: open http://<board-ip>:{port} (Ctrl+C to stop)")
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        cam.running = False
        srv.server_close()


def main():
    d = Params()
    ap = argparse.ArgumentParser(description="Live camera view with colour-coded marker tracking")
    ap.add_argument("source", nargs="?", default="/dev/video0")
    ap.add_argument("threshold", nargs="?", type=int, default=180)
    ap.add_argument("exposure", nargs="?", type=int, default=11,
                    help="manual exposure in 100 us units; 0 leaves auto exposure")
    ap.add_argument("--rack", type=int, help="rack line y in pixels")
    ap.add_argument("--chest", type=int, help="chest line y in pixels")
    ap.add_argument("--http", type=int, metavar="PORT", help="stream to a browser instead of a window")
    ap.add_argument("--fmt", default="YUYV", help="YUYV (default) or MJPG")
    ap.add_argument("--group", type=int, default=d.group_px,
                    help=f"dots closer than this many px form one marker (default {d.group_px})")
    ap.add_argument("--min-dots", type=int, default=d.min_dots,
                    help=f"dots needed for a marker (default {d.min_dots})")
    ap.add_argument("--max-dot", type=int, default=d.max_area,
                    help=f"largest dot in px; bigger blobs (glare) are ignored (default {d.max_area})")
    ap.add_argument("--dot-size", type=int, default=d.dot_size,
                    help=f"white markers up to this wide are back dots, wider are rack tape "
                         f"(default {d.dot_size})")
    ap.add_argument("--red-ratio", type=float, default=d.red_ratio,
                    help=f"how many times redder than green/blue red tape must be (default {d.red_ratio})")
    ap.add_argument("--scale", type=float, default=1.5,
                    help="window size as a multiple of the camera size (default 1.5)")
    args = ap.parse_args()
    args.fmt = args.fmt.upper()

    cam = Camera(args)
    try:
        if args.http:
            run_http(cam, args.http)
        else:
            run_window(cam, args.scale)
    finally:
        cam.cap.release()


if __name__ == "__main__":
    main()
