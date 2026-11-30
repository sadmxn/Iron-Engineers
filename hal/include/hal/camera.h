// camera.h - USB webcam frame grabber (V4L2).
// Knows nothing about bench press: it delivers the brightness (luma) of each frame.
//
// Frames are not copied or converted. The webcam sends YUYV, which already holds one brightness
// byte per pixel, so camera_grab() hands out a pointer straight into the driver's buffer.
// Plain C, no OpenCV.
#ifndef CAMERA_H
#define CAMERA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char* device;   // "/dev/video1" or a fixed name from /dev/v4l/by-id/
    int width;            // requested size, e.g. 640 x 480 (the camera picks the nearest it has)
    int height;
    int fps;              // requested frame rate, e.g. 30
    int exposure100us;    // manual exposure in 100 us units (e.g. 21 = 2.1 ms); <= 0 leaves auto
} CameraConfig;

// One frame. Brightness of pixel (x, y) is luma[y * stride + x * pixelStep].
// Valid until the next camera_grab() or camera_cleanup().
typedef struct {
    const uint8_t* luma;
    int width, height;    // size the camera actually delivers
    int stride;           // bytes from one row to the next
    int pixelStep;        // bytes from one pixel to the next (2 for YUYV, 1 for grey formats)
    int64_t timestampMs;  // CLOCK_MONOTONIC time the frame was captured
} CameraFrame;

#define CAMERA_OK       0
#define CAMERA_TIMEOUT  1   // no frame arrived within timeoutMs
#define CAMERA_ERROR   -1   // device error or unplugged: camera_cleanup(), then camera_init() again

// Open the camera, set size, frame rate and exposure, start streaming. Returns 0 on success.
int camera_init(const CameraConfig* config);

// Wait up to timeoutMs for the next frame. If several frames are waiting, the older ones are
// dropped and the newest is returned, so a slow reader never works on stale pictures.
int camera_grab(CameraFrame* frame, int timeoutMs);

// Change the manual exposure while running (100 us units). Returns 0 on success.
// Safe to call from another thread than the one calling camera_grab().
int camera_setExposure(int exposure100us);

// Frame rate the camera agreed to (0 if it did not say).
double camera_getFps(void);

void camera_cleanup(void);

#ifdef __cplusplus
}
#endif

#endif
