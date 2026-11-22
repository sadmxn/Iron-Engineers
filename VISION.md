# Vision module (owner: Sadman)

Tracks retroreflective markers with a USB webcam and reports where the bar is (above the
rack, mid, or below the chest). The live tuning tool also draws the lifter's back as a
skeleton and measures the arch.

## Markers

| Marker | Role | How it is recognised |
|---|---|---|
| Red reflective tape | **Bar** (on the barbell end) | Colour: red |
| White reflective tape | **Rack** (on the uprights, fixed reference) | White, wider than `dot-size` |
| White reflective dots | **Back** joints (down the side of the back) | White, narrower than `dot-size` |

Retroreflective tape is made of tiny prism cells, so at a short exposure each piece shows up
as a patch of small dots. The code finds those dots, ignores large solid blobs (glare from the
ring light, lamps), and groups dots that sit close together into one marker per piece.

## Files

| File | What it is |
|---|---|
| `hal/include/hal/camera.h`, `hal/src/camera.cpp` | Camera HAL: OpenCV V4L2 capture, manual exposure via V4L2 ioctls |
| `app/include/vision.h`, `app/src/vision.cpp` | Vision module: own thread, marker detection, zones, overlay PNG |
| `tools/vision_test.c` | C test program for the module (runs on the Beagle) |
| `tools/vision_live.py` | Live view with tracking drawn on top; used to tune everything |
| `tools/vision_test.py` | Shared Python detection code (used by `vision_live.py`) + a headless test |
| `tools/make_test_clip.py` | Makes a synthetic marker video for testing without a camera |
| `build-opencv-arm64.sh`, `aarch64-toolchain.cmake` | Builds the static OpenCV used for ARM builds |

## Hardware setup

- **Webcam:** UGREEN 2K, used at 640x480 YUYV.
- **Ring light:** the camera lens must sit in the centre of the ring. Retroreflective tape only
  shines back toward the light source; with the light beside the camera the tape looks like
  plain white tape. Power the ring light from its own USB charger, not the Beagle.
- **Exposure:** short (about 1-3 ms) so only the markers stay bright. If a marker shows
  `CLIP` in the live view its colour is saturated and cannot be read; lower the exposure.

## One-time setup

**Debian VM**

    sudo apt install -y python3-opencv v4l-utils      # live view and camera tools
    bash build-opencv-arm64.sh                         # static OpenCV for the board (15-30 min)

**VM webcam:** VMware **VM > Settings > USB Controller > USB 3.1/3.2** (on USB 2.0 the webcam
times out or sends corrupt frames), then **VM > Removable Devices > UGREEN Camera > Connect**.

## Tuning on the VM: `vision_live.py`

    python3 tools/vision_live.py /dev/video0 205 21 --red-ratio 2.0

Arguments: `device threshold exposure`; exposure is in 100 us units (21 = 2.1 ms).
Check the device with `v4l2-ctl --list-devices`.

| Key / mouse | Action |
|---|---|
| Left-click / right-click | Place the rack line / chest line at that height |
| `1` / `2`, `3` / `4` | Rack line up / down, chest line up / down (5 px) |
| `+` / `-` | Threshold up / down |
| `]` / `[` | Exposure up / down |
| `k` / `j` | Grouping distance up / down (one marker per piece of tape) |
| `.` / `,` | Dot size up / down (white markers up to this wide are back dots, wider are rack tape) |
| `r` / `e` | Red ratio up / down (how much redder than green/blue red tape must be) |
| `i` | Show each marker's colour ratio (R/GB) and width, for tuning the two values above |
| `m` | Mask view: the dots the detector keeps |
| `p` | Spine lines on/off |
| `f` | Fullscreen; the window can also be resized by dragging |
| `s` | Save a snapshot PNG |
| `q` | Quit and print the current settings as a reusable command |

The top bar shows the settings, then `bar` (and its zone), the number of `rack` and `back`
markers, and the `arch` (bend angle and depth in px; needs 3+ back dots).

**Tuning order**

1. Exposure (`]`/`[`) and threshold (`+`/`-`): markers bright, room dark; check with `m`.
2. Grouping (`k`/`j`): each piece of tape counts as exactly one marker.
3. Press `i`, then set red ratio (`r`/`e`) between the red tape's R/GB and the white markers',
   and dot size (`.`/`,`) between the back dots' width and the rack tape's width.
4. Lines: rack bar on the uprights and left-click the red tape (rack line); do one slow rep and
   right-click the red tape at the bottom (chest line). Keep the rack line above the chest line.
5. Press `q` and keep the printed command.

On the Beagle you do not need this tool: the vision module serves its own live feed (below).

## Running on the BeagleY-AI: `vision_test`

The normal build (see README) also builds `vision_test` and copies it to
`~/ensc351/public/myApps/`. Find the webcam on the board first; use the lowest `videoN`
named UGREEN (`video0` is the board's video codec):

    for d in /sys/class/video4linux/video*; do echo "$d: $(cat $d/name)"; done
    cd /mnt/remote/myApps && ./vision_test /dev/video1 205 21 0 150 220 2.0

Arguments: `device threshold exposure seconds rackY chestY redRatio` (use the values from
`vision_live.py`; `seconds` 0 = run until Ctrl+C). Once a second it prints fps, processing time,
the bar position and zone, the number of rack and back markers and the arch, and it saves
`overlay.png` (with the back skeleton) about 3 s in.

**Live feed and tuning on the Beagle:** while the vision module runs (in `vision_test` or in
`bench_analyzer`), it streams the annotated camera view to **`http://192.168.7.2:8080`** - open
it in the VM's browser. It shows the markers, the bar and its zone, the back skeleton and the
arch, and it has the **same controls as `vision_live.py`**: the same keys (`+`/`-`, `]`/`[`,
`k`/`j`, `.`/`,`, `r`/`e`, `1`-`4`, `m`, `p`, `i`, `s`, `f`), buttons for every setting,
left-click for the rack line and right-click for the chest line. Exposure changes go straight to
the camera.

**Save settings** (button or `w`) writes everything to `vision.conf` next to the program. The
module loads that file on every start (`vision_test` and `bench_analyzer` alike), so tuned
values are used automatically and override the command line. Delete `vision.conf` to go back
to the command-line values. Snapshots (`s`) are saved next to the program as `snapshot_*.png`.

The feed only costs CPU while a browser is watching, and the other modules keep reading the
same data through `vision_getLatest()`. `streamPort` in `VisionConfig` changes the port
(-1 = off); `settingsFile` changes the settings file name ("" = none). Measured on the board with the earlier grayscale version: 29 fps (the camera's
maximum), about 2.7 ms of processing per frame.

## Using the module from C

```c
#include "vision.h"

VisionConfig cfg = {
    .source = "/dev/video1", .width = 640, .height = 480, .fps = 30,
    .exposure100us = 21, .threshold = 205,
    .redRatio = 2.0f,                // values from vision_live.py; fields left at 0 use defaults
    .groupPx = 15, .dotSizePx = 25,  // (see vision.h for every field and its default)
};
if (vision_init(&cfg) != 0) { /* camera not found */ }
vision_setZones(150.0f, 220.0f);     // rack line y, chest line y (pixels)

VisionState vs;
vision_getLatest(&vs);               // thread-safe copy of the newest result
if (vs.cameraOk && vs.barValid && vs.barZone == ZONE_BELOW_CHEST) { /* bar at the chest */ }
if (vs.archValid && vs.archDeg < 10.0f) { /* back is nearly flat: posture warning */ }

vision_cleanup();                    // at shutdown
```

| Function | Purpose |
|---|---|
| `vision_init(&cfg)` | Opens the camera, locks exposure, starts the vision thread and the live feed (port 8080); 0 on success |
| `vision_getLatest(&vs)` | Copies the newest `VisionState`: markers (with role), bar position and zone, `rackCount`, `backCount`, `archValid`/`archDeg`/`archDepthPx`, fps, `cameraOk` |
| `vision_setZones(rackY, chestY)` | Sets the zone lines; until then `barZone` is `ZONE_UNKNOWN` |
| `vision_setThreshold(t)` | Changes the brightness threshold while running |
| `vision_requestOverlay("x.png")` | Saves the next frame with markers and zones drawn on it |
| `vision_cleanup()` | Stops the thread and releases the camera |

`cameraOk` goes false if no frames arrive for about 1 s.

## Status

| Feature | Live view (`vision_live.py`) | C++ module (`vision.cpp`, Beagle) |
|---|---|---|
| Dot detection, glare rejection, grouping | Done | Done |
| Rack / chest zones for the bar | Done | Done |
| Colour roles (red bar, white rack, white back dots) | Done | Done |
| Back skeleton and arch angle | Done | Done (`archDeg`, `archDepthPx`; skeleton in `overlay.png`) |
| Live feed | Window on the VM | Browser at `http://192.168.7.2:8080`, always on while running |
| Live tuning | Keys in the window | Same keys + buttons in the browser; saved to `vision.conf` |
| Posture warning (arch below a threshold) | - | Next: threshold to be set from measured good vs flat arch |

## Troubleshooting

| Problem | Fix |
|---|---|
| `select() timeout` or corrupt frames in the VM | Set the VM's USB controller to USB 3.1/3.2 |
| Markers not found | Ring light around the lens; lower the threshold or raise the exposure; check with `m` |
| One piece of tape counted as several markers | Raise the grouping distance (`k`) |
| Red tape not recognised as the bar | Press `i`, lower the red ratio (`e`) below its R/GB value; lower exposure if it shows `CLIP` |
| `cannot open /dev/videoN` | Wrong device number; list them with `v4l2-ctl --list-devices` |
| `/mnt/hgfs` empty in the VM | `sudo vmhgfs-fuse .host:/ /mnt/hgfs -o allow_other` |

## Code attribution

The vision code (`hal/src/camera.cpp`, `app/src/vision.cpp`, their headers, the files in
`tools/` listed above, `build-opencv-arm64.sh`, `aarch64-toolchain.cmake`) was written with AI
assistance (Claude), then reviewed, tested on the BeagleY-AI and integrated by Sadman.
