// camera.h - webcam (or recorded video) frame grabber.
// Knows nothing about bench press: it just delivers grayscale frames.
// Implemented in C++ (OpenCV + V4L2) behind a plain C interface.
#ifndef CAMERA_H
#define CAMERA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char* source;   // "/dev/video0" or a video file for replay
    int width;            // e.g. 640
    int height;           // e.g. 480
    int fps;              // e.g. 30
    int exposure100us;    // manual exposure in 100 us units (e.g. 20 = 2 ms); <= 0 leaves auto
} CameraConfig;

// Open the camera and lock exposure. Returns 0 on success.
int camera_init(const CameraConfig* config);

// Block until the next frame, then copy it as 8-bit grayscale into buf.
// buf must hold at least width * height bytes. Returns 0 on success, -1 on
// error, 1 at the end of a video file.
int camera_grabGray(uint8_t* buf, int bufSize, int* width, int* height,
                    int64_t* timestampMs);

void camera_cleanup(void);

#ifdef __cplusplus
}
#endif

#endif
