// DIL - HEIC on Windows, through WIC. See dil_heic.h.
//
// WIC finds the HEIF container codec (the HEIF Image Extensions) and, under
// it, the HEVC decoder (the HEVC Video Extensions); without either, the
// decoder or its pixels fail, and the message names what to install. WIC
// applies the rotation and mirroring itself (System.Photo.Orientation then
// reads 1, and is applied here only should it not).
//
// What WIC gets wrong, measured against libheif (tests/media-image-formats/
// heic-test.ps1, and the probes beside it):
//
//   * colour: it turns YUV into RGB with BT.709's matrix whatever the file
//     declares, in its colr box or its stream's VUI. A file in BT.601 -- what
//     libheif writes, and a camera's usual -- comes out with greens shifted.
//     Done here: the RGB taken back to YUV with BT.709 and brought forward
//     again with the matrix the file declares, which costs only rounding;
//   * alpha: an alpha plane is not read, so the picture comes out opaque;
//   * a clean aperture with half-pixel offsets (libheif's, for a picture of
//     odd size) is cropped a pixel off;
//   * 4:2:0 chroma is upsampled its own way, not libheif's.
//
// The last three are left as Windows draws them.
//
// COM is joined multithreaded on whichever thread decodes -- a decode worker,
// or the frame thread for an Image that is not asynchronous -- and left again
// when done; a thread already in COM some other way is used as it is.

#include "dil/runtime/dil_heic.h"
#include "dil/runtime/dil_heif.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <wincodec.h>

#include <string.h>

namespace dil {

namespace {

const char kNeeds[] = "a HEIC on Windows needs the HEIF Image Extensions and the HEVC Video "
                      "Extensions from the Microsoft Store";

template <class T>
struct Com
{
    T* p = nullptr;
    ~Com()
    {
        if (p)
            p->Release();
    }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
};

struct ComThread
{
    HRESULT hr;
    ComThread() : hr(::CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComThread()
    {
        if (SUCCEEDED(hr))
            ::CoUninitialize();
    }
};

// Exif orientation (1-8) applied to `rgba`, which is `w` x `h`.
void orient(int o, std::vector<uint8_t>& rgba, int& w, int& h)
{
    if (o < 2 || o > 8)
        return;
    const bool swap = o >= 5;
    const int nw = swap ? h : w, nh = swap ? w : h;
    std::vector<uint8_t> out((size_t)nw * nh * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            int dx = x, dy = y;
            switch (o)
            {
            case 2: dx = w - 1 - x; break;                       // mirrored left to right
            case 3: dx = w - 1 - x; dy = h - 1 - y; break;       // half a turn
            case 4: dy = h - 1 - y; break;                       // mirrored top to bottom
            case 5: dx = y; dy = x; break;                       // transposed
            case 6: dx = h - 1 - y; dy = x; break;               // a quarter turn clockwise
            case 7: dx = h - 1 - y; dy = w - 1 - x; break;       // transversed
            default: dx = y; dy = w - 1 - x; break;              // a quarter turn anticlockwise
            }
            memcpy(&out[((size_t)dy * nw + dx) * 4], &rgba[((size_t)y * w + x) * 4], 4);
        }
    rgba.swap(out);
    w = nw;
    h = nh;
}

// The matrix the file says its YUV is in: its colr nclx, or else its HEVC
// stream's VUI. -1 when it says nothing DIL can read -- or when the stream is
// deeper than 8 bits, which WIC turns into RGB some other way again, not one
// a matrix accounts for (tests/media-image-formats/heic-test.ps1 measures it).
int declared_matrix(const uint8_t* data, size_t size)
{
    heif::File f;
    std::string ignored;
    if (!heif::parse(data, size, f, ignored))
        return -1;
    const heif::Item* it = f.item(f.primary);
    if (!it)
        return -1;
    const heif::Item* coded = it;
    if (memcmp(it->type, "grid", 4) == 0 && !it->tiles.empty())
        coded = f.item(it->tiles[0]);
    if (!coded)
        return -1;
    // hvcC's byte 17: the luma's bit depth less 8.
    if (!coded->props.config || coded->props.config_len < 23 || (coded->props.config[17] & 7) != 0)
        return -1;
    if (it->props.has_nclx)
        return it->props.matrix;
    if (coded->props.has_nclx)
        return coded->props.matrix;
    int pr = 0, tr = 0, mx = 0;
    bool full = false;
    return heif::hevc_colour(coded->props, pr, tr, mx, full) ? mx : -1;
}

inline uint8_t to8(float v)
{
    const float s = v * 255.0f + 0.5f;
    return (uint8_t)(s <= 0.0f ? 0 : s >= 255.0f ? 255 : (int)s);
}

// WIC's BT.709 undone, and `matrix`'s done in its place.
void rematrix(std::vector<uint8_t>& rgba, int matrix)
{
    float kr, kb;
    switch (matrix)
    {
    case 4:  kr = 0.30f;   kb = 0.11f;   break;
    case 5:
    case 6:
    case 2:  kr = 0.299f;  kb = 0.114f;  break;   // unspecified is read as BT.601, as libheif reads it
    case 7:  kr = 0.212f;  kb = 0.087f;  break;
    case 9:
    case 10: kr = 0.2627f; kb = 0.0593f; break;
    default: return;                             // 1 is what WIC did; others are past correcting
    }
    const float kg = 1.0f - kr - kb;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4)
    {
        const float r = rgba[i] / 255.0f, g = rgba[i + 1] / 255.0f, b = rgba[i + 2] / 255.0f;
        const float y  = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        const float cb = (b - y) / 1.8556f;
        const float cr = (r - y) / 1.5748f;
        const float nr = y + 2.0f * (1.0f - kr) * cr;
        const float nb = y + 2.0f * (1.0f - kb) * cb;
        const float ng = (y - kr * nr - kb * nb) / kg;
        rgba[i]     = to8(nr);
        rgba[i + 1] = to8(ng);
        rgba[i + 2] = to8(nb);
    }
}

} // namespace

bool decode_heic(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& width,
                 int& height, std::string& error)
{
    rgba.clear();
    width = height = 0;
    if (!data || size == 0 || size > 0x7FFFFFFFu)
    {
        error = "an empty HEIC";
        return false;
    }

    ComThread com;
    Com<IWICImagingFactory> factory;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&factory))))
    {
        error = "Windows Imaging Component is not there";
        return false;
    }
    Com<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), (DWORD)size)))
    {
        error = "WIC would not read the HEIC from memory";
        return false;
    }
    Com<IWICBitmapDecoder> decoder;
    HRESULT hr = factory->CreateDecoderFromStream(stream.p, nullptr, WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr))
    {
        error = hr == WINCODEC_ERR_COMPONENTNOTFOUND ? kNeeds : "WIC could not read the HEIC";
        return false;
    }
    Com<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)))
    {
        error = "a HEIC with no picture WIC can find";
        return false;
    }

    int orientation = 1;
    {
        Com<IWICMetadataQueryReader> q;
        if (SUCCEEDED(frame->GetMetadataQueryReader(&q)))
        {
            PROPVARIANT v;
            ::PropVariantInit(&v);
            if (SUCCEEDED(q->GetMetadataByName(L"System.Photo.Orientation", &v)) && v.vt == VT_UI2)
                orientation = v.uiVal;
            ::PropVariantClear(&v);
        }
    }

    Com<IWICBitmapSource> rgba_src;
    if (FAILED(::WICConvertBitmapSource(GUID_WICPixelFormat32bppRGBA, frame.p, &rgba_src)))
    {
        error = kNeeds;
        return false;
    }
    UINT w = 0, h = 0;
    if (FAILED(rgba_src->GetSize(&w, &h)) || w == 0 || h == 0 || (uint64_t)w * h > (64u << 20))
    {
        error = "a HEIC of a size DIL will not decode";
        return false;
    }
    rgba.resize((size_t)w * h * 4);
    hr = rgba_src->CopyPixels(nullptr, w * 4, (UINT)rgba.size(), rgba.data());
    if (FAILED(hr))
    {
        rgba.clear();
        // The container read but the HEVC inside did not: the video codec is
        // what is missing.
        error = kNeeds;
        return false;
    }
    width = (int)w;
    height = (int)h;
    rematrix(rgba, declared_matrix(data, size));
    orient(orientation, rgba, width, height);
    return true;
}

} // namespace dil
