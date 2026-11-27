// vision.h - back arch from retroreflective dots, seen by a USB webcam from the side.
// Runs its own low-priority thread; other modules read the newest result with
// vision_getLatest(). Implemented in C++ behind a plain C interface.
//
// Scope: the arch only. The bar is tracked by the ToF sensor and the accelerometer, so the
// camera no longer looks for the bar or the rack and never reports a bar zone.
//
// Markers: three or more white retroreflective dots down the lifter's side (shoulder, the
// highest point of the lower back, hip), lit by the ring light around the lens. At a short
// exposure they are the only bright things in the picture. The module finds them in the
// brightness channel the webcam already sends (no colour conversion), orders them along the
// body and measures how far the back is bent at its most raised dot.
#ifndef VISION_H
#define VISION_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VISION_MAX_MARKERS 16  // markers = pieces of tape, not the tiny dots a piece is made of

// One piece of retroreflective tape. At short exposures tape shows up as a patch of tiny
// dots; nearby dots are grouped into one marker.
typedef struct {
    float x, y;           // centre in pixels (y grows downward)
    int area;             // bright pixels in it
    int dots;             // number of dots grouped into this marker
    float width;          // size of the marker in pixels
    bool isBack;          // true: the size of a back dot. false: ignored (wider than dotSizePx:
                          // tape, leftover glare)
} VisionMarker;

typedef struct {
    int64_t timestampMs;  // CLOCK_MONOTONIC time the frame was captured
    int markerCount;
    VisionMarker markers[VISION_MAX_MARKERS];  // the back joints first, in order along the body
    int backCount;        // dots of back-joint size seen in this frame
    int jointCount;       // how many of them (the first in markers[]) the arch was measured on in
                          // this frame; 0 = no measurement (a joint hidden, or fewer than 3 dots)
    bool archValid;       // true while at least 3 back joints are (or were, up to 1 s ago) visible
    float archDeg;        // bend of the back at its most raised joint, 0 = flat. Median of the
                          // last few frames, so one bad frame cannot trip a warning.
    float archDepthPx;    // how far that joint sits above the line joining the two end joints
    bool tooBright;       // too many bright areas to analyse: lower the exposure or raise the threshold
    float fps;            // frames processed per second (updated once a second)
    float procMs;         // average processing time per frame
    float cpuPercent;     // CPU time the vision thread uses, in % of one core
    bool cameraOk;        // false if frames stopped arriving
} VisionState;

// Fields left at 0 use the default shown in brackets.
typedef struct {
    const char* source;   // "/dev/video1" (or a /dev/v4l/by-id/ name); "sim" = built-in moving
                          // test picture, no camera needed
    int width, height;    // [640 x 480]
    int fps;              // [30]
    int exposure100us;    // e.g. 21 = 2.1 ms; <= 0 leaves auto exposure
    int threshold;        // 0-255 brightness cutoff [205]
    int minArea, maxArea; // size of ONE dot in pixels [2, 150]; bigger blobs (glare) are ignored
    int groupPx;          // dots closer than this form one marker [15]
    int minDots;          // a marker needs at least this many dots [1]
    int dotSizePx;        // markers up to this wide are back joints, wider ones are ignored [25]
    int streamPort;       // live feed for a web browser at http://<board-ip>:<port> [8080];
                          // -1 turns it off. It costs nothing while no browser is connected.
    const char* settingsFile; // tuned settings saved from the live feed page and loaded at
                          // start, overriding the values above ["vision.conf" in the folder of
                          // the running program]; "" = none
} VisionConfig;

// Open the camera and start the vision thread (and the live feed). Returns 0 on success.
// The live feed page has the tuning controls (threshold, exposure, grouping, dot size, search
// window) and can save them to settingsFile, so the next start uses the tuned values.
int vision_init(const VisionConfig* config);

// Thread-safe copy of the newest result.
void vision_getLatest(VisionState* out);

// Change the brightness threshold while running (for tuning).
void vision_setThreshold(int threshold);

// Save the next processed frame with the markers and the back skeleton drawn on it (PNG).
void vision_requestOverlay(const char* path);

void vision_cleanup(void);

#ifdef __cplusplus
}
#endif

#endif
