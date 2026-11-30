// vision_feed.cpp - live feed for a web browser (http://<board-ip>:8080) with the tuning
// controls, and the overlay drawing. A debugging aid: nothing here runs unless a browser is
// connected or a snapshot is asked for, and its thread has the lowest priority, so it cannot
// slow the measurement threads down.
//
// This is the only file of the project that uses OpenCV (drawing, JPEG and PNG encoding).
#include "vision_internal.h"

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

using Clock = std::chrono::steady_clock;

namespace {

const int kFeedNice = 19;                                  // lowest priority in the program
const std::chrono::milliseconds kFramePeriod(100);         // 10 pictures a second to browsers
const int kJpegQuality = 70;

std::thread s_thread;
std::atomic<bool> s_running{false};
int s_listenFd = -1;
int s_wakeFd = -1;                                         // wakes the thread up for shutdown

// Hand-over of one picture from the vision thread. The feed asks (s_wantFrame), the vision
// thread copies its next frame in and signals.
std::mutex s_frameMutex;                                   // protects the block below
std::condition_variable s_frameCv;
std::vector<uint8_t> s_frameGray;
int s_frameW = 0, s_frameH = 0;
VisionState s_frameState;
Tuning s_frameTune;
bool s_frameReady = false;
std::atomic<bool> s_wantFrame{false};

void quietOpenCv(void)
{
    // OpenCV would otherwise start a pool of worker threads, one per CPU core, that spin
    // between jobs. Keep its work in the (low priority) thread that asked for it.
    static std::once_flag once;
    std::call_once(once, [] { cv::setNumThreads(1); });
}

// Copy the brightness plane into a plain grey picture, stretched from the camera's range
// (16 = black, 235 = white) to 0-255 so it looks the way the threshold scale counts.
void toGray(const LumaImage& img, uint8_t* dst)
{
    static uint8_t lut[256];
    static std::once_flag once;
    std::call_once(once, [] {
        for (int v = 0; v < 256; v++)
            lut[v] = (uint8_t)std::clamp((v - 16) * 255 / 219, 0, 255);
    });
    for (int y = 0; y < img.height; y++) {
        const uint8_t* src = img.data + (size_t)y * img.stride;
        uint8_t* out = dst + (size_t)y * img.width;
        for (int x = 0; x < img.width; x++)
            out[x] = lut[src[x * img.pixelStep]];
    }
}

// ---------------------------------------------------------------- overlay

void drawOverlay(cv::Mat& img, const VisionState& st, const Tuning& t)
{
    const cv::Scalar white(255, 255, 255), red(0, 0, 255), yellow(0, 255, 255), grey(150, 150, 150),
        cyan(255, 200, 0), orange(0, 128, 255);
    const int font = cv::FONT_HERSHEY_SIMPLEX;

    if (t.roi[2] > t.roi[0]) {                             // search window
        cv::rectangle(img, cv::Point(t.roi[0], t.roi[1]), cv::Point(t.roi[2] - 1, t.roi[3] - 1), cyan, 1);
        cv::putText(img, "search window", cv::Point(t.roi[0] + 4, t.roi[1] + 14), font, 0.4, cyan, 1);
    }

    int joints = std::min(st.jointCount, st.markerCount);  // the joints measured on come first
    for (int i = 0; i < st.markerCount; i++) {
        const VisionMarker& m = st.markers[i];
        cv::Point p(cvRound(m.x), cvRound(m.y));
        if (!m.isBack) {                                   // too wide to be a back dot
            int h = std::max(10, cvRound(m.width / 2) + 4);
            cv::rectangle(img, p - cv::Point(h, h), p + cv::Point(h, h), grey, 1);
            cv::putText(img, "ignored", p + cv::Point(h + 4, 4), font, 0.4, grey, 1);
        } else if (i >= joints) {                          // dot size, but not one of the joints
            cv::circle(img, p, 7, joints > 0 ? grey : red, 1, cv::LINE_AA);
            if (joints > 0)
                cv::putText(img, "extra", p + cv::Point(10, 4), font, 0.4, grey, 1);
        }
        if (t.info) {                                      // under the marker (or under its box)
            char txt[48];
            snprintf(txt, sizeof txt, "w%.0f a%d", m.width, m.area);
            int below = m.isBack ? 26 : std::max(10, cvRound(m.width / 2) + 4) + 14;
            cv::putText(img, txt, p + cv::Point(-24, below), font, 0.4, white, 1);
        }
    }

    // Back skeleton: the joints in order, the shoulder-hip line and the height of the arch.
    float deg = 0, depth = 0;
    int apex = -1;
    bool measured = measureArch(st.markers, joints, &deg, &depth, &apex);
    for (int i = 1; i < joints; i++)
        cv::line(img, cv::Point(cvRound(st.markers[i - 1].x), cvRound(st.markers[i - 1].y)),
                 cv::Point(cvRound(st.markers[i].x), cvRound(st.markers[i].y)), yellow, 2, cv::LINE_AA);
    if (measured && joints >= 3) {
        const VisionMarker& a = st.markers[0];
        const VisionMarker& b = st.markers[joints - 1];
        cv::line(img, cv::Point(cvRound(a.x), cvRound(a.y)), cv::Point(cvRound(b.x), cvRound(b.y)),
                 white, 1, cv::LINE_AA);
    }
    for (int i = 0; i < joints; i++) {
        cv::Point p(cvRound(st.markers[i].x), cvRound(st.markers[i].y));
        if (t.mask)                                        // keep the dot's own pixels visible
            cv::circle(img, p, 9, red, 2, cv::LINE_AA);
        else
            cv::circle(img, p, 6, red, cv::FILLED, cv::LINE_AA);
        if (measured && i == apex && deg > 0)
            cv::circle(img, p, 12, yellow, 2, cv::LINE_AA);
    }

    char line1[160], line2[160];
    snprintf(line1, sizeof line1, "%.1f fps  %.2f ms  cpu %.1f%%  thr %d  exp %d  group %d  dot<=%d%s",
             st.fps, st.procMs, st.cpuPercent, t.threshold, t.exposure, t.groupPx, t.dotSizePx,
             t.mask ? "  [MASK]" : "");
    bool good = st.archValid && !st.tooBright;
    if (st.tooBright)
        snprintf(line2, sizeof line2, "TOO BRIGHT: lower the exposure or raise the threshold");
    else if (st.archValid)
        snprintf(line2, sizeof line2, "back dots: %d   arch %.0f deg / %.0f px%s", st.backCount,
                 st.archDeg, st.archDepthPx, st.jointCount > 0 ? "" : "   (held: a dot is hidden)");
    else
        snprintf(line2, sizeof line2, "back dots: %d   arch: needs 3 or more in a line", st.backCount);
    cv::rectangle(img, cv::Point(0, 0), cv::Point(img.cols, 46), cv::Scalar(0, 0, 0), cv::FILLED);
    cv::putText(img, line1, cv::Point(8, 18), font, 0.45, white, 1);
    cv::putText(img, line2, cv::Point(8, 38), font, 0.48, good ? yellow : orange, 1);
}

// ---------------------------------------------------------------- web page

const char kPage[] = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<title>vision live feed</title><style>
body{margin:0;background:#111;color:#ddd;font:14px sans-serif;text-align:center}
img{max-width:100%;cursor:crosshair;margin-top:6px;user-select:none}
table{margin:8px auto;border-collapse:collapse}td{padding:3px 8px}
button{padding:3px 10px;margin:0 2px}.v{min-width:56px;font-weight:bold;color:#fff}
kbd{background:#333;border-radius:3px;padding:0 4px;color:#aaa}
</style></head><body>
<img id="v" src="/stream" alt="live feed" draggable="false">
<p id="st">connecting...</p>
<p>Drag on the picture: search window (only look for the dots inside it) &middot;
Right-click: whole picture again</p>
<p id="msg" style="min-height:1.2em;color:#fc6"></p>
<table id="t"></table>
<p><button onclick="toggle('mask')">mask view <kbd>m</kbd></button>
<button onclick="toggle('info')">marker sizes <kbd>i</kbd></button>
<button onclick="clearRoi()">whole picture <kbd>c</kbd></button>
<button onclick="snap()">snapshot <kbd>s</kbd></button>
<button onclick="save()">save settings <kbd>w</kbd></button></p>
<script>
const rows=[['threshold','Threshold',10,'+','-'],['exposure','Exposure (100 us)',10,']','['],
 ['group','Grouping distance',2,'k','j'],['dot','Dot size (back dot if narrower)',5,'.',',']];
let S={};
const v=document.getElementById('v'), t=document.getElementById('t'), msg=document.getElementById('msg'),
 st=document.getElementById('st');
t.innerHTML=rows.map(r=>`<tr><td style="text-align:right">${r[1]}</td>
 <td><button onclick="step('${r[0]}',-${r[2]})">&minus;</button> <kbd>${r[4]}</kbd></td>
 <td class="v" id="${r[0]}">-</td><td><kbd>${r[3]}</kbd> <button onclick="step('${r[0]}',${r[2]})">+</button></td></tr>`).join('');
function render(){ for(const r of rows){ document.getElementById(r[0]).textContent=S[r[0]]; }
  st.textContent = !S.camera ? 'camera: NO FRAMES' : (S.tooBright ? 'too bright: lower the exposure or raise the threshold' :
   `back dots: ${S.backCount} · arch: ${S.arch<0?'-':S.arch.toFixed(0)+' deg'}`) +
   ` · ${S.fps.toFixed(1)} fps · ${S.procMs.toFixed(2)} ms per frame · vision thread ${S.cpu.toFixed(1)} % CPU` +
   (S.roi ? ` · window ${S.roi.join(',')}` : ''); }
function refresh(){ fetch('/state').then(r=>r.json()).then(j=>{S=j;render();}).catch(()=>{st.textContent='not connected';}); }
function set(q){ fetch('/set?'+q).then(refresh); }
function step(k,d){ set(k+'='+(+S[k]+d)); }
function toggle(k){ set(k+'='+(S[k]?0:1)); }
function clearRoi(){ set('roi_x0=0&roi_y0=0&roi_x1=0&roi_y1=0'); }
function note(s){ msg.textContent=s; setTimeout(()=>{msg.textContent='';},3000); }
function snap(){ fetch('/snapshot').then(r=>r.text()).then(note); }
function save(){ fetch('/save').then(r=>r.text()).then(note); }
function at(e){ const b=v.getBoundingClientRect();
  return [Math.round((e.clientX-b.left)*v.naturalWidth/b.width), Math.round((e.clientY-b.top)*v.naturalHeight/b.height)]; }
let from=null;
v.onmousedown=e=>{ if(e.button===0){ from=at(e); e.preventDefault(); } };
window.onmouseup=e=>{ if(!from||e.button!==0) return; const to=at(e), a=from; from=null;
  const x0=Math.min(a[0],to[0]), x1=Math.max(a[0],to[0]), y0=Math.min(a[1],to[1]), y1=Math.max(a[1],to[1]);
  if(x1-x0>=16 && y1-y0>=16) set(`roi_x0=${x0}&roi_y0=${y0}&roi_x1=${x1}&roi_y1=${y1}`); };
v.oncontextmenu=e=>{ e.preventDefault(); clearRoi(); };
const keys={'+':['threshold',10],'=':['threshold',10],'-':['threshold',-10],']':['exposure',10],
 '[':['exposure',-10],'k':['group',2],'j':['group',-2],'.':['dot',5],',':['dot',-5]};
document.onkeydown=e=>{ const k=keys[e.key]; if(k){ step(k[0],k[1]); e.preventDefault(); return; }
  if(e.key==='m') toggle('mask'); else if(e.key==='i') toggle('info'); else if(e.key==='c') clearRoi();
  else if(e.key==='s') snap(); else if(e.key==='w') save();
  else if(e.key==='f'){ document.fullscreenElement ? document.exitFullscreen() : v.requestFullscreen(); } };
setInterval(refresh,700); refresh();
</script></body></html>)HTML";

// ---------------------------------------------------------------- HTTP

bool sendAll(int fd, const void* data, size_t len)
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

void sendText(int fd, const char* type, const std::string& body)
{
    char hdr[192];
    int n = snprintf(hdr, sizeof hdr,
                     "HTTP/1.0 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-cache\r\nConnection: close\r\n\r\n", type, body.size());
    if (sendAll(fd, hdr, (size_t)n))
        sendAll(fd, body.data(), body.size());
}

// Answer one request. Returns true if the socket became a live-feed client (kept open).
bool handleRequest(int fd)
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
        if (query) vision_applySettings(query + 1);
        sendText(fd, "application/json", vision_stateJson());
        return false;
    }
    if (strcmp(path, "/state") == 0) {
        sendText(fd, "application/json", vision_stateJson());
        return false;
    }
    if (strcmp(path, "/save") == 0) {
        std::string where;
        sendText(fd, "text/plain", vision_saveSettings(&where) ? "settings saved to " + where
                                                               : std::string("could not save settings"));
        return false;
    }
    if (strcmp(path, "/snapshot") == 0) {
        std::string file = vision_snapshotPath();
        vision_requestOverlay(file.c_str());
        sendText(fd, "text/plain", "saving " + file);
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

void feedThread(void)
{
    pthread_setname_np(pthread_self(), "vision-feed");
    vision_setThreadNice(kFeedNice);
    quietOpenCv();

    std::vector<int> clients;
    std::vector<uchar> jpeg;
    const std::vector<int> jpegParams = { cv::IMWRITE_JPEG_QUALITY, kJpegQuality };
    std::vector<uint8_t> gray;
    cv::Mat bgr;
    Clock::time_point nextFrame = Clock::now();

    while (s_running) {
        // Sleep until a browser connects or sends a request, or the next picture is due.
        int waitMs = -1;
        if (!clients.empty()) {
            auto left = std::chrono::duration_cast<std::chrono::milliseconds>(nextFrame - Clock::now());
            waitMs = (int)std::clamp<long long>(left.count(), 0, 1000);
        }
        pollfd pfds[2] = { { s_listenFd, POLLIN, 0 }, { s_wakeFd, POLLIN, 0 } };
        if (poll(pfds, 2, waitMs) > 0 && (pfds[0].revents & POLLIN)) {
            int fd = accept(s_listenFd, nullptr, nullptr);
            if (fd >= 0) {
                timeval tv = { 0, 300000 };          // a stalled browser cannot block us long
                setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
                if (handleRequest(fd))
                    clients.push_back(fd);
                else
                    close(fd);
            }
        }
        if (!s_running) break;
        if (clients.empty() || Clock::now() < nextFrame) continue;
        nextFrame = Clock::now() + kFramePeriod;

        // Ask the vision thread for its next frame and wait for it.
        VisionState st;
        Tuning t;
        int w = 0, h = 0;
        {
            std::unique_lock<std::mutex> lock(s_frameMutex);
            s_frameReady = false;
            s_wantFrame = true;
            s_frameCv.wait_for(lock, std::chrono::milliseconds(300),
                               [] { return s_frameReady || !s_running; });
            s_wantFrame = false;
            if (!s_frameReady) continue;             // the camera is not delivering
            gray.swap(s_frameGray);
            w = s_frameW;
            h = s_frameH;
            st = s_frameState;
            t = s_frameTune;
        }

        cv::Mat grayMat(h, w, CV_8UC1, gray.data());
        cv::cvtColor(grayMat, bgr, cv::COLOR_GRAY2BGR);
        drawOverlay(bgr, st, t);
        if (!cv::imencode(".jpg", bgr, jpeg, jpegParams)) continue;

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
    }
    for (int fd : clients) close(fd);
}

} // namespace

// ---------------------------------------------------------------- used by vision.cpp

void feed_start(int port)
{
    if (s_thread.joinable()) return;
    int lfd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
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
    s_listenFd = lfd;
    s_wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    s_running = true;
    s_thread = std::thread(feedThread);
    printf("vision: live feed at http://<board-ip>:%d\n", port);
}

void feed_stop(void)
{
    if (!s_thread.joinable()) return;
    s_running = false;
    uint64_t one = 1;
    if (s_wakeFd >= 0 && write(s_wakeFd, &one, sizeof one) < 0) {
        // the thread still stops at its next wake-up
    }
    s_frameCv.notify_all();
    s_thread.join();
    close(s_listenFd);
    if (s_wakeFd >= 0) close(s_wakeFd);
    s_listenFd = s_wakeFd = -1;
    s_wantFrame = false;
}

bool feed_wantsFrame(void)
{
    return s_wantFrame.load(std::memory_order_relaxed);
}

void feed_deliver(const LumaImage& img, const uint8_t* mask, const VisionState& st, const Tuning& t)
{
    std::lock_guard<std::mutex> lock(s_frameMutex);
    if (!s_wantFrame) return;
    size_t pixels = (size_t)img.width * img.height;
    s_frameGray.resize(pixels);
    if (mask)
        memcpy(s_frameGray.data(), mask, pixels);
    else
        toGray(img, s_frameGray.data());
    s_frameW = img.width;
    s_frameH = img.height;
    s_frameState = st;
    s_frameTune = t;
    s_frameReady = true;
    s_wantFrame = false;
    s_frameCv.notify_one();
}

bool feed_saveOverlay(const std::string& path, const LumaImage& img, const VisionState& st,
                      const Tuning& t)
{
    quietOpenCv();
    cv::Mat gray(img.height, img.width, CV_8UC1), bgr;
    toGray(img, gray.data);
    cv::cvtColor(gray, bgr, cv::COLOR_GRAY2BGR);
    Tuning noMask = t;
    noMask.mask = false;
    drawOverlay(bgr, st, noMask);
    return cv::imwrite(path, bgr);
}
