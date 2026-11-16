// camera.cpp - OpenCV capture plus V4L2 controls for locking exposure.
#include "hal/camera.h"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>

static cv::VideoCapture s_cap;
static cv::Mat s_frame;
static cv::Mat s_gray;
static bool s_isCamera = false;
static std::string s_source;          // device path, for changing exposure while running
static std::chrono::steady_clock::duration s_filePeriod{};   // replay pacing
static std::chrono::steady_clock::time_point s_nextFrameTime;

static int64_t nowMs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int setControl(int fd, uint32_t id, int value)
{
    struct v4l2_control ctrl = {};
    ctrl.id = id;
    ctrl.value = value;
    return ioctl(fd, VIDIOC_S_CTRL, &ctrl);
}

static int getControl(int fd, uint32_t id, int* value)
{
    struct v4l2_control ctrl = {};
    ctrl.id = id;
    int rc = ioctl(fd, VIDIOC_G_CTRL, &ctrl);
    if (rc == 0) *value = ctrl.value;
    return rc;
}

static void printControlRange(int fd, uint32_t id, const char* name)
{
    struct v4l2_queryctrl q = {};
    q.id = id;
    if (ioctl(fd, VIDIOC_QUERYCTRL, &q) == 0 && !(q.flags & V4L2_CTRL_FLAG_DISABLED))
        printf("  %-20s min=%d max=%d default=%d\n", name, q.minimum, q.maximum, q.default_value);
    else
        printf("  %-20s not supported\n", name);
}

// Lock the webcam to a short manual exposure so only retroreflective markers stay bright.
static int lockExposure(const char* dev, int exposure100us, bool verbose)
{
    int fd = open(dev, O_RDWR);
    if (fd < 0) {
        perror("camera: open for controls");
        return -1;
    }

    if (verbose) {
        printf("camera: controls\n");
        printControlRange(fd, V4L2_CID_EXPOSURE_AUTO, "exposure_auto");
        printControlRange(fd, V4L2_CID_EXPOSURE_ABSOLUTE, "exposure_absolute");
        printControlRange(fd, V4L2_CID_GAIN, "gain");
        printControlRange(fd, V4L2_CID_AUTO_WHITE_BALANCE, "auto_white_balance");
    }

    int rc = setControl(fd, V4L2_CID_EXPOSURE_AUTO, V4L2_EXPOSURE_MANUAL);
    if (rc == 0)
        rc = setControl(fd, V4L2_CID_EXPOSURE_ABSOLUTE, exposure100us);
    if (rc != 0)
        perror("camera: lock exposure");

    // Optional extras; they fail harmlessly on cameras that lack them.
    setControl(fd, V4L2_CID_AUTO_WHITE_BALANCE, 0);
    setControl(fd, V4L2_CID_EXPOSURE_AUTO_PRIORITY, 0);   // keep the frame rate fixed

    int mode = -1, exposure = -1;
    getControl(fd, V4L2_CID_EXPOSURE_AUTO, &mode);
    getControl(fd, V4L2_CID_EXPOSURE_ABSOLUTE, &exposure);
    if (verbose)
        printf("camera: exposure mode=%d (1 = manual), exposure_absolute=%d\n", mode, exposure);

    close(fd);
    return rc;
}

int camera_init(const CameraConfig* config)
{
    s_isCamera = strncmp(config->source, "/dev/video", 10) == 0;
    s_source = config->source;

    if (s_isCamera) {
        s_cap.open(config->source, cv::CAP_V4L2);
        s_cap.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('Y', 'U', 'Y', 'V'));
        s_cap.set(cv::CAP_PROP_FRAME_WIDTH, config->width);
        s_cap.set(cv::CAP_PROP_FRAME_HEIGHT, config->height);
        s_cap.set(cv::CAP_PROP_FPS, config->fps);
    } else {
        s_cap.open(config->source);
    }
    if (!s_cap.isOpened()) {
        fprintf(stderr, "camera: cannot open %s\n", config->source);
        return -1;
    }

    int fourcc = (int)s_cap.get(cv::CAP_PROP_FOURCC);
    printf("camera: opened %s at %.0fx%.0f, format %c%c%c%c, %.0f fps reported\n",
           config->source, s_cap.get(cv::CAP_PROP_FRAME_WIDTH),
           s_cap.get(cv::CAP_PROP_FRAME_HEIGHT), fourcc & 0xFF, (fourcc >> 8) & 0xFF,
           (fourcc >> 16) & 0xFF, (fourcc >> 24) & 0xFF, s_cap.get(cv::CAP_PROP_FPS));

    if (s_isCamera && config->exposure100us > 0 &&
        lockExposure(config->source, config->exposure100us, true) != 0)
        fprintf(stderr, "camera: warning, exposure not locked; markers may not stand out\n");

    if (!s_isCamera) {
        // Play recorded clips back at their real frame rate so timing-based code behaves.
        double fps = s_cap.get(cv::CAP_PROP_FPS);
        if (fps <= 0) fps = 30;
        s_filePeriod = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(1.0 / fps));
        s_nextFrameTime = std::chrono::steady_clock::now();
    }
    return 0;
}

int camera_setExposure(int exposure100us)
{
    if (!s_isCamera || exposure100us <= 0)
        return -1;
    return lockExposure(s_source.c_str(), exposure100us, false);
}

// Read the next frame into s_frame. Returns 0 on success, -1 on error, 1 at the end of a file.
static int readFrame(int64_t* timestampMs)
{
    if (!s_isCamera) {
        std::this_thread::sleep_until(s_nextFrameTime);
        s_nextFrameTime += s_filePeriod;
    }
    if (!s_cap.read(s_frame) || s_frame.empty())
        return s_isCamera ? -1 : 1;
    *timestampMs = nowMs();
    return 0;
}

int camera_grabBgr(uint8_t* buf, int bufSize, int* width, int* height, int64_t* timestampMs)
{
    int rc = readFrame(timestampMs);
    if (rc != 0)
        return rc;

    cv::Mat bgr;
    if (s_frame.channels() == 3)
        bgr = s_frame;
    else
        cv::cvtColor(s_frame, bgr, cv::COLOR_GRAY2BGR);
    if (!bgr.isContinuous())
        bgr = bgr.clone();

    int bytes = bgr.cols * bgr.rows * 3;
    if (bytes > bufSize) {
        fprintf(stderr, "camera: buffer too small (%d < %d)\n", bufSize, bytes);
        return -1;
    }
    memcpy(buf, bgr.data, bytes);
    *width = bgr.cols;
    *height = bgr.rows;
    return 0;
}

int camera_grabGray(uint8_t* buf, int bufSize, int* width, int* height, int64_t* timestampMs)
{
    int rc = readFrame(timestampMs);
    if (rc != 0)
        return rc;

    if (s_frame.channels() == 1)
        s_gray = s_frame;
    else
        cv::cvtColor(s_frame, s_gray, cv::COLOR_BGR2GRAY);
    if (!s_gray.isContinuous())
        s_gray = s_gray.clone();

    int bytes = s_gray.cols * s_gray.rows;
    if (bytes > bufSize) {
        fprintf(stderr, "camera: buffer too small (%d < %d)\n", bufSize, bytes);
        return -1;
    }
    memcpy(buf, s_gray.data, bytes);
    *width = s_gray.cols;
    *height = s_gray.rows;
    return 0;
}

void camera_cleanup(void)
{
    s_cap.release();
    s_frame.release();
    s_gray.release();
}
