// vision_detect.h - finds the back markers in one frame and measures the arch.
// Plain functions on a brightness image: no threads, no camera, no OpenCV, no heap. That keeps
// the per-frame cost small and fixed, and lets test/vision_selftest.cpp check the maths on any
// machine. Private to the vision module (the public interface is vision.h).
#ifndef VISION_DETECT_H
#define VISION_DETECT_H

#include "vision.h"

#include <cstdint>

// Brightness of pixel (x, y) is data[y * stride + x * pixelStep].
struct LumaImage {
    const uint8_t* data;
    int width, height;
    int stride;
    int pixelStep;        // 2 for YUYV (brightness in every second byte), 1 for grey
};

struct DetectParams {
    int threshold;        // 0-255, the scale the old colour pipeline used (see lumaCutFor)
    int minArea, maxArea; // pixels in ONE dot; anything bigger is glare
    int groupPx;          // dots closer than this are one marker
    int dotSizePx;        // markers up to this wide are back joints
    int minDots;          // dots a marker needs
    int roiX0, roiY0;     // search window; x1/y1 are exclusive. x1 <= x0 means the whole frame.
    int roiX1, roiY1;
};

struct DetectResult {
    bool tooBright;       // gave up: more bright areas than a marker scene can have
    int markerCount;
    VisionMarker markers[VISION_MAX_MARKERS];  // back dots first (ordered along the body)
    int backCount;        // dots of back-joint size found (can exceed what fits in markers[])
    int jointCount;       // how many of them, at the front of markers[], the arch was measured on
    bool archMeasured;    // 3+ back joints in a plausible line
    float archDeg;        // bend at the most raised joint, 0 = flat
    float archDepthPx;    // height of that joint above the line between the end joints
    int apexIndex;        // index of that joint in markers[]
    int brightPixels;     // pixels above the threshold in the search window
};

// The webcam's brightness byte (16 = black ... 235 = white) for a threshold given on the 0-255
// scale of the old colour pipeline, which stretched the picture before thresholding. Using the
// same scale keeps thresholds tuned before this change valid.
int lumaCutFor(int threshold);

// Find the markers in one frame. If maskOut is not null it must hold width * height bytes and
// receives the mask view: 255 = pixel of an accepted dot, 90 = bright but rejected, 0 = dark.
// Not re-entrant: one caller at a time.
void detectMarkers(const LumaImage& img, const DetectParams& params, DetectResult* out,
                   uint8_t* maskOut);

// Arch of joints ordered along the body. Depth = height of the most raised inner joint above
// the line joining the two end joints; bend = 180 minus the angle at that joint between the two
// ends (0 = flat). "Raised" means toward the top of the picture, so the camera must be upright.
// Returns false if the joints cannot be a back (fewer than 3, too short, bent beyond reason).
bool measureArch(const VisionMarker* joints, int count, float* deg, float* depthPx, int* apex);

// Follows the back joints from frame to frame. Once the dots have been found, each one is
// looked for near where it was in the frame before, and anything else of dot size that shows
// up (a glint on the bar or a plate, a reflective logo) is left out instead of being taken for
// a joint. If a joint cannot be seen (an arm or a plate in front of it) the frame is skipped.
class JointTracker {
public:
    void reset();
    // Picks this frame's joints from found->markers, moves them to the front, and fills in
    // jointCount and the arch fields. gatePx: how far a joint may move between frames.
    // Returns found->archMeasured.
    bool update(DetectResult* found, float gatePx);
    bool tracking() const { return m_count > 0; }

    static const int kMaxJoints = 8;     // more "back joints" than this is not a back
    static const int kHoldFrames = 25;   // frames without the full set before starting over
                                         // (a little less than ArchFilter holds its value)

private:
    float m_x[kMaxJoints] = {}, m_y[kMaxJoints] = {};
    int m_count = 0;
    int m_missRun = 0;
};

// Steadies the per-frame arch: median of the last few measurements, held through short
// drop-outs (an arm passing in front of a dot), invalid once the dots have been gone too long.
class ArchFilter {
public:
    void reset();
    void update(bool measured, float deg);
    bool valid() const { return m_valid; }
    float value() const { return m_value; }

    static const int kWindow = 5;        // frames in the median
    static const int kAcquireFrames = 3; // good frames in a row before the arch is trusted
    static const int kHoldFrames = 30;   // frames (1 s at 30 fps) the last value survives

private:
    float m_recent[kWindow] = {};
    int m_count = 0, m_next = 0;
    int m_goodRun = 0, m_missRun = 0;
    bool m_valid = false;
    float m_value = 0.0f;
};

#endif
