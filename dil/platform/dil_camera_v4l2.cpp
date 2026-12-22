// A picture from the first camera on Linux, through V4L2 directly (D92 stage 4):
//
// - the first /dev/videoN that captures video and is not an infrared sensor alone
//   (one whose only formats are grey: Windows Hello's kind, listed beside the webcam);
// - YUYV when it has it, else Motion JPEG (decoded by dil_jpeg, which takes a frame
//   with no Huffman tables of its own);
// - the largest size the driver gives for 1920x1080 asked;
// - about a second of frames, for its exposure to settle; the last is the picture.
//
// Streaming through mmap()ed buffers: what every UVC driver has (read() is optional).
//
// rdil: rdil-sys's linux/camera.rs.

#include "dil/platform/dil_camera_v4l2.h"

#include "dil/runtime/dil_jpeg.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace dil {
namespace platform {
namespace v4l2 {
namespace {

int xioctl(int fd, unsigned long request, void* arg)
{
    int r;
    do
        r = ioctl(fd, request, arg);
    while (r < 0 && errno == EINTR);
    return r;
}

struct Mapped
{
    void*  ptr = MAP_FAILED;
    size_t len = 0;
};

// Closes the device and unmaps its buffers however capture() leaves.
struct Device
{
    int                 fd = -1;
    std::vector<Mapped> maps;
    bool                streaming = false;
    ~Device()
    {
        if (streaming)
        {
            int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            xioctl(fd, VIDIOC_STREAMOFF, &type);
        }
        for (Mapped& m : maps)
            if (m.ptr != MAP_FAILED)
                munmap(m.ptr, m.len);
        if (fd >= 0)
            close(fd);
    }
};

bool is_grey(uint32_t f)
{
    return f == V4L2_PIX_FMT_GREY || f == V4L2_PIX_FMT_Y10 || f == V4L2_PIX_FMT_Y12 || f == V4L2_PIX_FMT_Y16;
}

bool capture(Device& d, uint32_t pixelformat, std::vector<uint8_t>& rgba, int& w, int& h, std::string& error,
             std::vector<std::string>& notes)
{
    v4l2_format f;
    memset(&f, 0, sizeof f);
    f.type                = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    f.fmt.pix.width       = 1920;
    f.fmt.pix.height      = 1080;
    f.fmt.pix.pixelformat = pixelformat;
    f.fmt.pix.field       = V4L2_FIELD_NONE;
    if (xioctl(d.fd, VIDIOC_S_FMT, &f) < 0)
    {
        error = "the camera refused its picture format";
        return false;
    }
    const int      fw = (int)f.fmt.pix.width, fh = (int)f.fmt.pix.height;
    int            stride = (int)f.fmt.pix.bytesperline;
    const uint32_t got    = f.fmt.pix.pixelformat;
    if (fw <= 0 || fh <= 0 || (got != V4L2_PIX_FMT_YUYV && got != V4L2_PIX_FMT_MJPEG && got != V4L2_PIX_FMT_JPEG))
    {
        error = "the camera gave a picture format DIL does not read";
        return false;
    }
    v4l2_requestbuffers req;
    memset(&req, 0, sizeof req);
    req.count  = 4;
    req.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(d.fd, VIDIOC_REQBUFS, &req) < 0 || req.count == 0)
    {
        error = "the camera gave no buffers";
        return false;
    }
    for (uint32_t i = 0; i < req.count; ++i)
    {
        v4l2_buffer b;
        memset(&b, 0, sizeof b);
        b.index  = i;
        b.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        if (xioctl(d.fd, VIDIOC_QUERYBUF, &b) < 0)
        {
            error = "the camera's buffer could not be found";
            return false;
        }
        Mapped m;
        m.len = b.length;
        m.ptr = mmap(nullptr, b.length, PROT_READ, MAP_SHARED, d.fd, b.m.offset);
        if (m.ptr == MAP_FAILED)
        {
            error = "the camera's buffer could not be mapped";
            return false;
        }
        d.maps.push_back(m);
        if (xioctl(d.fd, VIDIOC_QBUF, &b) < 0)
        {
            error = "the camera would not take its buffer";
            return false;
        }
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(d.fd, VIDIOC_STREAMON, &type) < 0)
    {
        error = "the camera would not start (is it in use?)";
        return false;
    }
    d.streaming = true;
    // A second of frames, the last kept; 3 s at most for a slow one.
    using clock      = std::chrono::steady_clock;
    const auto start = clock::now();
    auto since = [&] { return std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - start).count(); };
    std::vector<uint8_t> last;
    int                  frames = 0;
    while (since() < 3000 && (frames < 30 || since() < 1000))
    {
        pollfd p = { d.fd, POLLIN, 0 };
        if (poll(&p, 1, 1000) <= 0)
            continue;
        v4l2_buffer b;
        memset(&b, 0, sizeof b);
        b.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        b.memory = V4L2_MEMORY_MMAP;
        if (xioctl(d.fd, VIDIOC_DQBUF, &b) < 0)
            continue;
        if (b.index < d.maps.size() && b.bytesused > 0)
        {
            const size_t n = std::min<size_t>(b.bytesused, d.maps[b.index].len);
            const auto*  p8 = static_cast<const uint8_t*>(d.maps[b.index].ptr);
            last.assign(p8, p8 + n);
            ++frames;
        }
        xioctl(d.fd, VIDIOC_QBUF, &b);
    }
    if (last.empty())
    {
        error = "the camera gave no picture";
        return false;
    }
    notes.push_back("camera: " + std::to_string(fw) + "x" + std::to_string(fh) +
                    (got == V4L2_PIX_FMT_YUYV ? " YUYV, " : " Motion JPEG, ") + std::to_string(frames) + " frames");
    if (got == V4L2_PIX_FMT_YUYV)
    {
        if (stride < fw * 2)
            stride = fw * 2;
        if (last.size() < (size_t)stride * (size_t)(fh - 1) + (size_t)fw * 2)
        {
            error = "the camera's picture is smaller than its format says";
            return false;
        }
        yuyv_to_rgba(last.data(), fw, fh, stride, rgba);
        w = fw;
        h = fh;
        return true;
    }
    std::string why;
    if (!decode_jpeg(last.data(), last.size(), rgba, w, h, why))
    {
        error = "the camera's picture could not be read (" + why + ")";
        return false;
    }
    return true;
}

} // namespace

void yuyv_to_rgba(const uint8_t* src, int w, int h, int stride, std::vector<uint8_t>& out)
{
    out.assign((size_t)w * (size_t)h * 4, 255);
    auto clamp = [](int v) { v >>= 8; return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); };
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* row = src + (size_t)y * (size_t)stride;
        for (int x = 0; x + 1 < w; x += 2)
        {
            const uint8_t* p = row + x * 2;
            const int      u = p[1] - 128, v = p[3] - 128;
            const uint8_t  ys[2] = { p[0], p[2] };
            for (int k = 0; k < 2; ++k)
            {
                const int c = 298 * (ys[k] - 16) + 128;
                uint8_t*  o = &out[((size_t)y * (size_t)w + (size_t)(x + k)) * 4];
                o[0]        = clamp(c + 409 * v);
                o[1]        = clamp(c - 100 * u - 208 * v);
                o[2]        = clamp(c + 516 * u);
            }
        }
    }
}

bool capture_frame(std::vector<uint8_t>& rgba, int& w, int& h, std::string& error, std::vector<std::string>& notes)
{
    std::vector<int> nodes;
    if (DIR* dir = opendir("/dev"))
    {
        while (dirent* e = readdir(dir))
            if (strncmp(e->d_name, "video", 5) == 0 && e->d_name[5] >= '0' && e->d_name[5] <= '9')
                nodes.push_back(atoi(e->d_name + 5));
        closedir(dir);
    }
    std::sort(nodes.begin(), nodes.end());
    bool busy = false;
    for (int n : nodes)
    {
        const std::string path = "/dev/video" + std::to_string(n);
        Device            d;
        d.fd = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (d.fd < 0)
        {
            busy = true;   // there, but not ours to open (in use, or no permission)
            continue;
        }
        v4l2_capability cap;
        memset(&cap, 0, sizeof cap);
        if (xioctl(d.fd, VIDIOC_QUERYCAP, &cap) < 0)
            continue;
        const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
        if (!(caps & V4L2_CAP_VIDEO_CAPTURE) || !(caps & V4L2_CAP_STREAMING))
            continue;   // a metadata node, an output
        std::vector<uint32_t> have;
        for (uint32_t i = 0; i < 64; ++i)
        {
            v4l2_fmtdesc fd;
            memset(&fd, 0, sizeof fd);
            fd.index = i;
            fd.type  = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            if (xioctl(d.fd, VIDIOC_ENUM_FMT, &fd) < 0)
                break;
            have.push_back(fd.pixelformat);
        }
        uint32_t pick = 0;
        for (uint32_t want : { (uint32_t)V4L2_PIX_FMT_YUYV, (uint32_t)V4L2_PIX_FMT_MJPEG, (uint32_t)V4L2_PIX_FMT_JPEG })
            if (!pick && std::find(have.begin(), have.end(), want) != have.end())
                pick = want;
        const bool ir = !have.empty() && std::all_of(have.begin(), have.end(), is_grey);
        notes.push_back("camera " + path + ": " + std::string((const char*)cap.card) +
                        (ir ? " (infrared, skipped)" : !pick ? " (no format DIL reads, skipped)" : ""));
        if (ir || !pick)
            continue;
        return capture(d, pick, rgba, w, h, error, notes);
    }
    error = busy ? "the camera could not be opened (is it in use, or is this user not in the video group?)"
                 : "there is no camera";
    return false;
}

} // namespace v4l2
} // namespace platform
} // namespace dil
