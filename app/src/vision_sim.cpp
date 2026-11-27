// vision_sim.cpp - synthetic back-marker picture (see vision_sim.h).
#include "vision_sim.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <time.h>

namespace {

using Clock = std::chrono::steady_clock;

const uint8_t kDotLevel = 235;        // retroreflective dot: the camera's white
const int kNoiseLevel = 30;           // dark background, below any sensible threshold

std::vector<uint8_t> s_background;    // noise, made once per picture size
int s_bgWidth = 0, s_bgHeight = 0;

std::vector<uint8_t> s_frame;
int s_width = 0, s_height = 0;
unsigned s_flags = 0;
Clock::duration s_period{};
Clock::time_point s_start, s_next;

uint32_t nextRandom(uint32_t& state)
{
    state = state * 1664525u + 1013904223u;
    return state >> 8;
}

void put(uint8_t* luma, int w, int h, int x, int y, uint8_t v)
{
    if (x >= 0 && y >= 0 && x < w && y < h) luma[(size_t)y * w + x] = v;
}

// A piece of retroreflective tape as the camera sees it at a short exposure: a grid of tiny
// bright dots (the prism cells), 2x2 pixels each, 3 pixels apart. (left, top) is its corner.
void drawTape(uint8_t* luma, int w, int h, int left, int top, int cols, int rows)
{
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++)
            for (int dy = 0; dy < 2; dy++)
                for (int dx = 0; dx < 2; dx++)
                    put(luma, w, h, left + 3 * c + dx, top + 3 * r + dy, kDotLevel);
}

// Height of the middle joint above the shoulder-hip line that bends the back by archDeg.
// The joint sits at fraction f of the way along a line of length len.
float riseForBend(float archDeg, float len, float f)
{
    float lo = 0.0f, hi = len;
    for (int i = 0; i < 40; i++) {
        float mid = 0.5f * (lo + hi);
        float bend = (std::atan(mid / (f * len)) + std::atan(mid / ((1 - f) * len))) *
                     180.0f / (float)M_PI;
        (bend < archDeg ? lo : hi) = mid;
    }
    return 0.5f * (lo + hi);
}

} // namespace

void sim_render(uint8_t* luma, int w, int h, float archDeg, unsigned flags, float* jointsXY)
{
    if (s_bgWidth != w || s_bgHeight != h) {
        s_background.resize((size_t)w * h);
        uint32_t rng = 7;
        for (uint8_t& px : s_background)
            px = (uint8_t)(nextRandom(rng) % kNoiseLevel);
        s_bgWidth = w;
        s_bgHeight = h;
    }
    memcpy(luma, s_background.data(), (size_t)w * h);

    // Shoulder and hip rest on the bench (the hip a little higher); the middle joint rises.
    const float f = 0.45f;
    float sx = 0.30f * w, sy = 0.80f * h;
    float hx = 0.70f * w, hy = 0.80f * h - 0.0125f * h;
    float len = std::hypot(hx - sx, hy - sy);
    float rise = riseForBend(std::max(0.0f, archDeg), len, f);
    float ux = (hx - sx) / len, uy = (hy - sy) / len;            // along the back
    float mx = sx + f * len * ux + rise * uy;                    // up = (uy, -ux)
    float my = sy + f * len * uy - rise * ux;

    const float joints[3][2] = { { sx, sy }, { mx, my }, { hx, hy } };
    for (int i = 0; i < 3; i++) {
        int left = (int)std::lround(joints[i][0] - 3.5f), top = (int)std::lround(joints[i][1] - 3.5f);
        drawTape(luma, w, h, left, top, 3, 3);                   // 8 x 8 px patch
        if (jointsXY) {
            jointsXY[2 * i] = left + 3.5f;
            jointsXY[2 * i + 1] = top + 3.5f;
        }
    }

    if (flags & SIM_GLARE) {
        int cx = (int)(0.85f * w), cy = (int)(0.14f * h), rx = (int)(0.07f * w), ry = (int)(0.05f * h);
        for (int y = -ry; y <= ry; y++)
            for (int x = -rx; x <= rx; x++)
                if ((float)x * x / (rx * rx) + (float)y * y / (ry * ry) <= 1.0f)
                    put(luma, w, h, cx + x, cy + y, 250);
    }
    if (flags & SIM_TAPE)
        drawTape(luma, w, h, (int)(0.20f * w), (int)(0.30f * h), 5, 15);   // 14 x 44 px strip
    if (flags & SIM_SPECKS) {
        uint32_t rng = 99;
        for (int i = 0; i < 300; i++) {
            int x = (int)(nextRandom(rng) % (uint32_t)w), y = (int)(nextRandom(rng) % (uint32_t)(h / 2));
            put(luma, w, h, x, y, 240);
            if (i % 10 == 0)                                     // a few are two pixels wide
                put(luma, w, h, x + 1, y, 240);
        }
    }
}

void sim_init(int width, int height, int fps, const char* variant)
{
    s_width = width;
    s_height = height;
    s_frame.assign((size_t)width * height, 0);
    std::string v = variant ? variant : "";
    s_flags = 0;
    if (v.find("glare") != std::string::npos) s_flags |= SIM_GLARE;
    if (v.find("tape") != std::string::npos) s_flags |= SIM_TAPE;
    if (v.find("specks") != std::string::npos) s_flags |= SIM_SPECKS;
    s_period = std::chrono::duration_cast<Clock::duration>(
        std::chrono::duration<double>(1.0 / (fps > 0 ? fps : 30)));
    s_start = s_next = Clock::now();
}

int sim_grab(CameraFrame* frame)
{
    std::this_thread::sleep_until(s_next);
    s_next += s_period;
    if (s_next < Clock::now()) s_next = Clock::now();            // fell behind: no burst

    double t = std::chrono::duration<double>(Clock::now() - s_start).count();
    float bend = 25.0f + 15.0f * (float)std::sin(2.0 * M_PI * t / 8.0);
    sim_render(s_frame.data(), s_width, s_height, bend, s_flags, nullptr);

    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    frame->luma = s_frame.data();
    frame->width = s_width;
    frame->height = s_height;
    frame->stride = s_width;
    frame->pixelStep = 1;
    frame->timestampMs = (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    return CAMERA_OK;
}

void sim_cleanup(void)
{
    s_frame.clear();
    s_frame.shrink_to_fit();
}
