// dil::ocr over Tesseract 5 (LSTM only), the build dil/ocr/fetch_tesseract.cmake
// makes. See dil_ocr.h.

#include "dil/ocr/dil_ocr.h"

#include <tesseract/baseapi.h>
#include <tesseract/resultiterator.h>

// Leptonica's message level (leptonica/environ.h: L_SEVERITY_NONE is 6). Its
// complaints about the codecs it was built without go to stderr otherwise.
extern "C" int setMsgSeverity(int newsev);

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#include <mach-o/dyld.h>
#endif
#endif
#if defined(__ANDROID__)
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil.h"
#include <cstdio>
#endif

namespace dil {
namespace ocr {

namespace {

std::mutex  g_dir_m;
std::string g_dir;   // set_data_dir()'s, "" = not set

#if defined(_WIN32)
std::wstring widen(const std::string& s)
{
    if (s.empty())
        return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w, int len = -1)
{
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
    if (n <= 0)
        return {};
    std::string s((size_t)n, '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, w, len, &s[0], n, nullptr, nullptr);
    if (len < 0 && !s.empty() && s.back() == '\0')
        s.pop_back();
    return s;
}

bool is_dir(const std::string& p)
{
    const DWORD a = ::GetFileAttributesW(widen(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool is_file(const std::string& p)
{
    const DWORD a = ::GetFileAttributesW(widen(p).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::string exe_dir()
{
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = ::GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof buf / sizeof buf[0]));
    if (n == 0)
        return {};
    std::string p = narrow(buf, (int)n);
    const size_t slash = p.find_last_of("\\/");
    return slash == std::string::npos ? std::string() : p.substr(0, slash);
}

std::vector<std::string> list_models(const std::string& dir)
{
    std::vector<std::string> out;
    WIN32_FIND_DATAW fd;
    HANDLE h = ::FindFirstFileW(widen(dir + "\\*.traineddata").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE)
        return out;
    do
    {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        std::string name = narrow(fd.cFileName);
        out.push_back(name.substr(0, name.size() - std::strlen(".traineddata")));
    } while (::FindNextFileW(h, &fd));
    ::FindClose(h);
    return out;
}
const char kSep = '\\';
#else
bool is_dir(const std::string& p)
{
    struct stat st;
    return ::stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool is_file(const std::string& p)
{
    struct stat st;
    return ::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string exe_dir()
{
    char buf[4096];
#if defined(__APPLE__)
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) != 0)
        return {};
    char real[4096];
    std::string p = ::realpath(buf, real) ? std::string(real) : std::string(buf);
#else
    const ssize_t n = ::readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0)
        return {};
    std::string p(buf, (size_t)n);
#endif
    const size_t slash = p.find_last_of('/');
    return slash == std::string::npos ? std::string() : p.substr(0, slash);
}

std::vector<std::string> list_models(const std::string& dir)
{
    std::vector<std::string> out;
    DIR* d = ::opendir(dir.c_str());
    if (!d)
        return out;
    const std::string ext = ".traineddata";
    while (dirent* e = ::readdir(d))
    {
        std::string name = e->d_name;
        if (name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0)
            out.push_back(name.substr(0, name.size() - ext.size()));
    }
    ::closedir(d);
    return out;
}
const char kSep = '/';
#endif

// Every stem of "eng+por" has its file.
bool models_present(const std::string& dir, const std::string& model, std::string* missing)
{
    size_t start = 0;
    for (;;)
    {
        const size_t plus = model.find('+', start);
        const std::string one = model.substr(start, plus == std::string::npos ? std::string::npos : plus - start);
        if (one.empty() || !is_file(dir + kSep + one + ".traineddata"))
        {
            if (missing)
                *missing = one;
            return false;
        }
        if (plus == std::string::npos)
            return true;
        start = plus + 1;
    }
}

// The picture as 8-bit gray, scaled by `scale` (bilinear), turned around when
// mostly dark and asked to.
std::vector<uint8_t> prepare(const Image& im, int scale, bool auto_invert, int& out_w, int& out_h)
{
    const int w = im.width, h = im.height;
    std::vector<uint8_t> gray((size_t)w * h);
    uint64_t sum = 0;
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* row = im.pixels + (size_t)y * im.stride;
        uint8_t*       g   = &gray[(size_t)y * w];
        for (int x = 0; x < w; ++x)
        {
            int v;
            if (im.format == Format::Gray)
                v = row[x];
            else
            {
                const uint8_t* p = row + x * 4;
                const int r = im.format == Format::Bgra ? p[2] : p[0];
                const int gg = p[1];
                const int b = im.format == Format::Bgra ? p[0] : p[2];
                v = (r * 77 + gg * 150 + b * 29) >> 8;
            }
            g[x] = (uint8_t)v;
            sum += (uint64_t)v;
        }
    }
    if (auto_invert && w > 0 && h > 0 && sum / ((uint64_t)w * h) < 110)
        for (uint8_t& v : gray)
            v = (uint8_t)(255 - v);

    if (scale <= 1)
    {
        out_w = w;
        out_h = h;
        return gray;
    }
    out_w = w * scale;
    out_h = h * scale;
    std::vector<uint8_t> big((size_t)out_w * out_h);
    for (int y = 0; y < out_h; ++y)
    {
        // Pixel centres: (y + 0.5) / scale - 0.5 in the source, in 1/256ths.
        const int sy  = ((2 * y + 1) * 128) / scale - 128;
        const int y0  = std::max(0, std::min(h - 1, sy >> 8));
        const int y1  = std::min(h - 1, y0 + 1);
        const int fy  = sy < 0 ? 0 : (sy & 255);
        const uint8_t* r0 = &gray[(size_t)y0 * w];
        const uint8_t* r1 = &gray[(size_t)y1 * w];
        uint8_t*       o  = &big[(size_t)y * out_w];
        for (int x = 0; x < out_w; ++x)
        {
            const int sx = ((2 * x + 1) * 128) / scale - 128;
            const int x0 = std::max(0, std::min(w - 1, sx >> 8));
            const int x1 = std::min(w - 1, x0 + 1);
            const int fx = sx < 0 ? 0 : (sx & 255);
            const int top = r0[x0] * (256 - fx) + r0[x1] * fx;
            const int bot = r1[x0] * (256 - fx) + r1[x1] * fx;
            o[x] = (uint8_t)((top * (256 - fy) + bot * fy + (1 << 15)) >> 16);
        }
    }
    return big;
}

int auto_scale(int w, int h)
{
    const int m = std::max(w, h);
    if (m <= 400)
        return 3;
    if (m <= 1600)
        return 2;
    return 1;
}

} // namespace

bool available()
{
    return true;
}

std::string data_dir()
{
    {
        std::lock_guard<std::mutex> lk(g_dir_m);
        if (!g_dir.empty())
            return g_dir;
    }
#if defined(__ANDROID__)
    // The models ride in the APK's assets (tessdata/<lang>.traineddata, D92 stage 4): Tesseract reads
    // files, so they are copied out once into the app's files folder.
    {
        const std::string to = dil::platform::files_dir() + "/tessdata";
        ::mkdir(to.c_str(), 0700);
        for (const char* lang : { "eng", "por", "osd" })
        {
            const std::string file = to + "/" + lang + ".traineddata";
            if (is_file(file))
                continue;
            std::vector<uint8_t> bytes;
            if (!dil::read_asset((std::string("tessdata/") + lang + ".traineddata").c_str(), bytes))
                continue;
            if (FILE* f = std::fopen((file + ".tmp").c_str(), "wb"))
            {
                const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
                std::fclose(f);
                if (ok)
                    std::rename((file + ".tmp").c_str(), file.c_str());
            }
        }
        return to;
    }
#endif
#if defined(__APPLE__) && TARGET_OS_IPHONE
    // In the app's bundle (D92 stage 4).
    const std::string beside = exe_dir() + kSep + "tessdata";
#elif defined(__APPLE__)
    // In the app's Resources (D92 stage 4).
    const std::string beside = exe_dir() + kSep + ".." + kSep + "Resources" + kSep + "tessdata";
#else
    const std::string beside = exe_dir() + kSep + "tessdata";
#endif
    if (is_dir(beside))
        return beside;
#ifdef DIL_OCR_FETCHED_TESSDATA
    if (is_dir(DIL_OCR_FETCHED_TESSDATA))
        return DIL_OCR_FETCHED_TESSDATA;
#endif
    return beside;
}

void set_data_dir(const std::string& dir)
{
    std::lock_guard<std::mutex> lk(g_dir_m);
    g_dir = dir;
}

std::vector<std::string> models()
{
    std::vector<std::string> m = list_models(data_dir());
    // osd is orientation detection, not a language.
    m.erase(std::remove(m.begin(), m.end(), std::string("osd")), m.end());
    std::sort(m.begin(), m.end());
    return m;
}

struct Engine::Impl
{
    tesseract::TessBaseAPI api;
    Options                options;
    bool                   open = false;
    // One underscore's width over its line's row height, learned by read()
    // (count_underscores); 0 = none seen since open() or reset_underscores().
    float                  underscore_unit = 0;
};

Engine::Engine() : impl_(new Impl) {}

Engine::~Engine()
{
    close();
}

bool Engine::is_open() const
{
    return impl_->open;
}

const Options& Engine::options() const
{
    return impl_->options;
}

void Engine::close()
{
    if (impl_->open)
        impl_->api.End();
    impl_->open = false;
}

bool Engine::open(const Options& options, std::string* error)
{
    close();
    setMsgSeverity(6);
    const std::string dir = data_dir();
    std::string missing;
    if (!models_present(dir, options.model, &missing))
    {
        if (error)
            *error = "no model \"" + missing + "\" in " + dir;
        return false;
    }

    // The word lists are read when the model is: they are init-only variables.
    std::vector<std::string> names, values;
    if (!options.dictionaries)
    {
        for (const char* v : { "load_system_dawg", "load_freq_dawg", "load_punc_dawg", "load_number_dawg",
                               "load_unambig_dawg", "load_bigram_dawg" })
        {
            names.emplace_back(v);
            values.emplace_back("0");
        }
    }
    if (impl_->api.Init(dir.c_str(), options.model.c_str(), tesseract::OEM_LSTM_ONLY, nullptr, 0, &names, &values,
                        false) != 0)
    {
        if (error)
            *error = "Tesseract would not start with \"" + options.model + "\" from " + dir;
        impl_->api.End();
        return false;
    }
    impl_->api.SetVariable("tessedit_char_whitelist", options.whitelist.c_str());
    impl_->api.SetVariable("tessedit_char_blacklist", options.blacklist.c_str());
    // Tesseract's chatter ("Empty page!!") goes nowhere instead of to stderr.
#if defined(_WIN32)
    impl_->api.SetVariable("debug_file", "NUL");
#else
    impl_->api.SetVariable("debug_file", "/dev/null");
#endif
    impl_->api.SetPageSegMode((tesseract::PageSegMode)(int)options.layout);
    impl_->options         = options;
    impl_->open            = true;
    impl_->underscore_unit = 0;
    return true;
}



namespace {

// A symbol Tesseract read; a run of '_' becomes one, counted.
struct Tok
{
    int         l = 0, t = 0, r = 0, b = 0;
    std::string text;
    float       conf = 0;
    int         word = -1;   // Tesseract's word
};

struct RawLine
{
    int              l = 0, t = 0, r = 0, b = 0;
    float            row_h = 0;
    int              base  = -1;   // the baseline's y, -1 when Tesseract gave none
    std::vector<Tok> toks;
};

// Otsu's threshold over the gray picture: below it is ink.
int otsu(const std::vector<uint8_t>& g)
{
    uint64_t hist[256] = {};
    for (uint8_t v : g)
        ++hist[v];
    const double total = (double)g.size();
    double sum = 0;
    for (int i = 0; i < 256; ++i)
        sum += (double)i * (double)hist[i];
    double sum_b = 0, w_b = 0, best = -1;
    int    thr = 128;
    for (int i = 0; i < 256; ++i)
    {
        w_b += (double)hist[i];
        if (w_b == 0)
            continue;
        const double w_f = total - w_b;
        if (w_f == 0)
            break;
        sum_b += (double)i * (double)hist[i];
        const double m_b = sum_b / w_b, m_f = (sum - sum_b) / w_f;
        const double between = w_b * w_f * (m_b - m_f) * (m_b - m_f);
        if (between > best)
        {
            best = between;
            thr  = i + 1;
        }
    }
    return thr;
}

// The symbols of the recognised page, line by line.
std::vector<RawLine> symbols(tesseract::ResultIterator* it)
{
    std::vector<RawLine> out;
    if (!it || it->Empty(tesseract::RIL_SYMBOL))
        return out;
    int word = -1;
    do
    {
        if (it->IsAtBeginningOf(tesseract::RIL_TEXTLINE))
        {
            RawLine line;
            it->BoundingBox(tesseract::RIL_TEXTLINE, &line.l, &line.t, &line.r, &line.b);
            float desc = 0, asc = 0;
            it->RowAttributes(&line.row_h, &desc, &asc);
            int bx1, by1, bx2, by2;
            if (it->Baseline(tesseract::RIL_TEXTLINE, &bx1, &by1, &bx2, &by2))
                line.base = (by1 + by2) / 2;
            out.push_back(std::move(line));
        }
        if (it->IsAtBeginningOf(tesseract::RIL_WORD))
            ++word;
        std::unique_ptr<char[]> txt(it->GetUTF8Text(tesseract::RIL_SYMBOL));
        if (!txt || !txt[0] || out.empty())
            continue;
        Tok tok;
        tok.text = txt.get();
        tok.conf = it->Confidence(tesseract::RIL_SYMBOL);
        tok.word = word;
        it->BoundingBox(tesseract::RIL_SYMBOL, &tok.l, &tok.t, &tok.r, &tok.b);
        out.back().toks.push_back(std::move(tok));
    } while (it->Next(tesseract::RIL_SYMBOL));
    return out;
}

// A run of '_' Tesseract read: toks [first, last] of a line, and the ink of
// its stroke.
struct Run
{
    RawLine* line;
    size_t   first, last;
    int      x0, x1;      // the stroke's ink, x1 exclusive
    float    share = 0;   // its width over the line's row height
};

// The stroke under a run's boxes: in the rows from a little above the
// baseline down past the boxes, the longest stretch of ink that overlaps
// them (LSTM boxes are loose, so the ink, not the box, is the width). The
// boxes' own span when no ink is found there.
void measure(Run& run, const std::vector<uint8_t>& gray, int pw, int ph, int thr, float row_h)
{
    const RawLine& line = *run.line;
    int l = line.toks[run.first].l, r = line.toks[run.first].r, t = line.toks[run.first].t,
        b = line.toks[run.first].b;
    for (size_t i = run.first + 1; i <= run.last; ++i)
    {
        const Tok& k = line.toks[i];
        l = std::min(l, k.l), r = std::max(r, k.r), t = std::min(t, k.t), b = std::max(b, k.b);
    }
    run.x0 = l;
    run.x1 = std::max(l + 1, r);
    const int y0 = std::max(0, line.base >= 0 ? line.base - (int)(0.15f * row_h) : t - 2);
    // Down past the boxes, and well under the baseline: a line's box can end
    // on the baseline with the stroke hanging below it.
    const int y1 = std::min(ph - 1, std::max({ b + 2, line.b + 2, line.base + (int)(0.4f * row_h) }));
    const int xl = std::max(0, l), xr = std::min(pw, r);
    int best = 0;
    for (int y = y0; y <= y1; ++y)
    {
        const uint8_t* row = &gray[(size_t)y * pw];
        for (int x = 0; x < pw;)
        {
            if (row[x] >= thr)
            {
                ++x;
                continue;
            }
            int e = x;
            while (e < pw && row[e] < thr)
                ++e;
            if (x < xr && e > xl && e - x > best)
            {
                best   = e - x;
                run.x0 = x;
                run.x1 = e;
            }
            x = e;
        }
    }
}

// The underscores Tesseract did not read as '_': it folds a stroke into the
// letter beside it (an 'l' whose box hangs below the baseline, a 'y' twice
// its width) or drops it ("isabela bueno" for "isabela___bueno"), and then
// count_runs() has no run to count. Found in the picture: a thin bar under
// the baseline, at least kMinWidth of a row height wide, with nothing between it
// and the baseline across most of it (a 'g' or 'y' only crosses there), that
// no '_' symbol covers. Each becomes a '_' symbol where it lies, in the word
// of the symbol before it -- joined to the word after it too, when it fills
// the gap between them (a name is one word).
void find_missed(std::vector<RawLine>& lines, const std::vector<uint8_t>& gray, int pw, int ph, int thr)
{
    // Under a single '_' in every font measured: 0.43 and up on a line of
    // short letters, 0.33 where ascenders and a descender make the row taller
    // (Segoe UI's "Lily_ZETA"); a 'y' or 'g' tail is under 0.15.
    constexpr float kMinWidth = 0.25f;
    constexpr float kMaxThick = 0.15f;
    for (RawLine& line : lines)
    {
        if (line.base < 0 || line.toks.empty())
            continue;
        const float row_h = line.row_h > 0 ? line.row_h : (float)std::max(1, line.b - line.t);
        const int   y0    = line.base + std::max(1, (int)(0.03f * row_h));
        const int   y1    = std::min(ph - 1, line.base + (int)(0.4f * row_h));
        const int   minw  = std::max(3, (int)(kMinWidth * row_h));
        int lx = pw, rx = 0;
        for (const Tok& k : line.toks)
            lx = std::min(lx, k.l), rx = std::max(rx, k.r);
        lx = std::max(0, std::min(lx, line.l) - (int)row_h);
        rx = std::min(pw, std::max(rx, line.r) + (int)row_h);
        struct Bar
        {
            int x0, x1, top, bottom;
        };
        std::vector<Bar> bars;
        for (int y = y0; y <= y1; ++y)
        {
            const uint8_t* row = &gray[(size_t)y * pw];
            for (int x = lx; x < rx;)
            {
                if (row[x] >= thr)
                {
                    ++x;
                    continue;
                }
                int e = x;
                while (e < rx && row[e] < thr)
                    ++e;
                if (e - x >= minw)
                {
                    // The same bar as one a row up when they overlap mostly.
                    bool joined = false;
                    for (Bar& b : bars)
                        if (b.bottom == y - 1 && std::min(e, b.x1) - std::max(x, b.x0) > (e - x) / 2)
                        {
                            b.x0 = std::min(b.x0, x), b.x1 = std::max(b.x1, e), b.bottom = y;
                            joined = true;
                            break;
                        }
                    if (!joined)
                        bars.push_back({ x, e, y, y });
                }
                x = e;
            }
        }
        for (const Bar& b : bars)
        {
            const int w = b.x1 - b.x0;
            if (std::getenv("DIL_OCR_DEBUG"))
                std::fprintf(stderr, "bar x %d..%d y %d..%d (base %d)\n", b.x0, b.x1, b.top, b.bottom, line.base);
            if (b.bottom - b.top + 1 > std::max(2, (int)(kMaxThick * row_h)))
                continue;   // a block, not a stroke
            // Between the baseline and the bar: open across most of it.
            int crossed = 0;
            for (int x = b.x0; x < b.x1; ++x)
                for (int y = line.base + 1; y < b.top; ++y)
                    if (gray[(size_t)y * pw + x] < thr)
                    {
                        ++crossed;
                        break;
                    }
            if (crossed * 10 > w * 3)
                continue;
            // A '_' Tesseract did read covers it: count_runs() measures that one.
            bool covered = false;
            for (const Tok& k : line.toks)
                if (k.text == "_" && std::min(b.x1, k.r) - std::max(b.x0, k.l) > w * 3 / 10)
                    covered = true;
            if (covered)
                continue;
            // Where it goes: before the first symbol whose middle is past its own.
            const int mid = (b.x0 + b.x1) / 2;
            size_t    at  = 0;
            while (at < line.toks.size() && (line.toks[at].l + line.toks[at].r) / 2 <= mid)
                ++at;
            Tok tok;
            tok.text = "_";
            tok.conf = 50;
            tok.l = b.x0, tok.r = b.x1, tok.t = line.base, tok.b = b.bottom + 1;
            const Tok* prev = at > 0 ? &line.toks[at - 1] : nullptr;
            const Tok* next = at < line.toks.size() ? &line.toks[at] : nullptr;
            tok.word = prev ? prev->word : next ? next->word : 0;
            if (prev && next && prev->word != next->word)
            {
                const int gap_l = prev->r, gap_r = next->l;
                if (b.x0 <= gap_l + (int)(0.3f * row_h) && b.x1 >= gap_r - (int)(0.3f * row_h))
                {
                    const int from = next->word, to = prev->word;
                    for (Tok& k : line.toks)
                        if (k.word == from)
                            k.word = to;
                }
            }
            // The letter that swallowed it keeps only its own part.
            if (prev && prev->r > b.x0 && prev->l < b.x0)
                line.toks[at - 1].r = b.x0;
            line.toks.insert(line.toks.begin() + (std::ptrdiff_t)at, std::move(tok));
        }
    }
}

// Each run of '_' on the page made one symbol of as many '_' as its stroke
// is wide in single underscores. `unit` is the single one's width as a share
// of row height, learned across reads: the narrowest run seen, this page's
// included, is a single '_'. 0 = none seen yet (a run counts as one).
void count_runs(std::vector<RawLine>& lines, const std::vector<uint8_t>& gray, int pw, int ph, float& unit)
{
    // Narrower than this share of a row is not an underscore's stroke
    // (fonts draw '_' 0.43 to 0.86 row heights wide): not learned from.
    constexpr float kMinShare = 0.2f;
    const int       thr = otsu(gray);
    const bool      dbg = std::getenv("DIL_OCR_DEBUG") != nullptr;
    find_missed(lines, gray, pw, ph, thr);
    std::vector<Run> runs;
    for (RawLine& line : lines)
    {
        const float row_h = line.row_h > 0 ? line.row_h : (float)std::max(1, line.b - line.t);
        for (size_t i = 0; i < line.toks.size(); ++i)
        {
            if (line.toks[i].text != "_")
                continue;
            size_t j = i;
            while (j + 1 < line.toks.size() && line.toks[j + 1].text == "_")
                ++j;
            Run run{ &line, i, j, 0, 0 };
            measure(run, gray, pw, ph, thr, row_h);
            run.share = (float)(run.x1 - run.x0) / row_h;
            if (run.share >= kMinShare && (unit <= 0 || run.share < unit))
                unit = run.share;
            runs.push_back(run);
            i = j;
        }
    }
    // Right to left, so the indices of the runs before stay good.
    for (auto it = runs.rbegin(); it != runs.rend(); ++it)
    {
        Run&     run  = *it;
        RawLine& line = *run.line;
        const int n   = unit > 0 ? std::max(1, (int)std::lround(run.share / unit)) : 1;
        if (dbg)
            std::fprintf(stderr, "run x %d..%d share %.3f unit %.3f -> %d (read as %d)\n", run.x0, run.x1,
                         run.share, unit, n, (int)(run.last - run.first + 1));
        Tok   tok  = line.toks[run.first];
        float conf = 0;
        for (size_t i = run.first; i <= run.last; ++i)
        {
            const Tok& k = line.toks[i];
            tok.t = std::min(tok.t, k.t), tok.b = std::max(tok.b, k.b);
            conf += k.conf;
        }
        tok.l    = std::min(line.toks[run.first].l, run.x0);
        tok.r    = std::max(line.toks[run.last].r, run.x1);
        tok.conf = conf / (float)(run.last - run.first + 1);
        tok.text.assign((size_t)n, '_');
        line.toks.erase(line.toks.begin() + (std::ptrdiff_t)run.first,
                        line.toks.begin() + (std::ptrdiff_t)run.last + 1);
        line.toks.insert(line.toks.begin() + (std::ptrdiff_t)run.first, std::move(tok));
    }
}

Box unscale(int l, int t, int r, int b, float inv)
{
    return { (int)(l * inv), (int)(t * inv), (int)((r - l) * inv + 0.5f), (int)((b - t) * inv + 0.5f) };
}

// Symbols into words: Tesseract's words.
Line to_line(const RawLine& raw, float inv)
{
    Line line;
    line.box    = unscale(raw.l, raw.t, raw.r, raw.b, inv);
    line.height = raw.row_h * inv;
    int   l = 0, t = 0, r = 0, b = 0;
    float conf = 0;
    int   counted = 0;
    auto  flush = [&](Word& w) {
        if (w.text.empty())
            return;
        w.box        = unscale(l, t, r, b, inv);
        w.confidence = counted ? conf / (float)counted : 100.f;
        line.words.push_back(std::move(w));
        w = Word{};
    };
    Word cur;
    for (size_t i = 0; i < raw.toks.size(); ++i)
    {
        const Tok& k = raw.toks[i];
        if (i == 0 || k.word != raw.toks[i - 1].word)
        {
            flush(cur);
            l = k.l, t = k.t, r = k.r, b = k.b;
            conf = 0, counted = 0;
        }
        cur.text += k.text;
        l = std::min(l, k.l), t = std::min(t, k.t), r = std::max(r, k.r), b = std::max(b, k.b);
        conf += k.conf;
        ++counted;
    }
    flush(cur);
    float sum = 0;
    for (const Word& w : line.words)
    {
        if (!line.text.empty())
            line.text += ' ';
        line.text += w.text;
        sum += w.confidence;
    }
    line.confidence = line.words.empty() ? 0 : sum / (float)line.words.size();
    if (!line.words.empty())
    {
        // The box takes in a run's stroke that hangs past the letters.
        int bl = raw.l, br = raw.r;
        for (const Tok& k : raw.toks)
            bl = std::min(bl, k.l), br = std::max(br, k.r);
        line.box = unscale(bl, raw.t, br, raw.b, inv);
    }
    return line;
}

} // namespace

std::vector<Line> Engine::read(const Image& image, std::string* error)
{
    std::vector<Line> lines;
    if (!impl_->open)
    {
        if (error)
            *error = "the OCR engine is not open";
        return lines;
    }
    if (!image.pixels || image.width <= 0 || image.height <= 0)
    {
        if (error)
            *error = "an empty picture";
        return lines;
    }
    {
        const long long need = (long long)image.width * (image.format == Format::Gray ? 1 : 4);
        if (image.stride < need)
        {
            if (error)
                *error = "the picture's stride is smaller than its rows";
            return lines;
        }
    }
    if (image.width < 3 || image.height < 3)
        return lines;   // Tesseract refuses pictures this small; there is no text in them

    const Options& o = impl_->options;
    const int scale = o.upscale > 0 ? std::min(4, o.upscale) : auto_scale(image.width, image.height);
    int pw = 0, ph = 0;
    std::vector<uint8_t> gray = prepare(image, scale, o.auto_invert, pw, ph);

    tesseract::TessBaseAPI& api = impl_->api;
    api.SetImage(gray.data(), pw, ph, 1, pw);
    api.SetSourceResolution(96 * scale);
    if (api.Recognize(nullptr) != 0)
    {
        if (error)
            *error = "Tesseract could not read the picture";
        api.Clear();
        return lines;
    }
    std::vector<RawLine> raw;
    {
        std::unique_ptr<tesseract::ResultIterator> it(api.GetIterator());
        raw = symbols(it.get());
    }
    api.Clear();
    if (std::getenv("DIL_OCR_DEBUG"))
        for (const RawLine& line : raw)
        {
            std::fprintf(stderr, "line l %d t %d r %d b %d base %d row_h %.1f\n", line.l, line.t, line.r, line.b,
                         line.base, line.row_h);
            for (const Tok& k : line.toks)
                std::fprintf(stderr, "  sym '%s' x %d..%d y %d..%d\n", k.text.c_str(), k.l, k.r, k.t, k.b);
        }
    if (o.count_underscores)
        count_runs(raw, gray, pw, ph, impl_->underscore_unit);

    const float inv = 1.0f / (float)scale;
    for (const RawLine& r : raw)
    {
        Line l = to_line(r, inv);
        if (l.words.empty())
            continue;
        // A line with no row attributes (rare): its box's height stands in.
        if (l.height <= 0)
            l.height = (float)l.box.h;
        lines.push_back(std::move(l));
    }
    return lines;
}

void Engine::reset_underscores()
{
    impl_->underscore_unit = 0;
}

} // namespace ocr
} // namespace dil
