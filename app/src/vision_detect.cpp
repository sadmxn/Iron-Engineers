// vision_detect.cpp - back markers and arch from one brightness image (see vision_detect.h).
//
// Why this is cheap: at a 2 ms exposure almost every pixel is dark. The frame is scanned 8 or
// 16 pixels at a time with plain 64-bit arithmetic that only answers "is anything in here
// bright?"; the answer is nearly always no, and those pixels cost a couple of instructions.
// Only the few bright pixels are looked at one by one. They are collected as row segments
// ("runs"), runs that touch are joined into dots, dots that sit close together are joined into
// markers. Everything lives in fixed-size tables: no allocation, and a frame full of glare
// stops at the table limit instead of taking longer and longer.
#include "vision_detect.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

const int kMaxRuns = 4096;        // bright row segments in one frame
const int kMaxBlobs = 2048;       // connected bright regions
const int kMaxDots = 256;         // regions of dot size
const int kMinGroupArea = 8;      // px: a marker smaller than this in total is a noise speck
const float kMinSpanPx = 40.0f;   // end joints closer together than this are not a torso
const float kMaxArchDeg = 100.0f; // a bend beyond this means the joints are not a back

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
const bool kLittleEndian = true;
#else
const bool kLittleEndian = false;
#endif

// Each 8-byte word is treated as four 16-bit lanes with a brightness byte in the low half.
// Adding (256 - cut) to a lane carries into bit 8 exactly when that brightness is >= cut.
const uint64_t kLaneMask = 0x00FF00FF00FF00FFull;
const uint64_t kLaneCarry = 0x0100010001000100ull;
const uint64_t kLaneOnes = 0x0001000100010001ull;

struct Run {
    uint16_t y, x0, x1;           // row and columns [x0, x1)
    uint16_t blob;
};

struct Blob {
    int parent;                   // union-find: a blob is a root when parent is its own index
    int area;
    uint32_t weight;              // sum of (brightness - cut + 1) over its pixels
    uint64_t wx, wy;              // weighted coordinate sums, for a sub-pixel centre
    int dot;                      // index into s_dots once accepted as a dot, else -1
};

struct Dot {
    float x, y;
    int area;
    uint32_t weight;
    int parent;                   // union-find over dots, for grouping into markers
};

struct Group {
    double sx, sy, weight;
    int area, count, maxDot;
    float minX, maxX, minY, maxY;
};

struct Scan {
    int cut;                      // brightness byte a pixel must reach
    uint64_t add;                 // (256 - cut) in every lane
    int runCount, blobCount;
    int prevBegin, prevEnd;       // runs of the row directly above
    int brightPixels;
};

Run s_runs[kMaxRuns];
Blob s_blobs[kMaxBlobs];
Dot s_dots[kMaxDots];
Group s_groups[kMaxDots];
VisionMarker s_found[kMaxDots];

int blobRoot(int i)
{
    while (s_blobs[i].parent != i) {
        s_blobs[i].parent = s_blobs[s_blobs[i].parent].parent;
        i = s_blobs[i].parent;
    }
    return i;
}

int dotRoot(int i)
{
    while (s_dots[i].parent != i) {
        s_dots[i].parent = s_dots[s_dots[i].parent].parent;
        i = s_dots[i].parent;
    }
    return i;
}

// Record the bright row segment [x0, x1) of row y and join it to every segment of the row
// above that it touches, diagonals included. False = tables full.
bool addRun(Scan& s, int y, int x0, int x1, uint32_t weight, uint64_t wx)
{
    if (s.runCount == kMaxRuns) return false;

    int blob = -1;
    while (s.prevBegin < s.prevEnd && s_runs[s.prevBegin].x1 < x0)
        s.prevBegin++;                               // entirely to the left: done with it
    for (int k = s.prevBegin; k < s.prevEnd && s_runs[k].x0 <= x1; k++) {
        int other = blobRoot(s_runs[k].blob);
        if (blob < 0) {
            blob = other;
        } else if (other != blob) {                  // two regions meet: merge into one
            int keep = std::min(blob, other), drop = std::max(blob, other);
            s_blobs[drop].parent = keep;
            s_blobs[keep].area += s_blobs[drop].area;
            s_blobs[keep].weight += s_blobs[drop].weight;
            s_blobs[keep].wx += s_blobs[drop].wx;
            s_blobs[keep].wy += s_blobs[drop].wy;
            blob = keep;
        }
    }
    if (blob < 0) {
        if (s.blobCount == kMaxBlobs) return false;
        blob = s.blobCount++;
        s_blobs[blob] = { blob, 0, 0, 0, 0, -1 };
    }

    Blob& b = s_blobs[blob];
    b.area += x1 - x0;
    b.weight += weight;
    b.wx += wx;
    b.wy += (uint64_t)weight * (uint64_t)y;
    s_runs[s.runCount++] = { (uint16_t)y, (uint16_t)x0, (uint16_t)x1, (uint16_t)blob };
    return true;
}

// Collect the bright runs of columns [x0, x1) in one row. False = tables full.
bool scanRow(Scan& s, const uint8_t* row, int step, int y, int x0, int x1)
{
    const int cut = s.cut;
    bool inRun = false;
    int start = 0;
    uint32_t weight = 0;
    uint64_t wx = 0;

    auto pixel = [&](int x) -> bool {
        int v = row[x * step];
        if (v >= cut) {
            if (!inRun) {
                inRun = true;
                start = x;
                weight = 0;
                wx = 0;
            }
            uint32_t w = (uint32_t)(v - cut + 1);
            weight += w;
            wx += (uint64_t)w * (uint64_t)x;
            s.brightPixels++;
        } else if (inRun) {
            inRun = false;
            return addRun(s, y, start, x, weight, wx);
        }
        return true;
    };

    int x = x0;
    if (kLittleEndian && (step == 1 || step == 2)) {
        // Two words (16 bytes) per step. The loop stops one block short of the row's end so
        // the 16-byte read can never run past the last brightness byte of the frame.
        const int block = 16 / step;
        for (; x + block < x1; x += block) {
            const uint8_t* p = row + x * step;
            uint64_t a, b;
            memcpy(&a, p, 8);
            memcpy(&b, p + 8, 8);
            uint64_t hit = ((a & kLaneMask) + s.add) | ((b & kLaneMask) + s.add);
            if (step == 1)                           // grey: the odd bytes are pixels too
                hit |= (((a >> 8) & kLaneMask) + s.add) | (((b >> 8) & kLaneMask) + s.add);
            if ((hit & kLaneCarry) == 0) {           // all dark: the usual case
                if (inRun) {
                    inRun = false;
                    if (!addRun(s, y, start, x, weight, wx)) return false;
                }
                continue;
            }
            for (int i = 0; i < block; i++)
                if (!pixel(x + i)) return false;
        }
    }
    for (; x < x1; x++)
        if (!pixel(x)) return false;
    if (inRun && !addRun(s, y, start, x1, weight, wx)) return false;
    return true;
}

} // namespace

int lumaCutFor(int threshold)
{
    // The old pipeline thresholded OpenCV's YUYV-to-BGR output, which maps the camera's
    // brightness range 16..235 onto 0..255. Undo that so "205" still means the same brightness.
    int cut = 16 + (threshold * 219 + 127) / 255;
    return std::clamp(cut, 1, 255);
}

bool measureArch(const VisionMarker* j, int count, float* deg, float* depthPx, int* apex)
{
    if (count < 3) return false;
    float x0 = j[0].x, y0 = j[0].y, x1 = j[count - 1].x, y1 = j[count - 1].y;
    float dx = x1 - x0, dy = y1 - y0;
    float len = std::hypot(dx, dy);
    if (len < kMinSpanPx) return false;

    // Height of each inner joint above the line through the end joints. With the joints
    // ordered left to right, "above" is toward the top of the picture. A back lying along the
    // picture's vertical axis has no up side, so there the distance alone is used.
    bool alongX = std::fabs(dx) >= std::fabs(dy);
    float best = -1e9f;
    int k = 1;
    for (int i = 1; i + 1 < count; i++) {
        float h = (dy * (j[i].x - x0) - dx * (j[i].y - y0)) / len;
        if (!alongX) h = std::fabs(h);
        if (h > best) {
            best = h;
            k = i;
        }
    }
    *apex = k;
    if (best <= 0.0f) {                              // flat, or sagging below the line
        *deg = 0.0f;
        *depthPx = 0.0f;
        return true;
    }
    float a = std::atan2(y0 - j[k].y, x0 - j[k].x);
    float b = std::atan2(y1 - j[k].y, x1 - j[k].x);
    float angle = std::fmod(std::fabs((a - b) * 180.0f / (float)M_PI), 360.0f);
    angle = std::min(angle, 360.0f - angle);
    float bend = 180.0f - angle;
    if (bend > kMaxArchDeg) return false;
    *deg = bend;
    *depthPx = best;
    return true;
}

void detectMarkers(const LumaImage& img, const DetectParams& p, DetectResult* out, uint8_t* maskOut)
{
    *out = DetectResult{};
    out->apexIndex = -1;
    if (maskOut)
        memset(maskOut, 0, (size_t)img.width * (size_t)img.height);
    if (img.data == nullptr || img.width <= 0 || img.height <= 0 || img.width > 65535 ||
        img.height > 65535)
        return;

    int rx0 = 0, ry0 = 0, rx1 = img.width, ry1 = img.height;
    if (p.roiX1 > p.roiX0 && p.roiY1 > p.roiY0) {
        rx0 = std::clamp(p.roiX0, 0, img.width);
        rx1 = std::clamp(p.roiX1, 0, img.width);
        ry0 = std::clamp(p.roiY0, 0, img.height);
        ry1 = std::clamp(p.roiY1, 0, img.height);
    }

    // ---- 1. bright runs, joined into connected regions
    Scan s = {};
    s.cut = lumaCutFor(p.threshold);
    s.add = (uint64_t)(256 - s.cut) * kLaneOnes;
    int lastRow = -2, lastRowBegin = 0;              // newest row that produced runs
    bool full = false;
    for (int y = ry0; y < ry1; y++) {
        int rowBegin = s.runCount;
        s.prevBegin = (lastRow == y - 1) ? lastRowBegin : rowBegin;
        s.prevEnd = rowBegin;
        if (!scanRow(s, img.data + (size_t)y * (size_t)img.stride, img.pixelStep, y, rx0, rx1)) {
            full = true;
            break;
        }
        if (s.runCount > rowBegin) {
            lastRow = y;
            lastRowBegin = rowBegin;
        }
    }
    out->brightPixels = s.brightPixels;

    // ---- 2. regions of dot size become dots
    int dotCount = 0;
    for (int i = 0; i < s.blobCount && !full; i++) {
        Blob& b = s_blobs[i];
        if (b.parent != i || b.area < p.minArea || b.area > p.maxArea) continue;
        if (dotCount == kMaxDots) {
            full = true;
            break;
        }
        b.dot = dotCount;
        s_dots[dotCount] = { (float)((double)b.wx / b.weight), (float)((double)b.wy / b.weight),
                             b.area, b.weight, dotCount };
        dotCount++;
    }
    if (maskOut) {
        for (int i = 0; i < s.runCount; i++) {
            const Run& r = s_runs[i];
            bool accepted = !full && s_blobs[blobRoot(r.blob)].dot >= 0;
            memset(maskOut + (size_t)r.y * (size_t)img.width + r.x0, accepted ? 255 : 90,
                   (size_t)(r.x1 - r.x0));
        }
    }
    if (full) {
        out->tooBright = true;
        return;
    }

    // ---- 3. dots closer than groupPx are one marker (one piece of tape)
    float reach = (float)std::max(1, p.groupPx);
    for (int i = 1; i < dotCount; i++) {
        for (int k = 0; k < i; k++) {
            float dx = s_dots[i].x - s_dots[k].x, dy = s_dots[i].y - s_dots[k].y;
            if (dx * dx + dy * dy > reach * reach) continue;
            int a = dotRoot(i), b = dotRoot(k);
            if (a != b) s_dots[std::max(a, b)].parent = std::min(a, b);
        }
    }
    for (int i = 0; i < dotCount; i++)
        s_groups[i] = { 0, 0, 0, 0, 0, 0, 1e9f, -1e9f, 1e9f, -1e9f };
    for (int i = 0; i < dotCount; i++) {
        const Dot& d = s_dots[i];
        Group& g = s_groups[dotRoot(i)];
        g.sx += (double)d.x * d.weight;
        g.sy += (double)d.y * d.weight;
        g.weight += d.weight;
        g.area += d.area;
        g.count++;
        g.maxDot = std::max(g.maxDot, d.area);
        g.minX = std::min(g.minX, d.x);
        g.maxX = std::max(g.maxX, d.x);
        g.minY = std::min(g.minY, d.y);
        g.maxY = std::max(g.maxY, d.y);
    }

    // ---- 4. markers: narrow ones are back joints, wide ones (tape, leftover glare) are ignored
    int found = 0, backCount = 0;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    for (int i = 0; i < dotCount; i++) {
        const Group& g = s_groups[i];
        if (g.count == 0 || g.count < p.minDots || g.area < kMinGroupArea) continue;
        float width = std::max(g.maxX - g.minX, g.maxY - g.minY) +
                      2.0f * (float)std::sqrt(g.maxDot / M_PI);
        VisionMarker m = { (float)(g.sx / g.weight), (float)(g.sy / g.weight), g.area, g.count,
                           width, width <= (float)p.dotSizePx };
        if (m.isBack) {
            backCount++;
            minX = std::min(minX, m.x);
            maxX = std::max(maxX, m.x);
            minY = std::min(minY, m.y);
            maxY = std::max(maxY, m.y);
        }
        s_found[found++] = m;
    }

    // Back joints first, in order along the body (lying on the bench: left to right); then
    // the ignored markers, biggest first.
    bool alongX = (maxX - minX) >= (maxY - minY);
    std::sort(s_found, s_found + found, [alongX](const VisionMarker& a, const VisionMarker& b) {
        if (a.isBack != b.isBack) return a.isBack;
        if (!a.isBack) return a.area > b.area;
        return alongX ? a.x < b.x : a.y < b.y;
    });
    out->markerCount = std::min(found, VISION_MAX_MARKERS);
    for (int i = 0; i < out->markerCount; i++)
        out->markers[i] = s_found[i];
    out->backCount = backCount;

    // ---- 5. the arch, if every back dot in the picture is taken as a joint
    if (backCount >= 3 && backCount <= JointTracker::kMaxJoints) {
        out->archMeasured = measureArch(out->markers, backCount, &out->archDeg, &out->archDepthPx,
                                        &out->apexIndex);
        if (out->archMeasured)
            out->jointCount = backCount;
        else
            out->apexIndex = -1;
    }
}

void JointTracker::reset()
{
    m_count = 0;
    m_missRun = 0;
}

bool JointTracker::update(DetectResult* found, float gatePx)
{
    int candidates = std::min(found->backCount, found->markerCount);
    if (m_count == 0) {
        // Nothing followed yet: start when all the back dots in view make a plausible back.
        if (found->archMeasured) {
            m_count = found->jointCount;
            for (int i = 0; i < m_count; i++) {
                m_x[i] = found->markers[i].x;
                m_y[i] = found->markers[i].y;
            }
            m_missRun = 0;
        }
        return found->archMeasured;
    }

    // Each joint is the nearest unclaimed dot within gatePx of where that joint was last seen.
    int pick[kMaxJoints] = {};
    bool claimed[VISION_MAX_MARKERS] = {};
    bool all = true;
    for (int j = 0; j < m_count && all; j++) {
        int best = -1;
        float bestD2 = gatePx * gatePx;
        for (int i = 0; i < candidates; i++) {
            float dx = found->markers[i].x - m_x[j], dy = found->markers[i].y - m_y[j];
            float d2 = dx * dx + dy * dy;
            if (!claimed[i] && d2 <= bestD2) {
                best = i;
                bestD2 = d2;
            }
        }
        if (best < 0) {
            all = false;
        } else {
            claimed[best] = true;
            pick[j] = best;
        }
    }

    VisionMarker joints[kMaxJoints] = {};
    float deg = 0, depth = 0;
    int apex = -1;
    if (all) {
        for (int j = 0; j < m_count; j++)
            joints[j] = found->markers[pick[j]];
        all = measureArch(joints, m_count, &deg, &depth, &apex);
    }
    if (!all) {                                      // a joint is hidden: skip this frame
        found->archMeasured = false;
        found->jointCount = 0;
        found->apexIndex = -1;
        if (++m_missRun > kHoldFrames) m_count = 0;  // gone too long: find the back afresh
        return false;
    }

    // Joints to the front (in body order), then the dots that were left out, then the rest.
    VisionMarker reordered[VISION_MAX_MARKERS];
    int n = 0;
    for (int j = 0; j < m_count; j++)
        reordered[n++] = joints[j];
    for (int i = 0; i < found->markerCount; i++)
        if (i >= candidates || !claimed[i]) reordered[n++] = found->markers[i];
    std::copy(reordered, reordered + n, found->markers);
    found->jointCount = m_count;
    found->archMeasured = true;
    found->archDeg = deg;
    found->archDepthPx = depth;
    found->apexIndex = apex;
    for (int j = 0; j < m_count; j++) {
        m_x[j] = joints[j].x;
        m_y[j] = joints[j].y;
    }
    m_missRun = 0;
    return true;
}

void ArchFilter::reset()
{
    m_count = m_next = 0;
    m_goodRun = m_missRun = 0;
    m_valid = false;
    m_value = 0.0f;
}

void ArchFilter::update(bool measured, float deg)
{
    if (!measured) {
        m_goodRun = 0;
        if (++m_missRun > kHoldFrames) {             // gone too long: forget the old arch
            m_valid = false;
            m_count = m_next = 0;
        }
        return;
    }
    m_missRun = 0;
    m_recent[m_next] = deg;
    m_next = (m_next + 1) % kWindow;
    if (m_count < kWindow) m_count++;
    if (++m_goodRun >= kAcquireFrames) m_valid = true;

    float sorted[kWindow];                           // insertion sort: at most kWindow values
    for (int i = 0; i < m_count; i++) {
        int k = i;
        for (; k > 0 && sorted[k - 1] > m_recent[i]; k--)
            sorted[k] = sorted[k - 1];
        sorted[k] = m_recent[i];
    }
    m_value = (m_count % 2) ? sorted[m_count / 2]
                            : 0.5f * (sorted[m_count / 2 - 1] + sorted[m_count / 2]);
}
