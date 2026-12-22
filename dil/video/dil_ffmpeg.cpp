// Loads FFmpeg's shared libraries from beside the program. See dil_ffmpeg.h.

#include "dil/video/dil_ffmpeg.h"

#include "dil/runtime/dil_log.h"

#include <mutex>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <limits.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <mach-o/dyld.h>
#include <stdlib.h>
#endif
#endif

#define DIL_STR2(x) #x
#define DIL_STR(x) DIL_STR2(x)

namespace dil {
namespace video {

namespace {

#if defined(_WIN32)

std::wstring program_dir()
{
    wchar_t path[32768];
    const DWORD n = ::GetModuleFileNameW(nullptr, path, 32768);
    std::wstring p(path, n);
    const size_t s = p.find_last_of(L'\\');
    return s == std::wstring::npos ? std::wstring() : p.substr(0, s + 1);
}

void* open_lib(const char* name, std::string& err)
{
    std::wstring w = program_dir();
    for (const char* c = name; *c; ++c)
        w += (wchar_t)*c;
    HMODULE h = ::LoadLibraryExW(w.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h)
        err = std::string("cannot load ") + name + " (error " + std::to_string(::GetLastError()) + ")";
    return (void*)h;
}

void* symbol(void* lib, const char* name) { return (void*)::GetProcAddress((HMODULE)lib, name); }

#elif defined(__APPLE__)

std::string program_dir()
{
    char     path[PATH_MAX];
    uint32_t n = sizeof path;
    if (_NSGetExecutablePath(path, &n) != 0)
        return {};
    char real[PATH_MAX];
    std::string p = ::realpath(path, real) ? std::string(real) : std::string(path);
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? std::string() : p.substr(0, s + 1);
}

// Beside the program (Contents/MacOS), else in the bundle's Frameworks or
// Resources: the libraries are named @rpath/lib<name>.<major>.dylib, and
// loaded in order, so each finds the ones it needs already there by that name.
void* open_lib(const char* name, std::string& err)
{
    for (const char* sub : { "", "Frameworks/", "../Frameworks/", "../Resources/" })
    {
        const std::string full = program_dir() + sub + name;
        if (void* h = ::dlopen(full.c_str(), RTLD_NOW | RTLD_LOCAL))
            return h;
    }
    const char* why = ::dlerror();
    err             = std::string("cannot load ") + name + ": " + (why ? why : "");
    return nullptr;
}

void* symbol(void* lib, const char* name) { return ::dlsym(lib, name); }

#elif defined(__ANDROID__)

// The APK's libraries are opened by name: the app's namespace finds its own.
void* open_lib(const char* name, std::string& err)
{
    void* h = ::dlopen(name, RTLD_NOW | RTLD_LOCAL);
    if (!h)
    {
        const char* why = ::dlerror();
        err             = std::string("cannot load ") + name + ": " + (why ? why : "");
    }
    return h;
}

void* symbol(void* lib, const char* name) { return ::dlsym(lib, name); }

#else

std::string program_dir()
{
    char          path[PATH_MAX];
    const ssize_t n = ::readlink("/proc/self/exe", path, sizeof path);
    if (n <= 0)
        return {};
    std::string p(path, (size_t)n);
    const size_t s = p.find_last_of('/');
    return s == std::string::npos ? std::string() : p.substr(0, s + 1);
}

void* open_lib(const char* name, std::string& err)
{
    const std::string full = program_dir() + name;
    void*             h    = ::dlopen(full.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h)
    {
        const char* why = ::dlerror();
        err             = std::string("cannot load ") + name + ": " + (why ? why : "");
    }
    return h;
}

void* symbol(void* lib, const char* name) { return ::dlsym(lib, name); }

#endif

std::mutex  g_mu;
bool        g_tried = false;
Ff          g_ff;
bool        g_ok = false;
std::string g_err;

bool load()
{
#if defined(_WIN32)
    void* avutil     = open_lib("avutil-" DIL_STR(LIBAVUTIL_VERSION_MAJOR) ".dll", g_err);
    void* swresample = avutil ? open_lib("swresample-" DIL_STR(LIBSWRESAMPLE_VERSION_MAJOR) ".dll", g_err) : nullptr;
    void* swscale    = swresample ? open_lib("swscale-" DIL_STR(LIBSWSCALE_VERSION_MAJOR) ".dll", g_err) : nullptr;
    void* avcodec    = swscale ? open_lib("avcodec-" DIL_STR(LIBAVCODEC_VERSION_MAJOR) ".dll", g_err) : nullptr;
    void* avformat   = avcodec ? open_lib("avformat-" DIL_STR(LIBAVFORMAT_VERSION_MAJOR) ".dll", g_err) : nullptr;
#elif defined(__ANDROID__)
    // lib<name>.so in the APK's own library folder: by name, the loader's path for the app.
    void* avutil     = open_lib("libavutil.so", g_err);
    void* swresample = avutil ? open_lib("libswresample.so", g_err) : nullptr;
    void* swscale    = swresample ? open_lib("libswscale.so", g_err) : nullptr;
    void* avcodec    = swscale ? open_lib("libavcodec.so", g_err) : nullptr;
    void* avformat   = avcodec ? open_lib("libavformat.so", g_err) : nullptr;
#elif defined(__APPLE__) && TARGET_OS_IPHONE
    // Embedded frameworks (D92 stage 4): App.app/Frameworks/lib<name>.framework/lib<name>.
    void* avutil     = open_lib("libavutil.framework/libavutil", g_err);
    void* swresample = avutil ? open_lib("libswresample.framework/libswresample", g_err) : nullptr;
    void* swscale    = swresample ? open_lib("libswscale.framework/libswscale", g_err) : nullptr;
    void* avcodec    = swscale ? open_lib("libavcodec.framework/libavcodec", g_err) : nullptr;
    void* avformat   = avcodec ? open_lib("libavformat.framework/libavformat", g_err) : nullptr;
#elif defined(__APPLE__)
    void* avutil     = open_lib("libavutil." DIL_STR(LIBAVUTIL_VERSION_MAJOR) ".dylib", g_err);
    void* swresample = avutil ? open_lib("libswresample." DIL_STR(LIBSWRESAMPLE_VERSION_MAJOR) ".dylib", g_err) : nullptr;
    void* swscale    = swresample ? open_lib("libswscale." DIL_STR(LIBSWSCALE_VERSION_MAJOR) ".dylib", g_err) : nullptr;
    void* avcodec    = swscale ? open_lib("libavcodec." DIL_STR(LIBAVCODEC_VERSION_MAJOR) ".dylib", g_err) : nullptr;
    void* avformat   = avcodec ? open_lib("libavformat." DIL_STR(LIBAVFORMAT_VERSION_MAJOR) ".dylib", g_err) : nullptr;
#else
    // Each one's dependencies first, by full path: the loader then finds them
    // already there by SONAME, and nothing needs an rpath.
    if (!open_lib("libdrm.so.2", g_err) || !open_lib("libva.so.2", g_err) || !open_lib("libva-drm.so.2", g_err))
        return false;
    void* avutil     = open_lib("libavutil.so." DIL_STR(LIBAVUTIL_VERSION_MAJOR), g_err);
    void* swresample = avutil ? open_lib("libswresample.so." DIL_STR(LIBSWRESAMPLE_VERSION_MAJOR), g_err) : nullptr;
    void* swscale    = swresample ? open_lib("libswscale.so." DIL_STR(LIBSWSCALE_VERSION_MAJOR), g_err) : nullptr;
    void* avcodec    = swscale ? open_lib("libavcodec.so." DIL_STR(LIBAVCODEC_VERSION_MAJOR), g_err) : nullptr;
    void* avformat   = avcodec ? open_lib("libavformat.so." DIL_STR(LIBAVFORMAT_VERSION_MAJOR), g_err) : nullptr;
#endif
    if (!avformat)
        return false;

#define DIL_FF_LOAD(lib, name)                                          \
    g_ff.name = reinterpret_cast<decltype(g_ff.name)>(symbol(lib, #name)); \
    if (!g_ff.name)                                                     \
    {                                                                   \
        g_err = "FFmpeg has no " #name;                                 \
        return false;                                                   \
    }
#define DIL_FF_U(name) DIL_FF_LOAD(avutil, name)
#define DIL_FF_C(name) DIL_FF_LOAD(avcodec, name)
#define DIL_FF_F(name) DIL_FF_LOAD(avformat, name)
#define DIL_FF_S(name) DIL_FF_LOAD(swscale, name)
#define DIL_FF_R(name) DIL_FF_LOAD(swresample, name)
    DIL_FF_AVUTIL(DIL_FF_U)
    DIL_FF_AVCODEC(DIL_FF_C)
    DIL_FF_AVFORMAT(DIL_FF_F)
    DIL_FF_SWSCALE(DIL_FF_S)
    DIL_FF_SWRESAMPLE(DIL_FF_R)

    g_ff.av_log_set_level(AV_LOG_ERROR);
    return true;
}

} // namespace

const Ff* ff(std::string* err)
{
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_tried)
    {
        g_tried = true;
        g_ok    = load();
        if (!g_ok)
            ::dil::log_warning("video", "FFmpeg is not available: %s", g_err.c_str());
    }
    if (!g_ok && err)
        *err = g_err;
    return g_ok ? &g_ff : nullptr;
}

} // namespace video
} // namespace dil
