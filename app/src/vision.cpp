// vision.cpp - colour-coded retroreflective marker tracking with a live, tunable browser feed.
// Red tape = bar (zone reported), white tape = rack, white dots = back (arch measured).
// Same detection as tools/vision_test.py, so tuning done with tools/vision_live.py carries over.
#include "vision.h"
#include "hal/camera.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

using Clock = std::chrono::steady_clock;

static const int kMinGroupArea = 8;   // px: a marker smaller than this in total is a noise speck
static const int kRedMargin = 40;     // red must also be this much brighter than max(G, B)
static const int kClipLevel = 250;    // every channel above this: saturated, colour unreliable

// Settings that can be changed while running (from the live feed page or the C API).
struct Tuning {
    int threshold = 200;
    int exposure = 20;                // 100 us units
    int groupPx = 15;
    int dotSizePx = 25;
    float redRatio = 1.5f;
    bool mask = false;                // live feed shows the dot mask instead of the camera
    bool spine = true;                // draw the back skeleton
    bool info = false;                // print each marker's colour ratio and width
};

static VisionConfig s_config;         // fixed settings, read-only once the thread starts
static std::string s_settingsPath;
static std::thread s_thread;
static std::atomic<bool> s_running{false};

static std::mutex s_mutex;            // protects everything below
static VisionState s_latest;
static Tuning s_tune;
static bool s_zonesSet = false;
static float s_rackLineY = 0, s_chestLineY = 0;
static std::string s_overlayPath;     // non-empty = save the next frame

// Live feed: the vision thread hands its newest frame to the stream thread, which draws the
// overlay, encodes JPEG and sends it to every connected browser. Frames are only copied while
// at least one browser is watching, so the stream costs nothing when nobody looks.
static std::thread s_streamThread;
static std::mutex s_streamMutex;      // protects the two below
static cv::Mat s_streamFrame;
static VisionState s_streamState;
static std::atomic<int> s_streamClients{0};

struct Point2 { float x, y; };

// ---------------------------------------------------------------- detection

// Retroreflective tape is made of tiny prism cells, so at a short exposure each piece of tape
// shows up as a patch of separate dots. Step 1 finds the dots in the brightest colour channel
// (so red tape counts as bright as white) and records each dot's mean colour; blobs bigger
// than maxArea (ring-light glare, lamps) are rejected. Step 2 groups dots closer than groupPx
// into one marker per piece of tape. Step 3 gives each marker a role from its colour and size.
// If maskOut is given, it receives the image of accepted dots (for the mask view).
static std::vector<VisionMarker> findMarkers(const cv::Mat& bgr, const Tuning& t, cv::Mat* maskOut)
{
    const VisionConfig& c = s_config;
    cv::Mat ch[3], bright;
    cv::split(bgr, ch);
    cv::max(ch[0], ch[1], bright);
    cv::max(bright, ch[2], bright);

    cv::Mat bin, labels, stats, centroids;
    cv::threshold(bright, bin, t.threshold, 255, cv::THRESH_BINARY);
    int n = cv::connectedComponentsWithStats(bin, labels, stats, centroids, 8, CV_32S);

    struct Dot { float x, y; int area; double b, g, r; };
    std::vector<Dot> dots;
    std::vector<int> dotIndex(n, -1);
    for (int i = 1; i < n; i++) {                        // label 0 is the background
        int area = stats.at<int>(i, cv::CC_STAT_AREA);
        if (area < c.minArea || area > c.maxArea) continue;
        dotIndex[i] = (int)dots.size();
        dots.push_back({ (float)centroids.at<double>(i, 0), (float)centroids.at<double>(i, 1),
                         area, 0, 0, 0 });
    }
    if (maskOut)
        maskOut->create(bgr.size(), CV_8UC1);

    for (int y = 0; y < labels.rows; y++) {              // mean colour of each dot (+ mask)
        const int* lab = labels.ptr<int>(y);
        const cv::Vec3b* px = bgr.ptr<cv::Vec3b>(y);
        uchar* m = maskOut ? maskOut->ptr<uchar>(y) : nullptr;
        for (int x = 0; x < labels.cols; x++) {
            int k = lab[x] > 0 ? dotIndex[lab[x]] : -1;
            if (m) m[x] = k >= 0 ? 255 : 0;
            if (k < 0) continue;
            dots[k].b += px[x][0];
            dots[k].g += px[x][1];
            dots[k].r += px[x][2];
        }
    }
    if (dots.empty())
        return {};
    for (Dot& d : dots) {
        d.b /= d.area;
        d.g /= d.area;
        d.r /= d.area;
    }

    // Dots within groupPx of each other overlap on this canvas and end up in one component.
    cv::Mat canvas = cv::Mat::zeros(bgr.size(), CV_8UC1), groupLabels;
    int radius = std::max(1, t.groupPx / 2);
    for (const Dot& d : dots)
        cv::circle(canvas, cv::Point(cvRound(d.x), cvRound(d.y)), radius, cv::Scalar(255), cv::FILLED);
    int groups = cv::connectedComponents(canvas, groupLabels, 8, CV_32S);

    struct Group {
        double sx = 0, sy = 0, sb = 0, sg = 0, sr = 0;
        int area = 0, count = 0, maxDot = 0;
        float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    };
    std::vector<Group> g(groups);
    for (const Dot& d : dots) {
        Group& gr = g[groupLabels.at<int>(cvRound(d.y), cvRound(d.x))];
        gr.sx += (double)d.x * d.area;
        gr.sy += (double)d.y * d.area;
        gr.sb += d.b * d.area;
        gr.sg += d.g * d.area;
        gr.sr += d.r * d.area;
        gr.area += d.area;
        gr.count++;
        gr.maxDot = std::max(gr.maxDot, d.area);
        gr.minX = std::min(gr.minX, d.x);
        gr.maxX = std::max(gr.maxX, d.x);
        gr.minY = std::min(gr.minY, d.y);
        gr.maxY = std::max(gr.maxY, d.y);
    }

    std::vector<VisionMarker> markers;
    for (int i = 1; i < groups; i++) {
        const Group& gr = g[i];
        if (gr.count < c.minDots || gr.area < kMinGroupArea) continue;
        double b = gr.sb / gr.area, gg = gr.sg / gr.area, r = gr.sr / gr.area;
        double other = std::max(b, gg);
        bool clipped = std::min({ b, gg, r }) >= kClipLevel;
        bool red = !clipped && r >= t.redRatio * other && r - other >= kRedMargin;
        float width = std::max(gr.maxX - gr.minX, gr.maxY - gr.minY) +
                      2.0f * (float)std::sqrt(gr.maxDot / M_PI);
        MarkerRole role = red ? MARKER_BAR : (width <= t.dotSizePx ? MARKER_BACK : MARKER_RACK);
        float ratio = (float)(r / std::max(1.0, other));
        markers.push_back({ (float)(gr.sx / gr.area), (float)(gr.sy / gr.area), gr.area, gr.count,
                            width, role, clipped, ratio });
    }
    return markers;
}

// Back joints ordered along the body (lying on the bench: left to right).
static std::vector<Point2> orderSpine(const std::vector<VisionMarker>& markers)
{
    std::vector<Point2> pts;
    for (const VisionMarker& m : markers)
        if (m.role == MARKER_BACK) pts.push_back({ m.x, m.y });
    if (pts.size() < 2) return pts;
    auto [minX, maxX] = std::minmax_element(pts.begin(), pts.end(),
                                            [](const Point2& a, const Point2& b) { return a.x < b.x; });
    auto [minY, maxY] = std::minmax_element(pts.begin(), pts.end(),
                                            [](const Point2& a, const Point2& b) { return a.y < b.y; });
    bool alongX = (maxX->x - minX->x) >= (maxY->y - minY->y);
    std::sort(pts.begin(), pts.end(), [alongX](const Point2& a, const Point2& b) {
        return alongX ? a.x < b.x : a.y < b.y;
    });
    return pts;
}

// Arch of an ordered spine. Depth = how far the most curved joint sits from the line joining the
// two end joints; bend = 180 minus the angle at that joint between the two ends (0 = flat back).
static bool archOf(const std::vector<Point2>& j, float* deg, float* depth, int* apex)
{
    if (j.size() < 3) return false;
    float x0 = j.front().x, y0 = j.front().y, x1 = j.back().x, y1 = j.back().y;
    float len = std::hypot(x1 - x0, y1 - y0);
    if (len < 1.0f) len = 1.0f;
    float best = -1.0f;
    int k = 1;
    for (size_t i = 1; i + 1 < j.size(); i++) {
        float d = std::fabs((x1 - x0) * (y0 - j[i].y) - (x0 - j[i].x) * (y1 - y0)) / len;
        if (d > best) { best = d; k = (int)i; }
    }
    float a = std::atan2(y0 - j[k].y, x0 - j[k].x);
    float b = std::atan2(y1 - j[k].y, x1 - j[k].x);
    float angle = std::fmod(std::fabs((a - b) * 180.0f / (float)M_PI), 360.0f);
    angle = std::min(angle, 360.0f - angle);
    *deg = 180.0f - angle;
    *depth = best;
    *apex = k;
    return true;
}

static BarZone zoneFor(float barY, bool zonesSet, float rackY, float chestY)
{
    if (!zonesSet) return ZONE_UNKNOWN;
    if (barY < rackY) return ZONE_ABOVE_RACK;   // image y grows downward
    if (barY > chestY) return ZONE_BELOW_CHEST;
    return ZONE_MID;
}

// ---------------------------------------------------------------- overlay

static cv::Mat drawOverlay(const cv::Mat& base, const VisionState& st, bool zonesSet, float rackY,
                           float chestY, const Tuning& t)
{
    cv::Mat img;
    if (base.channels() == 1)
        cv::cvtColor(base, img, cv::COLOR_GRAY2BGR);
    else
        img = base.clone();
    const cv::Scalar white(255, 255, 255), red(0, 0, 255), yellow(0, 255, 255);

    if (zonesSet) {
        cv::line(img, cv::Point(0, cvRound(rackY)), cv::Point(img.cols, cvRound(rackY)),
                 cv::Scalar(255, 200, 0), 2);
        cv::putText(img, "rack line", cv::Point(5, cvRound(rackY) - 5), cv::FONT_HERSHEY_SIMPLEX,
                    0.5, cv::Scalar(255, 200, 0), 1);
        cv::line(img, cv::Point(0, cvRound(chestY)), cv::Point(img.cols, cvRound(chestY)),
                 cv::Scalar(0, 200, 255), 2);
        cv::putText(img, "chest line", cv::Point(5, cvRound(chestY) - 5), cv::FONT_HERSHEY_SIMPLEX,
                    0.5, cv::Scalar(0, 200, 255), 1);
    }

    std::vector<VisionMarker> markers(st.markers, st.markers + st.markerCount);
    for (const VisionMarker& m : markers) {
        cv::Point p(cvRound(m.x), cvRound(m.y));
        if (m.role == MARKER_RACK) {
            int h = std::max(10, cvRound(m.width / 2) + 4);
            cv::rectangle(img, p - cv::Point(h, h), p + cv::Point(h, h), white, 2);
            cv::putText(img, "rack", p + cv::Point(h + 4, 0), cv::FONT_HERSHEY_SIMPLEX, 0.5, white, 1);
        }
        if (m.clipped)
            cv::putText(img, "CLIP", p + cv::Point(-14, -18), cv::FONT_HERSHEY_SIMPLEX, 0.4,
                        cv::Scalar(255, 0, 255), 1);
        if (t.info) {
            char txt[48];
            snprintf(txt, sizeof txt, "R/GB %.2f w%.0f", m.colorRatio, m.width);
            cv::putText(img, txt, p + cv::Point(-30, 30), cv::FONT_HERSHEY_SIMPLEX, 0.4, white, 1);
        }
    }

    std::vector<Point2> joints = orderSpine(markers);         // back skeleton
    if (t.spine)
        for (size_t i = 1; i < joints.size(); i++)
            cv::line(img, cv::Point(cvRound(joints[i - 1].x), cvRound(joints[i - 1].y)),
                     cv::Point(cvRound(joints[i].x), cvRound(joints[i].y)), yellow, 3, cv::LINE_AA);
    for (const Point2& j : joints)
        cv::circle(img, cv::Point(cvRound(j.x), cvRound(j.y)), t.spine ? 7 : 6,
                   t.spine ? red : yellow, t.spine ? cv::FILLED : 1, cv::LINE_AA);

    static const char* zoneNames[] = { "unknown", "above rack", "mid", "below chest" };
    if (st.barValid) {
        cv::Point p(cvRound(st.barX), cvRound(st.barY));
        cv::circle(img, p, 16, red, 3);
        cv::putText(img, std::string("BAR ") + zoneNames[st.barZone], p + cv::Point(20, 6),
                    cv::FONT_HERSHEY_SIMPLEX, 0.6, red, 2);
    }

    char line1[160], line2[160], arch[48] = "";
    snprintf(line1, sizeof line1, "%.1f fps  thr %d  exp %d  group %d  dot<= %d  red>= %.1f%s",
             st.fps, t.threshold, t.exposure, t.groupPx, t.dotSizePx, t.redRatio,
             t.mask ? "  [MASK]" : "");
    if (st.archValid)
        snprintf(arch, sizeof arch, "arch %.0f deg / %.0f px", st.archDeg, st.archDepthPx);
    snprintf(line2, sizeof line2, "bar: %s   rack: %d   back: %d   %s",
             st.barValid ? zoneNames[st.barZone] : "NOT FOUND", st.rackCount, st.backCount, arch);
    cv::rectangle(img, cv::Point(0, 0), cv::Point(img.cols, 46), cv::Scalar(0, 0, 0), cv::FILLED);
    cv::putText(img, line1, cv::Point(8, 18), cv::FONT_HERSHEY_SIMPLEX, 0.48, white, 1);
    cv::putText(img, line2, cv::Point(8, 38), cv::FONT_HERSHEY_SIMPLEX, 0.48,
                st.barValid ? yellow : cv::Scalar(0, 128, 255), 1);
    return img;
}

static void saveOverlay(const std::string& path, const cv::Mat& bgr, const VisionState& st,
                        bool zonesSet, float rackY, float chestY, const Tuning& t)
{
    Tuning noMask = t;
    noMask.mask = false;
    cv::Mat img = drawOverlay(bgr, st, zonesSet, rackY, chestY, noMask);
    if (cv::imwrite(path, img))
        printf("vision: saved %s\n", path.c_str());
    else
        fprintf(stderr, "vision: could not save %s\n", path.c_str());
}

// ---------------------------------------------------------------- settings file

static void loadSettings(VisionConfig& c)
{
    if (s_settingsPath.empty()) return;
    FILE* f = fopen(s_settingsPath.c_str(), "r");
    if (!f) return;
    char key[32];
    double v;
    while (fscanf(f, " %31[^=]=%lf", key, &v) == 2) {
        if (strcmp(key, "threshold") == 0) c.threshold = (int)v;
        else if (strcmp(key, "exposure") == 0) c.exposure100us = (int)v;
        else if (strcmp(key, "group") == 0) c.groupPx = (int)v;
        else if (strcmp(key, "dot") == 0) c.dotSizePx = (int)v;
        else if (strcmp(key, "red") == 0) c.redRatio = (float)v;
        else if (strcmp(key, "rack") == 0) { s_rackLineY = (float)v; s_zonesSet = true; }
        else if (strcmp(key, "chest") == 0) { s_chestLineY = (float)v; s_zonesSet = true; }
    }
    fclose(f);
    printf("vision: loaded settings from %s\n", s_settingsPath.c_str());
}

static bool saveSettings(void)
{
    if (s_settingsPath.empty()) return false;
    Tuning t;
    bool zonesSet;
    float rackY, chestY;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        t = s_tune;
        zonesSet = s_zonesSet;
        rackY = s_rackLineY;
        chestY = s_chestLineY;
    }
    FILE* f = fopen(s_settingsPath.c_str(), "w");
    if (!f) {
        perror("vision: save settings");
        return false;
    }
    fprintf(f, "threshold=%d\nexposure=%d\ngroup=%d\ndot=%d\nred=%.2f\n", t.threshold, t.exposure,
            t.groupPx, t.dotSizePx, t.redRatio);
    if (zonesSet)
        fprintf(f, "rack=%d\nchest=%d\n", (int)rackY, (int)chestY);
    fclose(f);
    printf("vision: saved settings to %s\n", s_settingsPath.c_str());
    return true;
}

// ---------------------------------------------------------------- thread

static void visionThread(void)
{
    // Sized for up to 1080p colour: if the camera ignores the requested size and delivers
    // something bigger, frames still fit.
    std::vector<uint8_t> buf(std::max((size_t)s_config.width * s_config.height * 3,
                                      (size_t)1920 * 1080 * 3));
    Clock::time_point windowStart = Clock::now();
    int windowFrames = 0, failures = 0;
    double procMsSum = 0;
    float fps = 0, procMs = 0;
    cv::Mat mask;

    while (s_running) {
        int w = 0, h = 0;
        int64_t ts = 0;
        int rc = camera_grabBgr(buf.data(), (int)buf.size(), &w, &h, &ts);
        if (rc == 1) {                       // end of a replay file
            printf("vision: end of video\n");
            std::lock_guard<std::mutex> lock(s_mutex);
            s_latest.cameraOk = false;
            s_latest.barValid = false;
            s_latest.barZone = ZONE_UNKNOWN;
            break;
        }
        if (rc != 0) {
            if (++failures >= 30) {          // about 1 s without frames
                std::lock_guard<std::mutex> lock(s_mutex);
                s_latest.cameraOk = false;
                s_latest.barValid = false;
                s_latest.barZone = ZONE_UNKNOWN;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            continue;
        }
        failures = 0;

        Tuning t;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            t = s_tune;
        }
        bool watching = s_streamClients > 0;

        Clock::time_point t0 = Clock::now();
        cv::Mat bgr(h, w, CV_8UC3, buf.data());    // wraps the buffer, no copy
        std::vector<VisionMarker> markers = findMarkers(bgr, t, watching && t.mask ? &mask : nullptr);

        // The bar is the biggest red marker.
        const VisionMarker* bar = nullptr;
        int rackCount = 0, backCount = 0;
        for (const VisionMarker& m : markers) {
            if (m.role == MARKER_RACK) rackCount++;
            if (m.role == MARKER_BACK) backCount++;
            if (m.role == MARKER_BAR &&
                (!bar || m.dots > bar->dots || (m.dots == bar->dots && m.area > bar->area)))
                bar = &m;
        }
        float archDeg = 0, archDepth = 0;
        int apex = 0;
        bool archValid = archOf(orderSpine(markers), &archDeg, &archDepth, &apex);

        procMsSum += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        windowFrames++;
        double windowSec = std::chrono::duration<double>(Clock::now() - windowStart).count();
        if (windowSec >= 1.0) {
            fps = (float)(windowFrames / windowSec);
            procMs = (float)(procMsSum / windowFrames);
            windowStart = Clock::now();
            windowFrames = 0;
            procMsSum = 0;
        }

        VisionState st = {};
        st.timestampMs = ts;
        st.markerCount = (int)std::min(markers.size(), (size_t)VISION_MAX_MARKERS);
        for (int i = 0; i < st.markerCount; i++)
            st.markers[i] = markers[i];
        st.barValid = bar != nullptr;
        if (bar) {
            st.barX = bar->x;
            st.barY = bar->y;
        }
        st.rackCount = rackCount;
        st.backCount = backCount;
        st.archValid = archValid;
        st.archDeg = archDeg;
        st.archDepthPx = archDepth;
        st.fps = fps;
        st.procMs = procMs;
        st.cameraOk = true;

        std::string overlayPath;
        bool zonesSet;
        float rackY, chestY;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            zonesSet = s_zonesSet;
            rackY = s_rackLineY;
            chestY = s_chestLineY;
            st.barZone = st.barValid ? zoneFor(st.barY, zonesSet, rackY, chestY) : ZONE_UNKNOWN;
            s_latest = st;
            overlayPath.swap(s_overlayPath);
        }

        if (watching) {                      // hand the frame to the live feed
            std::lock_guard<std::mutex> lock(s_streamMutex);
            if (t.mask && !mask.empty())
                mask.copyTo(s_streamFrame);
            else
                bgr.copyTo(s_streamFrame);
            s_streamState = st;
        }

        if (!overlayPath.empty())            // drawn outside the lock; it is slow
            saveOverlay(overlayPath, bgr, st, zonesSet, rackY, chestY, t);
    }
    s_running = false;
}

// ---------------------------------------------------------------- live feed (HTTP)

static const char kPage[] = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<title>vision live feed</title><style>
body{margin:0;background:#111;color:#ddd;font:14px sans-serif;text-align:center}
img{max-width:100%;cursor:crosshair;margin-top:6px}
table{margin:8px auto;border-collapse:collapse}td{padding:3px 8px}
button{padding:3px 10px;margin:0 2px}.v{min-width:56px;font-weight:bold;color:#fff}
kbd{background:#333;border-radius:3px;padding:0 4px;color:#aaa}
</style></head><body>
<img id="v" src="/stream" alt="live feed">
<p>Left-click the picture: rack line &middot; Right-click: chest line &middot;
the same keys as vision_live.py work here &middot; <span id="msg"></span></p>
<table id="t"></table>
<p><button onclick="toggle('mask')">mask view <kbd>m</kbd></button>
<button onclick="toggle('spine')">spine lines <kbd>p</kbd></button>
<button onclick="toggle('info')">colour info <kbd>i</kbd></button>
<button onclick="snap()">snapshot <kbd>s</kbd></button>
<button onclick="save()">save settings <kbd>w</kbd></button></p>
<script>
const rows=[['threshold','Threshold',10,'+','-'],['exposure','Exposure (100 us)',10,']','['],
 ['group','Grouping distance',2,'k','j'],['dot','Dot size (back if narrower)',5,'.',','],
 ['red','Red ratio',0.1,'r','e'],['rack','Rack line y',5,'2','1'],['chest','Chest line y',5,'4','3']];
let S={};
const v=document.getElementById('v'), t=document.getElementById('t'), msg=document.getElementById('msg');
t.innerHTML=rows.map(r=>`<tr><td style="text-align:right">${r[1]}</td>
 <td><button onclick="step('${r[0]}',-${r[2]})">&minus;</button> <kbd>${r[4]}</kbd></td>
 <td class="v" id="${r[0]}">-</td><td><kbd>${r[3]}</kbd> <button onclick="step('${r[0]}',${r[2]})">+</button></td></tr>`).join('');
function render(){ for(const r of rows){ const e=document.getElementById(r[0]); let x=S[r[0]];
  e.textContent = (x===undefined||x===null)?'not set':(r[0]==='red'?(+x).toFixed(1):x); } }
function refresh(){ fetch('/state').then(r=>r.json()).then(j=>{S=j;render();}).catch(()=>{}); }
function set(k,val){ fetch('/set?'+k+'='+val).then(refresh); }
function step(k,d){ let x=S[k]; if(x===undefined||x===null) x=(k==='rack'?150:k==='chest'?220:0);
  x=+x+d; if(k==='red') x=Math.round(x*10)/10; set(k,x); }
function toggle(k){ set(k, S[k]?0:1); }
function note(s){ msg.textContent=s; setTimeout(()=>{msg.textContent='';},3000); }
function snap(){ fetch('/snapshot').then(r=>r.text()).then(note); }
function save(){ fetch('/save').then(r=>r.text()).then(note); }
function yOf(e){ const b=v.getBoundingClientRect(); return Math.round((e.clientY-b.top)*v.naturalHeight/b.height); }
v.onclick=e=>set('rack',yOf(e));
v.oncontextmenu=e=>{ e.preventDefault(); set('chest',yOf(e)); };
const keys={'+':['threshold',10],'=':['threshold',10],'-':['threshold',-10],']':['exposure',10],
 '[':['exposure',-10],'k':['group',2],'j':['group',-2],'.':['dot',5],',':['dot',-5],'r':['red',0.1],
 'e':['red',-0.1],'1':['rack',-5],'2':['rack',5],'3':['chest',-5],'4':['chest',5]};
document.onkeydown=e=>{ const k=keys[e.key]; if(k){ step(k[0],k[1]); e.preventDefault(); return; }
  if(e.key==='m') toggle('mask'); else if(e.key==='p') toggle('spine'); else if(e.key==='i') toggle('info');
  else if(e.key==='s') snap(); else if(e.key==='w') save();
  else if(e.key==='f'){ document.fullscreenElement ? document.exitFullscreen() : v.requestFullscreen(); } };
setInterval(refresh,700); refresh();
</script></body></html>)HTML";

static bool sendAll(int fd, const void* data, size_t len)
{
    const char* p = static_cast<const char*>(data);
    while (len > 0) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n <= 0) return false;
        p += n;
        len -= (size_t)n;
    }
    return true;
}

static void sendText(int fd, const char* type, const std::string& body)
{
    char hdr[192];
    int n = snprintf(hdr, sizeof hdr,
                     "HTTP/1.0 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-cache\r\nConnection: close\r\n\r\n", type, body.size());
    if (sendAll(fd, hdr, (size_t)n))
        sendAll(fd, body.data(), body.size());
}

// Apply "key=value&key=value" from the page. Exposure is also sent to the camera.
static void applySettings(const char* query)
{
    int newExposure = -1;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", query);
    for (char* tok = strtok(buf, "&"); tok; tok = strtok(nullptr, "&")) {
        char* eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = '\0';
        const char* key = tok;
        double v = atof(eq + 1);
        std::lock_guard<std::mutex> lock(s_mutex);
        Tuning& t = s_tune;
        if (strcmp(key, "threshold") == 0) t.threshold = std::clamp((int)v, 0, 255);
        else if (strcmp(key, "exposure") == 0) newExposure = t.exposure = std::clamp((int)v, 1, 5000);
        else if (strcmp(key, "group") == 0) t.groupPx = std::clamp((int)v, 2, 80);
        else if (strcmp(key, "dot") == 0) t.dotSizePx = std::clamp((int)v, 5, 200);
        else if (strcmp(key, "red") == 0) t.redRatio = std::clamp((float)v, 1.0f, 5.0f);
        else if (strcmp(key, "mask") == 0) t.mask = v != 0;
        else if (strcmp(key, "spine") == 0) t.spine = v != 0;
        else if (strcmp(key, "info") == 0) t.info = v != 0;
        else if (strcmp(key, "rack") == 0 || strcmp(key, "chest") == 0) {
            float y = std::clamp((float)v, 0.0f, (float)(s_config.height - 1));
            if (!s_zonesSet) {               // first line placed: give the other a default
                s_rackLineY = std::max(0.0f, y - 70);
                s_chestLineY = std::min((float)(s_config.height - 1), y + 70);
                s_zonesSet = true;
            }
            if (key[0] == 'r') s_rackLineY = y; else s_chestLineY = y;
        }
    }
    if (newExposure > 0)
        camera_setExposure(newExposure);
}

static std::string stateJson(void)
{
    static const char* zoneNames[] = { "unknown", "above rack", "mid", "below chest" };
    std::lock_guard<std::mutex> lock(s_mutex);
    const Tuning& t = s_tune;
    const VisionState& st = s_latest;
    char rack[16] = "null", chest[16] = "null";
    if (s_zonesSet) {
        snprintf(rack, sizeof rack, "%d", (int)s_rackLineY);
        snprintf(chest, sizeof chest, "%d", (int)s_chestLineY);
    }
    char json[512];
    snprintf(json, sizeof json,
             "{\"threshold\":%d,\"exposure\":%d,\"group\":%d,\"dot\":%d,\"red\":%.2f,"
             "\"mask\":%d,\"spine\":%d,\"info\":%d,\"rack\":%s,\"chest\":%s,"
             "\"bar\":\"%s\",\"rackCount\":%d,\"backCount\":%d,\"arch\":%.1f,\"fps\":%.1f}",
             t.threshold, t.exposure, t.groupPx, t.dotSizePx, t.redRatio, t.mask, t.spine, t.info,
             rack, chest, st.barValid ? zoneNames[st.barZone] : "none", st.rackCount,
             st.backCount, st.archValid ? st.archDeg : -1.0f, st.fps);
    return json;
}

// Answer one request. Returns true if the socket became a live-feed client (kept open).
static bool handleRequest(int fd)
{
    pollfd pfd = { fd, POLLIN, 0 };
    if (poll(&pfd, 1, 500) <= 0) return false;
    char req[1024];
    ssize_t n = recv(fd, req, sizeof req - 1, 0);
    if (n <= 0) return false;
    req[n] = '\0';
    char method[8] = { 0 }, path[256] = { 0 };
    if (sscanf(req, "%7s %255s", method, path) != 2) return false;
    const char* query = strchr(path, '?');

    if (strcmp(path, "/stream") == 0) {
        static const char hdr[] = "HTTP/1.0 200 OK\r\n"
                                  "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n"
                                  "Cache-Control: no-cache\r\nConnection: close\r\n\r\n";
        return sendAll(fd, hdr, sizeof hdr - 1);
    }
    if (strncmp(path, "/set", 4) == 0) {
        if (query) applySettings(query + 1);
        sendText(fd, "application/json", stateJson());
        return false;
    }
    if (strcmp(path, "/state") == 0) {
        sendText(fd, "application/json", stateJson());
        return false;
    }
    if (strcmp(path, "/save") == 0) {
        sendText(fd, "text/plain", saveSettings() ? "settings saved to " + s_settingsPath
                                                  : std::string("could not save settings"));
        return false;
    }
    if (strcmp(path, "/snapshot") == 0) {
        char name[64];
        snprintf(name, sizeof name, "snapshot_%ld.png", (long)time(nullptr));
        vision_requestOverlay(name);
        sendText(fd, "text/plain", std::string("saved ") + name + " next to the program");
        return false;
    }
    if (strcmp(path, "/") == 0 || strcmp(path, "/index.html") == 0) {
        sendText(fd, "text/html", kPage);
        return false;
    }
    static const char nf[] = "HTTP/1.0 404 Not Found\r\nConnection: close\r\n\r\n";
    sendAll(fd, nf, sizeof nf - 1);
    return false;
}

static void streamThread(int port)
{
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    if (lfd < 0) {
        perror("vision: live feed socket");
        return;
    }
    int one = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)port);
    if (bind(lfd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) < 0 || listen(lfd, 4) < 0) {
        perror("vision: live feed bind");
        close(lfd);
        return;
    }
    printf("vision: live feed at http://<board-ip>:%d\n", port);

    std::vector<int> clients;
    std::vector<uchar> jpeg;
    const std::vector<int> jpegParams = { cv::IMWRITE_JPEG_QUALITY, 70 };
    cv::Mat frame;
    VisionState st = {};
    Clock::time_point nextFrame = Clock::now();

    while (s_running) {
        pollfd pfd = { lfd, POLLIN, 0 };
        if (poll(&pfd, 1, 20) > 0 && (pfd.revents & POLLIN)) {
            int fd = accept(lfd, nullptr, nullptr);
            if (fd >= 0) {
                timeval tv = { 0, 300000 };          // a stalled browser cannot block us long
                setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
                if (handleRequest(fd)) {
                    clients.push_back(fd);
                    s_streamClients = (int)clients.size();
                } else {
                    close(fd);
                }
            }
        }
        if (clients.empty() || Clock::now() < nextFrame) continue;
        nextFrame = Clock::now() + std::chrono::milliseconds(66);   // about 15 fps to browsers

        {
            std::lock_guard<std::mutex> lock(s_streamMutex);
            if (s_streamFrame.empty()) continue;
            s_streamFrame.copyTo(frame);
            st = s_streamState;
        }
        Tuning t;
        bool zonesSet;
        float rackY, chestY;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            t = s_tune;
            zonesSet = s_zonesSet;
            rackY = s_rackLineY;
            chestY = s_chestLineY;
        }
        if (!cv::imencode(".jpg", drawOverlay(frame, st, zonesSet, rackY, chestY, t), jpeg, jpegParams))
            continue;
        char hdr[96];
        int hl = snprintf(hdr, sizeof hdr,
                          "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %zu\r\n\r\n",
                          jpeg.size());
        for (size_t i = 0; i < clients.size();) {
            int fd = clients[i];
            if (sendAll(fd, hdr, (size_t)hl) && sendAll(fd, jpeg.data(), jpeg.size()) &&
                sendAll(fd, "\r\n", 2)) {
                i++;
            } else {                                 // browser closed or stalled
                close(fd);
                clients.erase(clients.begin() + (long)i);
            }
        }
        s_streamClients = (int)clients.size();
    }
    for (int fd : clients) close(fd);
    close(lfd);
    s_streamClients = 0;
}

// ---------------------------------------------------------------- public API

int vision_init(const VisionConfig* config)
{
    if (!config) return -1;
    if (s_thread.joinable() || s_streamThread.joinable()) {   // call vision_cleanup() first
        fprintf(stderr, "vision: init called twice\n");
        return -1;
    }
    VisionConfig c = *config;
    s_settingsPath = c.settingsFile ? c.settingsFile : "vision.conf";
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_latest = VisionState{};
        s_overlayPath.clear();
        s_zonesSet = false;
    }
    loadSettings(c);                         // tuned values saved from the live feed page win
    // Fields left at 0 get the defaults documented in vision.h.
    if (c.minArea <= 0) c.minArea = 2;
    if (c.maxArea <= 0) c.maxArea = 150;
    if (c.groupPx <= 0) c.groupPx = 15;
    if (c.minDots <= 0) c.minDots = 1;
    if (c.redRatio <= 0) c.redRatio = 1.5f;
    if (c.dotSizePx <= 0) c.dotSizePx = 25;
    s_config = c;                            // read-only once the thread starts
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_tune = Tuning{};
        s_tune.threshold = c.threshold;
        s_tune.exposure = c.exposure100us;
        s_tune.groupPx = c.groupPx;
        s_tune.dotSizePx = c.dotSizePx;
        s_tune.redRatio = c.redRatio;
    }

    CameraConfig cam = { c.source, c.width, c.height, c.fps, c.exposure100us };
    if (camera_init(&cam) != 0)
        return -1;

    s_running = true;
    s_thread = std::thread(visionThread);
    int port = c.streamPort == 0 ? 8080 : c.streamPort;
    if (port > 0)
        s_streamThread = std::thread(streamThread, port);
    return 0;
}

void vision_getLatest(VisionState* out)
{
    if (!out) return;
    std::lock_guard<std::mutex> lock(s_mutex);
    *out = s_latest;
}

void vision_setZones(float rackLineY, float chestLineY)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_rackLineY = rackLineY;
    s_chestLineY = chestLineY;
    s_zonesSet = true;
}

void vision_setThreshold(int threshold)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    s_tune.threshold = std::clamp(threshold, 0, 255);
}

void vision_requestOverlay(const char* path)
{
    if (!path) return;
    std::lock_guard<std::mutex> lock(s_mutex);
    s_overlayPath = path;
}

void vision_cleanup(void)
{
    s_running = false;
    if (s_thread.joinable())
        s_thread.join();
    if (s_streamThread.joinable())
        s_streamThread.join();
    camera_cleanup();
}
