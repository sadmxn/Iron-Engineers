// vision.cpp - finds bright retroreflective markers and works out the bar zone.
#include "vision.h"
#include "hal/camera.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;

static VisionConfig s_config;
static std::thread s_thread;
static std::atomic<bool> s_running{false};
static std::atomic<int> s_threshold{200};

static std::mutex s_mutex;            // protects everything below
static VisionState s_latest;
static bool s_zonesSet = false;
static float s_rackLineY = 0, s_chestLineY = 0;
static std::string s_overlayPath;     // non-empty = save the next frame

static std::vector<VisionMarker> findMarkers(const cv::Mat& gray, int thresh, int minArea,
                                             int maxArea)
{
    cv::Mat bin, labels, stats, centroids;
    cv::threshold(gray, bin, thresh, 255, cv::THRESH_BINARY);
    int n = cv::connectedComponentsWithStats(bin, labels, stats, centroids, 8, CV_32S);

    std::vector<VisionMarker> markers;
    for (int i = 1; i < n; i++) {                        // label 0 is the background
        int area = stats.at<int>(i, cv::CC_STAT_AREA);
        if (area < minArea || area > maxArea) continue;  // drop noise and big reflections
        markers.push_back({ (float)centroids.at<double>(i, 0),
                            (float)centroids.at<double>(i, 1), area });
    }
    return markers;
}

static BarZone zoneFor(float barY, bool zonesSet, float rackY, float chestY)
{
    if (!zonesSet) return ZONE_UNKNOWN;
    if (barY < rackY) return ZONE_ABOVE_RACK;   // image y grows downward
    if (barY > chestY) return ZONE_BELOW_CHEST;
    return ZONE_MID;
}

static void saveOverlay(const std::string& path, const cv::Mat& gray, const VisionState& st,
                        bool zonesSet, float rackY, float chestY)
{
    cv::Mat img;
    cv::cvtColor(gray, img, cv::COLOR_GRAY2BGR);

    if (zonesSet) {
        cv::line(img, cv::Point(0, cvRound(rackY)), cv::Point(img.cols, cvRound(rackY)),
                 cv::Scalar(255, 200, 0), 2);
        cv::putText(img, "rack", cv::Point(5, cvRound(rackY) - 5), cv::FONT_HERSHEY_SIMPLEX,
                    0.5, cv::Scalar(255, 200, 0), 1);
        cv::line(img, cv::Point(0, cvRound(chestY)), cv::Point(img.cols, cvRound(chestY)),
                 cv::Scalar(0, 200, 255), 2);
        cv::putText(img, "chest", cv::Point(5, cvRound(chestY) - 5), cv::FONT_HERSHEY_SIMPLEX,
                    0.5, cv::Scalar(0, 200, 255), 1);
    }
    for (int i = 0; i < st.markerCount; i++)
        cv::circle(img, cv::Point(cvRound(st.markers[i].x), cvRound(st.markers[i].y)), 8,
                   cv::Scalar(0, 255, 0), 2);
    if (st.barValid) {
        cv::Point p(cvRound(st.barX), cvRound(st.barY));
        cv::circle(img, p, 14, cv::Scalar(0, 0, 255), 2);
        cv::putText(img, "bar", p + cv::Point(16, 0), cv::FONT_HERSHEY_SIMPLEX, 0.6,
                    cv::Scalar(0, 0, 255), 2);
    }

    static const char* zoneNames[] = { "unknown", "above rack", "mid", "below chest" };
    char label[96];
    snprintf(label, sizeof label, "%d markers  zone: %s  %.1f fps", st.markerCount,
             zoneNames[st.barZone], st.fps);
    cv::putText(img, label, cv::Point(10, 25), cv::FONT_HERSHEY_SIMPLEX, 0.6,
                cv::Scalar(255, 255, 255), 2);

    if (cv::imwrite(path, img))
        printf("vision: saved %s\n", path.c_str());
    else
        fprintf(stderr, "vision: could not save %s\n", path.c_str());
}

static void visionThread(void)
{
    // Sized for up to 1080p: if the camera ignores the requested size and
    // delivers something bigger, frames still fit.
    std::vector<uint8_t> buf(std::max((size_t)s_config.width * s_config.height,
                                      (size_t)1920 * 1080));
    Clock::time_point windowStart = Clock::now();
    int windowFrames = 0, failures = 0;
    double procMsSum = 0;
    float fps = 0, procMs = 0;

    while (s_running) {
        int w = 0, h = 0;
        int64_t ts = 0;
        int rc = camera_grabGray(buf.data(), (int)buf.size(), &w, &h, &ts);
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

        Clock::time_point t0 = Clock::now();
        cv::Mat gray(h, w, CV_8UC1, buf.data());   // wraps the buffer, no copy
        std::vector<VisionMarker> markers =
            findMarkers(gray, s_threshold, s_config.minArea, s_config.maxArea);

        // For now the bar marker is the largest bright spot.
        // Proper identification (fixed vs bar vs body markers) comes with calibration.
        const VisionMarker* bar = nullptr;
        for (const VisionMarker& m : markers)
            if (!bar || m.area > bar->area) bar = &m;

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

        if (!overlayPath.empty())            // drawn outside the lock; it is slow
            saveOverlay(overlayPath, gray, st, zonesSet, rackY, chestY);
    }
    s_running = false;
}

int vision_init(const VisionConfig* config)
{
    if (!config) return -1;
    if (s_thread.joinable()) {               // already started: call vision_cleanup() first
        fprintf(stderr, "vision: init called twice\n");
        return -1;
    }
    s_config = *config;                      // read-only once the thread starts
    s_threshold = config->threshold;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        s_latest = VisionState{};
        s_overlayPath.clear();
    }

    CameraConfig cam = { config->source, config->width, config->height, config->fps,
                         config->exposure100us };
    if (camera_init(&cam) != 0)
        return -1;

    s_running = true;
    s_thread = std::thread(visionThread);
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
    s_threshold = threshold;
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
    camera_cleanup();
}