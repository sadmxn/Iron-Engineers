// vision.cpp - the vision thread: takes frames from the camera, finds the back markers,
// publishes the arch. Also owns the tunable settings and the settings file.
//
// Real-time rules this file follows, because the motion (100 Hz) and session (ToF) threads
// share the CPU with it:
//   - one thread, running at a lower priority than the measurement threads;
//   - frames are read in place from the camera's buffers: no copies, no colour conversion,
//     no allocation per frame;
//   - anything slow (drawing, JPEG, sockets) happens in the live feed thread, only while a
//     browser is connected, and that thread runs at the lowest priority.
#include "vision.h"

#include "hal/camera.h"
#include "vision_internal.h"
#include "vision_sim.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <pthread.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

using Clock = std::chrono::steady_clock;

namespace {

const int kVisionNice = 10;           // below the motion, session and display threads (nice 0)
const int kGrabTimeoutMs = 250;
const int kLostMs = 1000;             // no frames for this long: cameraOk goes false
const int kReopenMs = 5000;           // a lost camera is tried again after this long, then
const int kReopenMaxMs = 60000;       // ... after twice as long each time, up to this

VisionConfig s_config;                // fixed settings, read-only once the thread starts
std::string s_source;
std::string s_settingsPath;           // empty = no settings file
std::string s_dir;                    // folder of the running program: settings and snapshots
bool s_sim = false;
std::thread s_thread;
std::atomic<bool> s_running{false};

std::mutex s_mutex;                   // protects everything below
VisionState s_latest;
Tuning s_tune;
std::string s_overlayPath;            // non-empty = save the next frame

int64_t nowMs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

double threadCpuSeconds(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

std::string programDir(void)
{
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return ".";
    buf[n] = '\0';
    char* slash = strrchr(buf, '/');
    if (!slash) return ".";
    if (slash == buf) return "/";
    *slash = '\0';
    return buf;
}

// ---------------------------------------------------------------- settings file

bool loadSettingsFrom(const std::string& path, VisionConfig& c, int roi[4])
{
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return false;
    char key[32];
    double v;
    while (fscanf(f, " %31[^=]=%lf", key, &v) == 2) {
        if (strcmp(key, "threshold") == 0) c.threshold = (int)v;
        else if (strcmp(key, "exposure") == 0) c.exposure100us = (int)v;
        else if (strcmp(key, "group") == 0) c.groupPx = (int)v;
        else if (strcmp(key, "dot") == 0) c.dotSizePx = (int)v;
        else if (strcmp(key, "roi_x0") == 0) roi[0] = (int)v;
        else if (strcmp(key, "roi_y0") == 0) roi[1] = (int)v;
        else if (strcmp(key, "roi_x1") == 0) roi[2] = (int)v;
        else if (strcmp(key, "roi_y1") == 0) roi[3] = (int)v;
        // other keys (red, rack, chest from the bar-tracking version) are ignored
    }
    fclose(f);
    return true;
}

// Tuned values saved from the live feed page win over the values passed to vision_init().
void loadSettings(VisionConfig& c, int roi[4])
{
    if (s_settingsPath.empty()) return;
    if (loadSettingsFrom(s_settingsPath, c, roi)) {
        printf("vision: loaded settings from %s\n", s_settingsPath.c_str());
        return;
    }
    // Before, the file was looked for in the current folder. Still pick that one up, so a
    // board that was tuned earlier keeps its values.
    std::string name = s_settingsPath.substr(s_settingsPath.rfind('/') + 1);
    if (loadSettingsFrom(name, c, roi)) {
        printf("vision: loaded settings from ./%s (old location; saving writes %s)\n",
               name.c_str(), s_settingsPath.c_str());
        return;
    }
    printf("vision: no saved settings (%s), using the built-in values\n", s_settingsPath.c_str());
}

void clampRoi(int roi[4])
{
    roi[0] = std::clamp(roi[0], 0, s_config.width);
    roi[2] = std::clamp(roi[2], 0, s_config.width);
    roi[1] = std::clamp(roi[1], 0, s_config.height);
    roi[3] = std::clamp(roi[3], 0, s_config.height);
    if (roi[2] - roi[0] < 16 || roi[3] - roi[1] < 16)        // too small to mean anything
        roi[0] = roi[1] = roi[2] = roi[3] = 0;
}

// ---------------------------------------------------------------- thread

bool openCamera(void)
{
    Tuning t = vision_getTuning();
    CameraConfig cam = { s_source.c_str(), s_config.width, s_config.height, s_config.fps, t.exposure };
    return camera_init(&cam) == 0;
}

void markCameraLost(void)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_latest.cameraOk)
        fprintf(stderr, "vision: no frames from the camera\n");
    s_latest.cameraOk = false;
    s_latest.archValid = false;
    s_latest.markerCount = 0;
    s_latest.backCount = 0;
    s_latest.jointCount = 0;
    s_latest.fps = 0;
}

void visionThread(void)
{
    pthread_setname_np(pthread_self(), "vision");
    vision_setThreadNice(kVisionNice);

    std::vector<uint8_t> mask;            // only used while the live feed shows the mask view
    JointTracker tracker;
    ArchFilter filter;
    float lastDepth = 0;

    Clock::time_point windowStart = Clock::now();
    double windowCpu = threadCpuSeconds();
    int windowFrames = 0;
    double procMsSum = 0;
    float fps = 0, procMs = 0, cpuPercent = 0;
    int64_t lastFrameMs = nowMs();
    int64_t nextReopenMs = 0;             // 0 = the first failure may reopen at once
    int reopenWaitMs = kReopenMs;
    int framesInARow = 0;
    bool lost = false;

    while (s_running) {
        CameraFrame frame;
        int rc = s_sim ? sim_grab(&frame) : camera_grab(&frame, kGrabTimeoutMs);
        if (rc != CAMERA_OK) {
            int64_t now = nowMs();
            framesInARow = 0;
            if (now - lastFrameMs >= kLostMs) {
                markCameraLost();
                tracker.reset();
                filter.reset();
                lost = true;
            }
            // Unplugged, or no frames for 3 s: close the camera and open it again once its
            // device file is there. Retries get rarer so a dead camera does not fill the log.
            bool stalled = now - lastFrameMs >= 3 * kLostMs;
            if ((rc == CAMERA_ERROR || stalled) && now >= nextReopenMs) {
                nextReopenMs = now + reopenWaitMs;
                reopenWaitMs = std::min(2 * reopenWaitMs, kReopenMaxMs);
                camera_cleanup();
                if (access(s_source.c_str(), F_OK) == 0 && openCamera())
                    printf("vision: camera reopened\n");
            } else if (rc == CAMERA_ERROR) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
            continue;
        }
        lastFrameMs = nowMs();
        if (++framesInARow == 60) {       // frames are flowing steadily again
            reopenWaitMs = kReopenMs;
            nextReopenMs = 0;
        }
        if (lost) {                       // start the once-a-second statistics afresh
            lost = false;
            windowStart = Clock::now();
            windowCpu = threadCpuSeconds();
            windowFrames = 0;
            procMsSum = 0;
            fps = procMs = cpuPercent = 0;
        }

        Tuning t = vision_getTuning();
        bool feedFrame = feed_wantsFrame();
        uint8_t* maskOut = nullptr;
        if (feedFrame && t.mask) {
            mask.resize((size_t)frame.width * frame.height);
            maskOut = mask.data();
        }

        Clock::time_point t0 = Clock::now();
        LumaImage img = { frame.luma, frame.width, frame.height, frame.stride, frame.pixelStep };
        DetectParams p = { t.threshold, s_config.minArea, s_config.maxArea, t.groupPx, t.dotSizePx,
                           s_config.minDots, t.roi[0], t.roi[1], t.roi[2], t.roi[3] };
        DetectResult found;
        detectMarkers(img, p, &found, maskOut);
        // A joint moves a few pixels between frames at most; allow 4% of the picture width.
        tracker.update(&found, std::max(16.0f, frame.width / 25.0f));
        filter.update(found.archMeasured, found.archDeg);
        if (found.archMeasured) lastDepth = found.archDepthPx;
        procMsSum += std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

        windowFrames++;
        double windowSec = std::chrono::duration<double>(Clock::now() - windowStart).count();
        if (windowSec >= 1.0) {
            double cpu = threadCpuSeconds();
            fps = (float)(windowFrames / windowSec);
            procMs = (float)(procMsSum / windowFrames);
            cpuPercent = (float)(100.0 * (cpu - windowCpu) / windowSec);
            windowStart = Clock::now();
            windowCpu = cpu;
            windowFrames = 0;
            procMsSum = 0;
        }

        VisionState st = {};
        st.timestampMs = frame.timestampMs;
        st.markerCount = found.markerCount;
        for (int i = 0; i < found.markerCount; i++)
            st.markers[i] = found.markers[i];
        st.backCount = found.backCount;
        st.jointCount = found.jointCount;
        st.archValid = filter.valid();
        st.archDeg = filter.valid() ? filter.value() : 0.0f;
        st.archDepthPx = filter.valid() ? lastDepth : 0.0f;
        st.tooBright = found.tooBright;
        st.fps = fps;
        st.procMs = procMs;
        st.cpuPercent = cpuPercent;
        st.cameraOk = true;

        std::string overlayPath;
        {
            std::lock_guard<std::mutex> lock(s_mutex);
            s_latest = st;
            overlayPath.swap(s_overlayPath);
        }

        if (feedFrame)                       // a browser is waiting for its next picture
            feed_deliver(img, maskOut, st, t);
        if (!overlayPath.empty()) {          // rare and slow (PNG): only on request
            if (feed_saveOverlay(overlayPath, img, st, t))
                printf("vision: saved %s\n", overlayPath.c_str());
            else
                fprintf(stderr, "vision: could not save %s\n", overlayPath.c_str());
        }
    }
}

} // namespace

// ---------------------------------------------------------------- used by the live feed

void vision_setThreadNice(int nice)
{
    // On Linux a nice value applies to one thread when given that thread's id.
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), nice);
}

Tuning vision_getTuning(void)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    return s_tune;
}

// Apply "key=value&key=value" from the page. Exposure is also sent to the camera.
void vision_applySettings(const char* query)
{
    int newExposure = -1;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", query);
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        Tuning& t = s_tune;
        char* save = nullptr;
        for (char* tok = strtok_r(buf, "&", &save); tok; tok = strtok_r(nullptr, "&", &save)) {
            char* eq = strchr(tok, '=');
            if (!eq) continue;
            *eq = '\0';
            const char* key = tok;
            double v = atof(eq + 1);
            if (strcmp(key, "threshold") == 0) t.threshold = std::clamp((int)v, 0, 255);
            else if (strcmp(key, "exposure") == 0) newExposure = t.exposure = std::clamp((int)v, 1, 5000);
            else if (strcmp(key, "group") == 0) t.groupPx = std::clamp((int)v, 2, 80);
            else if (strcmp(key, "dot") == 0) t.dotSizePx = std::clamp((int)v, 5, 200);
            else if (strcmp(key, "mask") == 0) t.mask = v != 0;
            else if (strcmp(key, "info") == 0) t.info = v != 0;
            else if (strcmp(key, "roi_x0") == 0) t.roi[0] = (int)v;
            else if (strcmp(key, "roi_y0") == 0) t.roi[1] = (int)v;
            else if (strcmp(key, "roi_x1") == 0) t.roi[2] = (int)v;
            else if (strcmp(key, "roi_y1") == 0) t.roi[3] = (int)v;
        }
        clampRoi(t.roi);
    }
    if (newExposure > 0 && !s_sim)
        camera_setExposure(newExposure);
}

std::string vision_stateJson(void)
{
    std::lock_guard<std::mutex> lock(s_mutex);
    const Tuning& t = s_tune;
    const VisionState& st = s_latest;
    char roi[64] = "null";
    if (t.roi[2] > t.roi[0])
        snprintf(roi, sizeof roi, "[%d,%d,%d,%d]", t.roi[0], t.roi[1], t.roi[2], t.roi[3]);
    char json[512];
    snprintf(json, sizeof json,
             "{\"threshold\":%d,\"exposure\":%d,\"group\":%d,\"dot\":%d,\"mask\":%d,\"info\":%d,"
             "\"roi\":%s,\"camera\":%d,\"backCount\":%d,\"jointCount\":%d,\"arch\":%.1f,"
             "\"tooBright\":%d,\"fps\":%.1f,\"procMs\":%.2f,\"cpu\":%.1f}",
             t.threshold, t.exposure, t.groupPx, t.dotSizePx, t.mask, t.info, roi, st.cameraOk,
             st.backCount, st.jointCount, st.archValid ? st.archDeg : -1.0f, st.tooBright, st.fps,
             st.procMs, st.cpuPercent);
    return json;
}

bool vision_saveSettings(std::string* pathOut)
{
    if (s_settingsPath.empty()) return false;
    Tuning t = vision_getTuning();
    FILE* f = fopen(s_settingsPath.c_str(), "w");
    if (!f) {
        perror("vision: save settings");
        return false;
    }
    fprintf(f, "threshold=%d\nexposure=%d\ngroup=%d\ndot=%d\n", t.threshold, t.exposure, t.groupPx,
            t.dotSizePx);
    if (t.roi[2] > t.roi[0])
        fprintf(f, "roi_x0=%d\nroi_y0=%d\nroi_x1=%d\nroi_y1=%d\n", t.roi[0], t.roi[1], t.roi[2], t.roi[3]);
    fclose(f);
    printf("vision: saved settings to %s\n", s_settingsPath.c_str());
    if (pathOut) *pathOut = s_settingsPath;
    return true;
}

std::string vision_snapshotPath(void)
{
    char name[64];
    snprintf(name, sizeof name, "/snapshot_%ld.png", (long)time(nullptr));
    return s_dir + name;
}

// ---------------------------------------------------------------- public API

int vision_init(const VisionConfig* config)
{
    if (!config || !config->source) return -1;
    if (s_thread.joinable()) {               // call vision_cleanup() first
        fprintf(stderr, "vision: init called twice\n");
        return -1;
    }
    VisionConfig c = *config;
    s_source = c.source;
    s_sim = s_source.compare(0, 3, "sim") == 0;
    s_dir = programDir();
    if (!c.settingsFile)
        s_settingsPath = s_dir + "/vision.conf";
    else if (c.settingsFile[0] == '\0')
        s_settingsPath.clear();
    else if (strchr(c.settingsFile, '/'))
        s_settingsPath = c.settingsFile;
    else
        s_settingsPath = s_dir + "/" + c.settingsFile;

    // Fields left at 0 get the defaults documented in vision.h; saved settings win over both.
    if (c.width <= 0) c.width = 640;
    if (c.height <= 0) c.height = 480;
    if (c.fps <= 0) c.fps = 30;
    if (c.threshold <= 0) c.threshold = 205;
    if (c.minArea <= 0) c.minArea = 2;
    if (c.maxArea <= 0) c.maxArea = 150;
    if (c.groupPx <= 0) c.groupPx = 15;
    if (c.minDots <= 0) c.minDots = 1;
    if (c.dotSizePx <= 0) c.dotSizePx = 25;
    int roi[4] = { 0, 0, 0, 0 };
    loadSettings(c, roi);
    s_config = c;                            // read-only once the thread starts
    clampRoi(roi);
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_latest = VisionState{};
        s_overlayPath.clear();
        s_tune = Tuning{};
        s_tune.threshold = std::clamp(c.threshold, 0, 255);
        s_tune.exposure = c.exposure100us;
        s_tune.groupPx = c.groupPx;
        s_tune.dotSizePx = c.dotSizePx;
        std::copy(roi, roi + 4, s_tune.roi);
    }
    printf("vision: threshold %d, exposure %d, grouping %d px, dot size %d px, ", c.threshold,
           c.exposure100us, c.groupPx, c.dotSizePx);
    if (roi[2] > roi[0])
        printf("search window %d,%d to %d,%d\n", roi[0], roi[1], roi[2], roi[3]);
    else
        printf("searching the whole picture\n");

    if (s_sim) {
        size_t colon = s_source.find(':');
        sim_init(c.width, c.height, c.fps,
                 colon == std::string::npos ? "" : s_source.c_str() + colon + 1);
        printf("vision: no camera, using the built-in test picture (%dx%d, %d fps)\n", c.width,
               c.height, c.fps);
    } else if (!openCamera()) {
        return -1;
    }

    s_running = true;
    s_thread = std::thread(visionThread);
    int port = c.streamPort == 0 ? 8080 : c.streamPort;
    if (port > 0)
        feed_start(port);
    return 0;
}

void vision_getLatest(VisionState* out)
{
    if (!out) return;
    std::lock_guard<std::mutex> lock(s_mutex);
    *out = s_latest;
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
    feed_stop();
    if (s_thread.joinable())
        s_thread.join();
    if (s_sim)
        sim_cleanup();
    else
        camera_cleanup();
}
