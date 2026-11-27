// vision_selftest.cpp - checks the vision maths on synthetic pictures with known answers.
// Needs no camera and no board, so it also runs on the VM (one command, from the repo root):
//
//   g++ -O2 -std=c++17 -pthread -Iapp/include -Iapp/src -Ihal/include test/vision_selftest.cpp
//       app/src/vision_detect.cpp app/src/vision_sim.cpp -o /tmp/vision_selftest
//   /tmp/vision_selftest
//
// The normal (ARM) build also makes it, so `./vision_selftest` on the board checks the same
// code there and prints how long one 640x480 frame takes on that CPU.
#include "vision_detect.h"
#include "vision_sim.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static const int W = 640, H = 480;
static int s_failures = 0;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            s_failures++;                                   \
            printf("  FAIL %s:%d: ", __FILE__, __LINE__);   \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
        }                                                   \
    } while (0)

static DetectParams defaults(void)
{
    DetectParams p = {};
    p.threshold = 205;
    p.minArea = 2;
    p.maxArea = 150;
    p.groupPx = 15;
    p.dotSizePx = 25;
    p.minDots = 1;
    return p;
}

static LumaImage grey(const std::vector<uint8_t>& px)
{
    return { px.data(), W, H, W, 1 };
}

// The same picture the way the webcam sends it: brightness in every second byte, with the
// colour bytes in between set to 255 so a detector that looked at them would see glare.
static std::vector<uint8_t> toYuyv(const std::vector<uint8_t>& px)
{
    std::vector<uint8_t> out((size_t)W * H * 2, 255);
    for (size_t i = 0; i < px.size(); i++)
        out[2 * i] = px[i];
    return out;
}

static float trueBend(const float* j)
{
    VisionMarker m[3] = {};
    for (int i = 0; i < 3; i++) {
        m[i].x = j[2 * i];
        m[i].y = j[2 * i + 1];
    }
    float deg = 0, depth = 0;
    int apex = 0;
    measureArch(m, 3, &deg, &depth, &apex);
    return deg;
}

static void testThresholdScale(void)
{
    printf("threshold scale\n");
    CHECK(lumaCutFor(205) == 192, "205 -> %d, expected 192", lumaCutFor(205));
    CHECK(lumaCutFor(255) == 235, "255 -> %d, expected 235", lumaCutFor(255));
    CHECK(lumaCutFor(0) == 16, "0 -> %d, expected 16", lumaCutFor(0));
}

static void testArchAccuracy(void)
{
    printf("arch angle on clean and cluttered pictures, grey and YUYV layout\n");
    std::vector<uint8_t> px((size_t)W * H);
    const float bends[] = { 0, 3, 8, 15, 22, 30, 38, 45, 60 };
    const unsigned clutter[] = { 0, SIM_GLARE | SIM_TAPE | SIM_SPECKS };
    for (unsigned flags : clutter) {
        for (float bend : bends) {
            float joints[6];
            sim_render(px.data(), W, H, bend, flags, joints);
            float truth = trueBend(joints);
            CHECK(std::fabs(truth - bend) < 1.0f, "picture drawn at %.1f deg for %.1f", truth, bend);

            DetectResult a, b;
            detectMarkers(grey(px), defaults(), &a, nullptr);
            std::vector<uint8_t> yuyv = toYuyv(px);
            LumaImage img2 = { yuyv.data(), W, H, W * 2, 2 };
            detectMarkers(img2, defaults(), &b, nullptr);

            CHECK(!a.tooBright && a.backCount == 3, "bend %.0f flags %u: %d back dots", bend, flags,
                  a.backCount);
            CHECK(a.archMeasured && std::fabs(a.archDeg - truth) < 0.3f,
                  "bend %.0f flags %u: measured %.2f, true %.2f", bend, flags, a.archDeg, truth);
            for (int i = 0; i < 3 && a.backCount == 3; i++)
                CHECK(std::fabs(a.markers[i].x - joints[2 * i]) < 0.1f &&
                          std::fabs(a.markers[i].y - joints[2 * i + 1]) < 0.1f,
                      "joint %d at %.2f,%.2f expected %.2f,%.2f", i, a.markers[i].x, a.markers[i].y,
                      joints[2 * i], joints[2 * i + 1]);
            CHECK(b.backCount == a.backCount && b.markerCount == a.markerCount &&
                      std::fabs(b.archDeg - a.archDeg) < 1e-4f && b.brightPixels == a.brightPixels,
                  "YUYV layout differs: %.3f vs %.3f deg, %d vs %d bright px", b.archDeg, a.archDeg,
                  b.brightPixels, a.brightPixels);
            if (flags & SIM_TAPE)
                CHECK(a.markerCount == 4 && !a.markers[3].isBack, "tape strip should be 1 ignored marker");
        }
    }
}

static void testSearchWindow(void)
{
    printf("search window\n");
    std::vector<uint8_t> px((size_t)W * H);
    float joints[6];
    sim_render(px.data(), W, H, 30, SIM_GLARE | SIM_TAPE | SIM_SPECKS, joints);
    DetectParams p = defaults();
    p.roiX0 = 150; p.roiY0 = 300; p.roiX1 = 500; p.roiY1 = 430;
    DetectResult r;
    detectMarkers(grey(px), p, &r, nullptr);
    CHECK(r.markerCount == 3 && r.backCount == 3, "window around the back: %d markers", r.markerCount);
    CHECK(r.archMeasured && std::fabs(r.archDeg - trueBend(joints)) < 0.3f, "arch %.2f", r.archDeg);

    p.roiX1 = 400;                                   // hip dot outside: only two joints left
    detectMarkers(grey(px), p, &r, nullptr);
    CHECK(r.backCount == 2 && !r.archMeasured, "hip outside the window: %d back dots", r.backCount);
}

static void testFlatAndSagging(void)
{
    printf("flat and sagging backs give 0 degrees\n");
    VisionMarker j[3] = {};
    j[0].x = 100; j[0].y = 300;
    j[1].x = 200; j[1].y = 300;
    j[2].x = 300; j[2].y = 300;
    float deg = -1, depth = -1;
    int apex = -1;
    CHECK(measureArch(j, 3, &deg, &depth, &apex) && deg == 0.0f, "flat: %.2f", deg);
    j[1].y = 320;                                    // below the line (y grows downward)
    CHECK(measureArch(j, 3, &deg, &depth, &apex) && deg == 0.0f, "sagging: %.2f", deg);
    j[1].y = 280;                                    // 20 px above, half-span 100 px
    CHECK(measureArch(j, 3, &deg, &depth, &apex) && std::fabs(deg - 22.62f) < 0.05f &&
              std::fabs(depth - 20.0f) < 0.01f, "raised: %.2f deg, %.2f px", deg, depth);
    j[2].x = 120;                                    // ends 20 px apart: not a torso
    CHECK(!measureArch(j, 3, &deg, &depth, &apex), "tiny span accepted");
}

static void testTooBright(void)
{
    printf("a picture full of bright specks is given up on\n");
    std::vector<uint8_t> px((size_t)W * H, 0);
    for (int y = 0; y < H; y += 2)
        for (int x = 0; x < W; x += 3)
            px[(size_t)y * W + x] = 240;
    DetectResult r;
    detectMarkers(grey(px), defaults(), &r, nullptr);
    CHECK(r.tooBright && r.markerCount == 0 && !r.archMeasured, "tooBright=%d markers=%d",
          r.tooBright, r.markerCount);

    std::fill(px.begin(), px.end(), 250);            // lights on, long exposure: one huge blob
    detectMarkers(grey(px), defaults(), &r, nullptr);
    CHECK(!r.tooBright && r.markerCount == 0, "white frame: tooBright=%d markers=%d", r.tooBright,
          r.markerCount);
}

static void testFilter(void)
{
    printf("arch filter: median, hold, time-out\n");
    ArchFilter f;
    f.update(true, 20);
    f.update(true, 21);
    CHECK(!f.valid(), "valid after 2 frames");
    f.update(true, 22);
    CHECK(f.valid() && std::fabs(f.value() - 21) < 1e-3f, "after 3 frames: %d %.2f", f.valid(), f.value());
    f.update(true, 90);                              // one wild frame
    f.update(true, 22);
    CHECK(std::fabs(f.value() - 22) < 1e-3f, "median with an outlier: %.2f", f.value());
    for (int i = 0; i < ArchFilter::kHoldFrames; i++)
        f.update(false, 0);
    CHECK(f.valid() && std::fabs(f.value() - 22) < 1e-3f, "value not held through a drop-out");
    f.update(false, 0);
    CHECK(!f.valid(), "still valid after the hold time");
}

// A dot-sized patch like the ones sim_render() draws for the joints.
static void drawDot(std::vector<uint8_t>& px, int left, int top, uint8_t level)
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++)
            for (int dy = 0; dy < 2; dy++)
                for (int dx = 0; dx < 2; dx++) {
                    int x = left + 3 * c + dx, y = top + 3 * r + dy;
                    if (x >= 0 && y >= 0 && x < W && y < H) px[(size_t)y * W + x] = level;
                }
}

static void testTracker(void)
{
    printf("joint tracker: a stray dot crossing the picture, a hidden joint, starting over\n");
    std::vector<uint8_t> px((size_t)W * H);
    float joints[6];
    JointTracker tracker;
    ArchFilter filter;
    DetectResult r;
    const float gate = 25.6f;

    for (int i = 0; i < 5; i++) {                    // find the back on a clean picture
        sim_render(px.data(), W, H, 25, 0, joints);
        detectMarkers(grey(px), defaults(), &r, nullptr);
        CHECK(tracker.update(&r, gate) && r.jointCount == 3, "clean frame %d not measured", i);
        filter.update(r.archMeasured, r.archDeg);
    }
    float truth = trueBend(joints);

    // Something of dot size (a glint on the bar) comes down through the picture, crossing
    // the back between the shoulder and the middle joint.
    int fooled = 0;
    for (int y = 100; y <= 430; y += 10) {
        sim_render(px.data(), W, H, 25, 0, joints);
        drawDot(px, 262, y, 235);
        detectMarkers(grey(px), defaults(), &r, nullptr);
        if (!r.archMeasured || std::fabs(r.archDeg - truth) > 2.0f) fooled++;   // before tracking
        CHECK(r.backCount == 4, "stray at y=%d: %d back dots", y, r.backCount);
        bool ok = tracker.update(&r, gate);
        filter.update(r.archMeasured, r.archDeg);
        CHECK(ok && r.jointCount == 3 && std::fabs(r.archDeg - truth) < 0.3f,
              "stray at y=%d: measured=%d joints=%d arch %.2f (true %.2f)", y, ok, r.jointCount,
              r.archDeg, truth);
        CHECK(filter.valid() && std::fabs(filter.value() - truth) < 0.3f, "filter moved to %.2f",
              filter.value());
    }
    CHECK(fooled > 10, "the stray dot should upset the untracked measurement (%d frames)", fooled);

    // The hip dot is hidden for 20 frames (a plate in front of it) while a glint sits nearby.
    for (int i = 0; i < 20; i++) {
        sim_render(px.data(), W, H, 25, 0, joints);
        drawDot(px, (int)joints[4] - 3, (int)joints[5] - 3, 20);        // paint the hip dark
        drawDot(px, (int)joints[4] - 3, (int)joints[5] - 90, 235);      // glint 87 px above it
        detectMarkers(grey(px), defaults(), &r, nullptr);
        bool ok = tracker.update(&r, gate);
        filter.update(r.archMeasured, r.archDeg);
        CHECK(!ok && r.jointCount == 0, "hidden joint, frame %d: measured anyway (%.1f deg)", i, r.archDeg);
        CHECK(filter.valid() && std::fabs(filter.value() - truth) < 0.3f, "value not held: %.2f",
              filter.value());
    }
    sim_render(px.data(), W, H, 25, 0, joints);      // the hip dot is back
    detectMarkers(grey(px), defaults(), &r, nullptr);
    CHECK(tracker.update(&r, gate) && std::fabs(r.archDeg - truth) < 0.3f, "not picked up again");

    // Dots gone for longer than the hold time: the tracker starts over and finds a new pose.
    std::fill(px.begin(), px.end(), 10);
    for (int i = 0; i <= JointTracker::kHoldFrames; i++) {
        detectMarkers(grey(px), defaults(), &r, nullptr);
        tracker.update(&r, gate);
    }
    CHECK(!tracker.tracking(), "still tracking after the hold time");
    sim_render(px.data(), W, H, 40, 0, joints);
    detectMarkers(grey(px), defaults(), &r, nullptr);
    CHECK(tracker.update(&r, gate) && std::fabs(r.archDeg - trueBend(joints)) < 0.3f, "new pose: %.2f",
          r.archDeg);
}

// Reference for the dot finder: flood fill, the slow and obvious way.
struct RefBlob { double x, y; int area; };

static std::vector<RefBlob> floodFill(const std::vector<uint8_t>& px, int cut)
{
    std::vector<int> seen((size_t)W * H, 0);
    std::vector<RefBlob> blobs;
    std::vector<int> stack;
    for (int start = 0; start < W * H; start++) {
        if (seen[start] || px[start] < cut) continue;
        double sx = 0, sy = 0;
        int area = 0;
        stack.push_back(start);
        seen[start] = 1;
        while (!stack.empty()) {
            int at = stack.back();
            stack.pop_back();
            int x = at % W, y = at / W;
            sx += x;
            sy += y;
            area++;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    int n = ny * W + nx;
                    if (!seen[n] && px[n] >= cut) {
                        seen[n] = 1;
                        stack.push_back(n);
                    }
                }
        }
        blobs.push_back({ sx / area, sy / area, area });
    }
    return blobs;
}

static void testAgainstFloodFill(void)
{
    printf("dot finder against a flood fill, 300 random pictures\n");
    std::vector<uint8_t> px((size_t)W * H);
    unsigned rng = 1;
    auto rnd = [&rng](int n) {
        rng = rng * 1103515245u + 12345u;
        return (int)((rng >> 16) % (unsigned)n);
    };
    DetectParams p = defaults();
    p.groupPx = 1;                                   // no grouping: one marker per dot
    p.dotSizePx = 200;
    int compared = 0;
    for (int iter = 0; iter < 300; iter++) {
        std::fill(px.begin(), px.end(), 20);
        int shapes = 3 + rnd(8);
        for (int s = 0; s < shapes; s++) {           // random scribbles: snakes, forks, rings
            int x = 20 + rnd(W - 40), y = 20 + rnd(H - 40);
            int steps = 6 + rnd(30);
            for (int k = 0; k < steps; k++) {
                px[(size_t)y * W + x] = 235;
                x += rnd(3) - 1;
                y += rnd(3) - 1;
                if (x < 1) x = 1;
                if (y < 1) y = 1;
                if (x > W - 2) x = W - 2;
                if (y > H - 2) y = H - 2;
            }
        }
        std::vector<RefBlob> ref = floodFill(px, lumaCutFor(p.threshold));
        std::vector<RefBlob> want;
        for (const RefBlob& b : ref)
            if (b.area >= 8 && b.area <= p.maxArea) want.push_back(b);

        DetectResult r;
        bool yuyv = iter % 2;
        std::vector<uint8_t> wide;
        if (yuyv) {
            wide = toYuyv(px);
            LumaImage img = { wide.data(), W, H, W * 2, 2 };
            detectMarkers(img, p, &r, nullptr);
        } else {
            detectMarkers(grey(px), p, &r, nullptr);
        }
        CHECK(!r.tooBright && r.markerCount == (int)want.size(), "picture %d: %d dots, flood fill %zu",
              iter, r.markerCount, want.size());
        for (const RefBlob& b : want) {
            bool found = false;
            for (int i = 0; i < r.markerCount; i++)
                found = found || (r.markers[i].area == b.area &&
                                  std::fabs(r.markers[i].x - b.x) < 0.01 &&
                                  std::fabs(r.markers[i].y - b.y) < 0.01);
            CHECK(found, "picture %d: dot at %.2f,%.2f area %d not found", iter, b.x, b.y, b.area);
            compared++;
        }
    }
    printf("  %d dots compared\n", compared);
}

static void benchmark(void)
{
    std::vector<uint8_t> px((size_t)W * H);
    sim_render(px.data(), W, H, 30, SIM_GLARE | SIM_TAPE, nullptr);
    std::vector<uint8_t> yuyv = toYuyv(px);
    for (size_t i = 1; i < yuyv.size(); i += 2)
        yuyv[i] = 128;                               // neutral colour, as a real camera sends
    LumaImage img = { yuyv.data(), W, H, W * 2, 2 };
    DetectParams p = defaults();
    DetectResult r;
    const int frames = 300;
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; i++)
        detectMarkers(img, p, &r, nullptr);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("one %dx%d YUYV frame: %.3f ms on this machine (%.1f%% of one core at 30 fps)\n", W, H,
           ms / frames, ms / frames * 30 / 10);
}

int main(void)
{
    testThresholdScale();
    testArchAccuracy();
    testSearchWindow();
    testFlatAndSagging();
    testTooBright();
    testFilter();
    testTracker();
    testAgainstFloodFill();
    benchmark();
    if (s_failures) {
        printf("FAILED: %d check(s)\n", s_failures);
        return EXIT_FAILURE;
    }
    printf("ALL PASSED\n");
    return EXIT_SUCCESS;
}
