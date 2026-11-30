// vision_sim.h - a synthetic camera picture: three back dots on a dark background, with the
// back arching and flattening. Lets the vision module (and everything that reads it) run
// without a camera, a lifter or the board: `vision_test sim`, `bench_analyzer sim`.
// Private to the vision module.
#ifndef VISION_SIM_H
#define VISION_SIM_H

#include "hal/camera.h"

#include <cstdint>

enum {
    SIM_GLARE = 1,        // a big solid bright blob, like the ring light on a shiny surface
    SIM_TAPE = 2,         // a wide piece of tape, like the old rack markers
    SIM_SPECKS = 4,       // small bright specks scattered around (a badly tuned exposure)
};

// Draw one frame (width * height brightness bytes) whose back is bent by archDeg degrees.
// The joints are returned in jointsXY as x0, y0, x1, y1, x2, y2 if it is not null.
void sim_render(uint8_t* luma, int width, int height, float archDeg, unsigned flags,
                float* jointsXY);

// A camera made of sim_render(): the bend sweeps between 10 and 40 degrees every 8 s.
// variant: "" (dots only), or any of "glare", "tape", "specks" joined by '+'.
void sim_init(int width, int height, int fps, const char* variant);
int sim_grab(CameraFrame* frame);        // waits for the next frame time; always CAMERA_OK
void sim_cleanup(void);

#endif
