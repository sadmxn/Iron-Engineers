// vision.h - colour-coded marker tracking: bar zone, rack markers and back arch.
// Runs its own thread; other modules read the newest result with vision_getLatest().
// Implemented in C++ (OpenCV) behind a plain C interface.
//
// Markers are retroreflective tape lit by a ring light around the lens:
//   red tape   = bar  (its zone is reported: above rack / mid / below chest)
//   white tape = rack (fixed reference)
//   white dots = back (ordered along the body; the arch angle is measured from them)
#ifndef VISION_H
#define VISION_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VISION_MAX_MARKERS 16  // markers = pieces of tape (bar, rack, back joints), not dots

typedef enum {
    ZONE_UNKNOWN = 0,     // zones not set yet, or bar not visible
    ZONE_ABOVE_RACK,
    ZONE_MID,
    ZONE_BELOW_CHEST
} BarZone;

typedef enum {
    MARKER_BACK = 0,      // small white marker: a joint down the side of the back
    MARKER_RACK,          // larger white marker: tape on the rack uprights
    MARKER_BAR            // red marker: tape on the bar
} MarkerRole;

// One piece of retroreflective tape. At short exposures tape shows up as a patch of tiny
// dots; nearby dots are grouped into one marker.
typedef struct {
    float x, y;           // centre in pixels (y grows downward), area-weighted over its dots
    int area;             // total pixels of its dots
    int dots;             // number of dots grouped into this marker
    float width;          // size of the marker in pixels
    MarkerRole role;
    bool clipped;         // pixels saturated to white: colour unreliable, lower the exposure
    float colorRatio;     // R / max(G, B): about 1 for white, well above redRatio for red tape
} VisionMarker;

typedef struct {
    int64_t timestampMs;  // CLOCK_MONOTONIC time the frame was captured
    int markerCount;
    VisionMarker markers[VISION_MAX_MARKERS];
    bool barValid;
    float barX, barY;     // bar marker (the biggest red marker) in pixels
    BarZone barZone;
    int rackCount;        // white tape markers seen
    int backCount;        // white dot markers seen (back joints)
    bool archValid;       // true when at least 3 back joints are visible
    float archDeg;        // bend of the back at its most curved joint (0 = flat)
    float archDepthPx;    // how far that joint sits from the line joining the two end joints
    float fps;            // frames processed per second (updated once a second)
    float procMs;         // average processing time per frame
    bool cameraOk;        // false if frames stopped arriving
} VisionState;

// Fields left at 0 use the default shown in brackets.
typedef struct {
    const char* source;   // "/dev/video0" or a recorded video file
    int width, height, fps;
    int exposure100us;    // e.g. 21 = 2.1 ms; <= 0 leaves auto exposure
    int threshold;        // 0-255 brightness cutoff, e.g. 205
    int minArea, maxArea; // size of ONE dot in pixels [2, 150]; bigger blobs (glare) are ignored
    int groupPx;          // dots closer than this form one marker [15]
    int minDots;          // a marker needs at least this many dots [1]
    float redRatio;       // red: R at least this many times max(G, B) [1.5]
    int dotSizePx;        // white markers up to this wide are back dots, wider are rack [25]
    int streamPort;       // live feed for a web browser at http://<board-ip>:<port> [8080];
                          // -1 turns it off. Runs as long as the vision module runs.
    const char* settingsFile; // tuned settings saved from the live feed page and loaded at
                          // start, overriding the values above ["vision.conf"]; "" = none
} VisionConfig;

// Open the camera and start the vision thread (and the live feed). Returns 0 on success.
// The live feed page has the same tuning controls as tools/vision_live.py (threshold,
// exposure, grouping, dot size, red ratio, zone lines, views) and can save them to
// settingsFile, so the next start uses the tuned values.
int vision_init(const VisionConfig* config);

// Thread-safe copy of the newest result.
void vision_getLatest(VisionState* out);

// Zone lines in image pixels (y grows downward). Until this is called,
// barZone stays ZONE_UNKNOWN.
void vision_setZones(float rackLineY, float chestLineY);

// Change the brightness threshold while running (for tuning).
void vision_setThreshold(int threshold);

// Save the next processed frame with markers, zones and the back skeleton drawn on it (PNG).
void vision_requestOverlay(const char* path);

void vision_cleanup(void);

#ifdef __cplusplus
}
#endif

#endif
