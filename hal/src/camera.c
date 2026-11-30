// camera.c - V4L2 capture with memory-mapped buffers (see camera.h).
//
// The driver fills its own buffers; we map them once and hand out pointers, so a frame costs
// one ioctl to take and one to give back. Nothing is copied and nothing is converted: YUYV
// already carries the brightness of every pixel in every second byte.
#define _POSIX_C_SOURCE 200809L
#include "hal/camera.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define BUFFER_COUNT 4

typedef struct {
    void* start;
    size_t length;
} Buffer;

static int s_fd = -1;
static Buffer s_buffers[BUFFER_COUNT];
static unsigned int s_bufferCount = 0;
static bool s_streaming = false;
static int s_heldIndex = -1;                 // buffer lent out by the last camera_grab()
static int s_width, s_height, s_stride, s_pixelStep, s_lumaOffset;
static size_t s_minBytes;                    // a shorter frame is incomplete
static double s_fps;

// camera_setExposure() may come from another thread: this guards s_fd against a concurrent
// camera_init() / camera_cleanup(). camera_grab() is only used by the thread that owns the camera.
static pthread_mutex_t s_controlLock = PTHREAD_MUTEX_INITIALIZER;

static int64_t nowMs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int xioctl(int fd, unsigned long request, void* arg)
{
    int rc;
    do {
        rc = ioctl(fd, request, arg);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

static int setControl(int fd, uint32_t id, int value)
{
    struct v4l2_control ctrl;
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.id = id;
    ctrl.value = value;
    return xioctl(fd, VIDIOC_S_CTRL, &ctrl);
}

static int getControl(int fd, uint32_t id, int* value)
{
    struct v4l2_control ctrl;
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.id = id;
    int rc = xioctl(fd, VIDIOC_G_CTRL, &ctrl);
    if (rc == 0) {
        *value = ctrl.value;
    }
    return rc;
}

static void printControlRange(int fd, uint32_t id, const char* name)
{
    struct v4l2_queryctrl q;
    memset(&q, 0, sizeof(q));
    q.id = id;
    if (xioctl(fd, VIDIOC_QUERYCTRL, &q) == 0 && !(q.flags & V4L2_CTRL_FLAG_DISABLED)) {
        printf("  %-20s min=%d max=%d default=%d\n", name, q.minimum, q.maximum, q.default_value);
    } else {
        printf("  %-20s not supported\n", name);
    }
}

// Lock the webcam to a short manual exposure so only retroreflective markers stay bright.
static int lockExposure(int fd, int exposure100us, bool verbose)
{
    if (verbose) {
        printf("camera: controls\n");
        printControlRange(fd, V4L2_CID_EXPOSURE_AUTO, "exposure_auto");
        printControlRange(fd, V4L2_CID_EXPOSURE_ABSOLUTE, "exposure_absolute");
        printControlRange(fd, V4L2_CID_GAIN, "gain");
        printControlRange(fd, V4L2_CID_AUTO_WHITE_BALANCE, "auto_white_balance");
    }

    int rc = setControl(fd, V4L2_CID_EXPOSURE_AUTO, V4L2_EXPOSURE_MANUAL);
    if (rc == 0) {
        rc = setControl(fd, V4L2_CID_EXPOSURE_ABSOLUTE, exposure100us);
    }
    if (rc != 0) {
        perror("camera: lock exposure");
    }

    // Optional extras; they fail harmlessly on cameras that lack them.
    setControl(fd, V4L2_CID_AUTO_WHITE_BALANCE, 0);
    setControl(fd, V4L2_CID_EXPOSURE_AUTO_PRIORITY, 0);   // never slow the frame rate for exposure

    if (verbose) {
        int mode = -1, exposure = -1;
        getControl(fd, V4L2_CID_EXPOSURE_AUTO, &mode);
        getControl(fd, V4L2_CID_EXPOSURE_ABSOLUTE, &exposure);
        printf("camera: exposure mode=%d (1 = manual), exposure_absolute=%d\n", mode, exposure);
    }
    return rc;
}

// Where the brightness bytes sit in each supported pixel format.
static bool lumaLayout(uint32_t pixelFormat, int* pixelStep, int* lumaOffset)
{
    switch (pixelFormat) {
    case V4L2_PIX_FMT_YUYV:
    case V4L2_PIX_FMT_YVYU:
        *pixelStep = 2;
        *lumaOffset = 0;
        return true;
    case V4L2_PIX_FMT_UYVY:
    case V4L2_PIX_FMT_VYUY:
        *pixelStep = 2;
        *lumaOffset = 1;
        return true;
    case V4L2_PIX_FMT_GREY:
    case V4L2_PIX_FMT_NV12:      // these start with a full brightness plane
    case V4L2_PIX_FMT_NV21:
    case V4L2_PIX_FMT_YUV420:
    case V4L2_PIX_FMT_YVU420:
        *pixelStep = 1;
        *lumaOffset = 0;
        return true;
    default:
        return false;
    }
}

static void releaseBuffers(int fd)
{
    for (unsigned int i = 0; i < s_bufferCount; i++) {
        if (s_buffers[i].start != NULL && s_buffers[i].start != MAP_FAILED) {
            munmap(s_buffers[i].start, s_buffers[i].length);
        }
        s_buffers[i].start = NULL;
        s_buffers[i].length = 0;
    }
    s_bufferCount = 0;

    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    xioctl(fd, VIDIOC_REQBUFS, &req);          // count 0: free the driver's buffers
}

static bool queueBuffer(int fd, unsigned int index)
{
    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = index;
    return xioctl(fd, VIDIOC_QBUF, &buf) == 0;
}

static bool startStreaming(int fd)
{
    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));
    req.count = BUFFER_COUNT;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd, VIDIOC_REQBUFS, &req) != 0 || req.count < 2) {
        perror("camera: request buffers");
        return false;
    }
    s_bufferCount = req.count < BUFFER_COUNT ? req.count : BUFFER_COUNT;

    for (unsigned int i = 0; i < s_bufferCount; i++) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (xioctl(fd, VIDIOC_QUERYBUF, &buf) != 0) {
            perror("camera: query buffer");
            return false;
        }
        s_buffers[i].length = buf.length;
        s_buffers[i].start = mmap(NULL, buf.length, PROT_READ, MAP_SHARED, fd, buf.m.offset);
        if (s_buffers[i].start == MAP_FAILED) {
            perror("camera: map buffer");
            s_buffers[i].start = NULL;
            return false;
        }
        if (buf.length < s_minBytes) {
            fprintf(stderr, "camera: buffer of %u bytes is too small for %dx%d\n", buf.length,
                    s_width, s_height);
            return false;
        }
    }
    for (unsigned int i = 0; i < s_bufferCount; i++) {
        if (!queueBuffer(fd, i)) {
            perror("camera: queue buffer");
            return false;
        }
    }

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(fd, VIDIOC_STREAMON, &type) != 0) {
        perror("camera: start streaming");
        return false;
    }
    return true;
}

int camera_init(const CameraConfig* config)
{
    if (config == NULL || config->device == NULL) {
        return -1;
    }
    if (s_fd >= 0) {
        fprintf(stderr, "camera: already open, call camera_cleanup() first\n");
        return -1;
    }

    int fd = open(config->device, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "camera: cannot open %s: %s\n", config->device, strerror(errno));
        return -1;
    }

    struct v4l2_capability cap;
    memset(&cap, 0, sizeof(cap));
    if (xioctl(fd, VIDIOC_QUERYCAP, &cap) != 0) {
        fprintf(stderr, "camera: %s is not a video device\n", config->device);
        close(fd);
        return -1;
    }
    uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    if (!(caps & V4L2_CAP_VIDEO_CAPTURE) || !(caps & V4L2_CAP_STREAMING)) {
        fprintf(stderr, "camera: %s (%s) cannot capture video. A webcam shows up as two devices: "
                "use the lower-numbered one.\n", config->device, (const char*)cap.card);
        close(fd);
        return -1;
    }

    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = (uint32_t)config->width;
    fmt.fmt.pix.height = (uint32_t)config->height;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
    fmt.fmt.pix.field = V4L2_FIELD_ANY;
    if (xioctl(fd, VIDIOC_S_FMT, &fmt) != 0) {
        // Drivers should answer with the nearest format they have; a few refuse instead.
        // Then take the format the device is already set to, if it is one we can read.
        int err = errno;
        memset(&fmt, 0, sizeof(fmt));
        fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (err == EBUSY || xioctl(fd, VIDIOC_G_FMT, &fmt) != 0) {
            fprintf(stderr, "camera: cannot set the format on %s: %s%s\n", config->device,
                    strerror(err), err == EBUSY ? " (another program is using the camera)" : "");
            close(fd);
            return -1;
        }
    }
    uint32_t pf = fmt.fmt.pix.pixelformat;
    if (!lumaLayout(pf, &s_pixelStep, &s_lumaOffset)) {
        fprintf(stderr, "camera: %s only offers format %c%c%c%c at this size; YUYV is needed\n",
                config->device, pf & 0xFF, (pf >> 8) & 0xFF, (pf >> 16) & 0xFF, (pf >> 24) & 0xFF);
        close(fd);
        return -1;
    }
    s_width = (int)fmt.fmt.pix.width;
    s_height = (int)fmt.fmt.pix.height;
    s_stride = (int)fmt.fmt.pix.bytesperline;
    if (s_stride < s_width * s_pixelStep) {
        s_stride = s_width * s_pixelStep;
    }
    s_minBytes = (size_t)s_lumaOffset + (size_t)(s_height - 1) * (size_t)s_stride +
                 (size_t)(s_width - 1) * (size_t)s_pixelStep + 1;

    // Frame rate. Webcams tie it to the size (bigger pictures come slower), so ask after the
    // format is set and report what was really granted.
    s_fps = 0.0;
    struct v4l2_streamparm parm;
    memset(&parm, 0, sizeof(parm));
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    parm.parm.capture.timeperframe.numerator = 1;
    parm.parm.capture.timeperframe.denominator = (uint32_t)(config->fps > 0 ? config->fps : 30);
    if (xioctl(fd, VIDIOC_S_PARM, &parm) == 0 || xioctl(fd, VIDIOC_G_PARM, &parm) == 0) {
        if (parm.parm.capture.timeperframe.numerator > 0) {
            s_fps = (double)parm.parm.capture.timeperframe.denominator /
                    (double)parm.parm.capture.timeperframe.numerator;
        }
    }

    printf("camera: opened %s (%s) at %dx%d, format %c%c%c%c, %.1f fps\n", config->device,
           (const char*)cap.card, s_width, s_height, pf & 0xFF, (pf >> 8) & 0xFF,
           (pf >> 16) & 0xFF, (pf >> 24) & 0xFF, s_fps);
    if (s_width != config->width || s_height != config->height) {
        printf("camera: note, %dx%d was asked for\n", config->width, config->height);
    }
    if (config->fps > 0 && s_fps > 0.0 && s_fps < config->fps - 0.5) {
        fprintf(stderr, "camera: warning, %d fps was asked for but the camera gives %.1f at this "
                "size and format\n", config->fps, s_fps);
    }

    static bool controlsShown = false;       // the control ranges are worth printing once
    if (config->exposure100us > 0 &&
        lockExposure(fd, config->exposure100us, !controlsShown) != 0) {
        fprintf(stderr, "camera: warning, exposure not locked; markers may not stand out\n");
    }
    controlsShown = true;

    if (!startStreaming(fd)) {
        releaseBuffers(fd);
        close(fd);
        return -1;
    }

    pthread_mutex_lock(&s_controlLock);
    s_fd = fd;
    s_streaming = true;
    s_heldIndex = -1;
    pthread_mutex_unlock(&s_controlLock);
    return 0;
}

int camera_setExposure(int exposure100us)
{
    if (exposure100us <= 0) {
        return -1;
    }
    pthread_mutex_lock(&s_controlLock);
    int rc = (s_fd >= 0) ? lockExposure(s_fd, exposure100us, false) : -1;
    pthread_mutex_unlock(&s_controlLock);
    return rc;
}

double camera_getFps(void)
{
    return s_fps;
}

int camera_grab(CameraFrame* frame, int timeoutMs)
{
    if (s_fd < 0 || !s_streaming || frame == NULL) {
        return CAMERA_ERROR;
    }
    if (s_heldIndex >= 0) {                  // give the previous frame back to the driver
        int held = s_heldIndex;
        s_heldIndex = -1;
        if (!queueBuffer(s_fd, (unsigned int)held)) {
            return CAMERA_ERROR;
        }
    }

    int64_t deadline = nowMs() + timeoutMs;
    for (;;) {
        int64_t remaining = deadline - nowMs();
        struct pollfd pfd = { .fd = s_fd, .events = POLLIN, .revents = 0 };
        int rc = poll(&pfd, 1, remaining > 0 ? (int)remaining : 0);
        if (rc < 0) {
            if (errno == EINTR) {
                continue;
            }
            return CAMERA_ERROR;
        }
        if (rc == 0) {
            return CAMERA_TIMEOUT;
        }
        if (!(pfd.revents & POLLIN)) {       // POLLERR / POLLHUP: stream stopped or unplugged
            return CAMERA_ERROR;
        }

        // Take every finished frame and keep only the newest.
        bool haveFrame = false;
        struct v4l2_buffer newest;
        memset(&newest, 0, sizeof(newest));
        for (;;) {
            struct v4l2_buffer buf;
            memset(&buf, 0, sizeof(buf));
            buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            buf.memory = V4L2_MEMORY_MMAP;
            if (xioctl(s_fd, VIDIOC_DQBUF, &buf) != 0) {
                if (errno == EAGAIN) {
                    break;
                }
                if (haveFrame) {             // use what we have; the error shows up next time
                    break;
                }
                return CAMERA_ERROR;
            }
            if (buf.index >= s_bufferCount) {
                return CAMERA_ERROR;
            }
            bool damaged = (buf.flags & V4L2_BUF_FLAG_ERROR) || buf.bytesused < s_minBytes;
            if (damaged) {
                if (!queueBuffer(s_fd, buf.index)) {
                    return CAMERA_ERROR;
                }
                continue;
            }
            if (haveFrame && !queueBuffer(s_fd, newest.index)) {
                return CAMERA_ERROR;
            }
            newest = buf;
            haveFrame = true;
        }
        if (!haveFrame) {
            continue;                        // only damaged frames so far: keep waiting
        }

        s_heldIndex = (int)newest.index;
        frame->luma = (const uint8_t*)s_buffers[newest.index].start + s_lumaOffset;
        frame->width = s_width;
        frame->height = s_height;
        frame->stride = s_stride;
        frame->pixelStep = s_pixelStep;

        // The driver stamps the frame when it was captured; fall back to "now" if that clock
        // is not the monotonic one or the value is implausible.
        int64_t now = nowMs();
        int64_t stamp = (int64_t)newest.timestamp.tv_sec * 1000 + newest.timestamp.tv_usec / 1000;
        bool monotonic = (newest.flags & V4L2_BUF_FLAG_TIMESTAMP_MASK) ==
                         V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
        frame->timestampMs = (monotonic && stamp <= now && now - stamp < 1000) ? stamp : now;
        return CAMERA_OK;
    }
}

void camera_cleanup(void)
{
    pthread_mutex_lock(&s_controlLock);
    int fd = s_fd;
    s_fd = -1;
    s_streaming = false;
    s_heldIndex = -1;
    pthread_mutex_unlock(&s_controlLock);
    if (fd < 0) {
        return;
    }
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    xioctl(fd, VIDIOC_STREAMOFF, &type);
    releaseBuffers(fd);
    close(fd);
}
