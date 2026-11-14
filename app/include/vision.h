// vision.h - marker tracking, bar zone and (later) arch angle.
// Runs its own thread; other modules read the newest result with vision_getLatest().
// Implemented in C++ (OpenCV) behind a plain C interface.
#ifndef VISION_H
#define VISION_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VISION_MAX_MARKERS 16

typedef enum {
    ZONE_UNKNOWN = 0,     // zones not calibrated yet, or bar not visible
    ZONE_ABOVE_RACK,
    ZONE_MID,
    ZONE_BELOW_CHEST
} BarZone;

typedef struct {
    float x, y;           // centre in pixels (y grows downward)
    int area;             // pixels
} VisionMarker;

typedef struct {
    int64_t timestampMs;  // CLOCK_MONOTONIC time the frame was captured
    int markerCount;
    VisionMarker markers[VISION_MAX_MARKERS];
    bool barValid;
    float barX, barY;     // bar marker in pixels
    BarZone barZone;
    float fps;            // frames processed per second (updated once a second)
    float procMs;         // average processing time per frame
    bool cameraOk;        // false if frames stopped arriving
} VisionState;

typedef struct {
    const char* source;   // "/dev/video0" or a recorded video file
    int width, height, fps;
    int exposure100us;    // e.g. 20 = 2 ms; <= 0 leaves auto exposure
    int threshold;        // 0-255 brightness cutoff, e.g. 200
    int minArea, maxArea; // marker size limits in pixels, e.g. 10 and 5000
} VisionConfig;

// Open the camera and start the vision thread. Returns 0 on success.
int vision_init(const VisionConfig* config);

// Thread-safe copy of the newest result.
void vision_getLatest(VisionState* out);

// Zone lines in image pixels (y grows downward). Until this is called,
// barZone stays ZONE_UNKNOWN. Calibration will call this automatically later.
void vision_setZones(float rackLineY, float chestLineY);

// Change the brightness threshold while running (for tuning).
void vision_setThreshold(int threshold);

// Save the next processed frame with markers and zones drawn on it (PNG).
void vision_requestOverlay(const char* path);

void vision_cleanup(void);

#ifdef __cplusplus
}
#endif

#endif
