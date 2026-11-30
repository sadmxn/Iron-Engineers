// vision_internal.h - shared between the files of the vision module (not for other modules):
//   vision.cpp        thread, settings file, the C interface of vision.h
//   vision_detect.cpp markers and arch from one frame
//   vision_feed.cpp   live feed for a browser, overlay drawing (the only OpenCV user)
//   vision_sim.cpp    synthetic picture for running without a camera
#ifndef VISION_INTERNAL_H
#define VISION_INTERNAL_H

#include "vision.h"
#include "vision_detect.h"

#include <string>

// Settings that can be changed while running (from the live feed page or the C interface).
struct Tuning {
    int threshold = 205;
    int exposure = 0;                 // 100 us units; <= 0 = camera left on auto exposure
    int groupPx = 15;
    int dotSizePx = 25;
    int roi[4] = { 0, 0, 0, 0 };      // search window x0, y0, x1, y1; all 0 = whole picture
    bool mask = false;                // live feed shows the dot mask instead of the camera
    bool info = false;                // print each marker's width and area next to it
};

// ---- vision.cpp, called by the live feed
Tuning vision_getTuning(void);
void vision_applySettings(const char* query);      // "key=value&key=value" from the page
std::string vision_stateJson(void);
bool vision_saveSettings(std::string* pathOut);
std::string vision_snapshotPath(void);             // a new file name next to the settings file

// ---- vision_feed.cpp
void feed_start(int port);
void feed_stop(void);
// True when a browser is watching and the feed is waiting for the next picture. The vision
// thread then hands one over with feed_deliver(); otherwise frames are never copied.
bool feed_wantsFrame(void);
void feed_deliver(const LumaImage& img, const uint8_t* mask, const VisionState& st, const Tuning& t);
// Save a frame with the markers and skeleton drawn on it.
bool feed_saveOverlay(const std::string& path, const LumaImage& img, const VisionState& st,
                      const Tuning& t);

// Lower the calling thread's priority (nice value, 0..19) so it yields to the measurement threads.
void vision_setThreadNice(int nice);

#endif
