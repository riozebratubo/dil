// DIL - HEIC on iOS and macOS, through ImageIO. See dil_heic.h.
//
// The picture is asked for as a "thumbnail" as large as the picture itself:
// that is ImageIO's way of handing back an image with its orientation (HEIF's
// irot/imir) applied. It is drawn into an sRGB bitmap -- a Display P3 photo
// converted, as DIL draws everything as sRGB -- which CoreGraphics only keeps
// premultiplied, so the colour is divided back out after.

#include "dil/runtime/dil_heic.h"

#import <CoreFoundation/CoreFoundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>

namespace dil {

namespace {

template <class T>
struct Cf
{
    T p = nullptr;
    ~Cf()
    {
        if (p)
            CFRelease(p);
    }
};

int number(CFDictionaryRef d, CFStringRef key)
{
    int v = 0;
    if (CFNumberRef n = (CFNumberRef)CFDictionaryGetValue(d, key))
        CFNumberGetValue(n, kCFNumberIntType, &v);
    return v;
}

} // namespace

bool decode_heic(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& width,
                 int& height, std::string& error)
{
    rgba.clear();
    width = height = 0;
    if (!data || size == 0)
    {
        error = "an empty HEIC";
        return false;
    }

    Cf<CFDataRef> bytes;
    bytes.p = CFDataCreateWithBytesNoCopy(kCFAllocatorDefault, data, (CFIndex)size, kCFAllocatorNull);
    Cf<CGImageSourceRef> src;
    src.p = bytes.p ? CGImageSourceCreateWithData(bytes.p, nullptr) : nullptr;
    if (!src.p || CGImageSourceGetCount(src.p) < 1)
    {
        error = "ImageIO could not read the HEIC";
        return false;
    }

    Cf<CFDictionaryRef> props;
    props.p = CGImageSourceCopyPropertiesAtIndex(src.p, 0, nullptr);
    const int pw = props.p ? number(props.p, kCGImagePropertyPixelWidth) : 0;
    const int ph = props.p ? number(props.p, kCGImagePropertyPixelHeight) : 0;
    if (pw <= 0 || ph <= 0 || (long long)pw * ph > (64ll << 20))
    {
        error = "a HEIC of a size DIL will not decode";
        return false;
    }
    int largest = pw > ph ? pw : ph;

    Cf<CFNumberRef> max_size;
    max_size.p = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &largest);
    const void* keys[] = { kCGImageSourceCreateThumbnailFromImageAlways,
                           kCGImageSourceCreateThumbnailWithTransform,
                           kCGImageSourceThumbnailMaxPixelSize, kCGImageSourceShouldCacheImmediately };
    const void* values[] = { kCFBooleanTrue, kCFBooleanTrue, max_size.p, kCFBooleanTrue };
    Cf<CFDictionaryRef> opts;
    opts.p = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 4, &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks);
    Cf<CGImageRef> img;
    img.p = CGImageSourceCreateThumbnailAtIndex(src.p, 0, opts.p);
    if (!img.p)
    {
        error = "ImageIO could not decode the HEIC";
        return false;
    }

    const size_t w = CGImageGetWidth(img.p), h = CGImageGetHeight(img.p);
    rgba.assign(w * h * 4, 0);
    Cf<CGColorSpaceRef> cs;
    cs.p = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    Cf<CGContextRef> ctx;
    ctx.p = CGBitmapContextCreate(rgba.data(), w, h, 8, w * 4, cs.p,
                                  kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);
    if (!ctx.p)
    {
        rgba.clear();
        error = "no room to draw the HEIC into";
        return false;
    }
    CGContextSetBlendMode(ctx.p, kCGBlendModeCopy);
    CGContextDrawImage(ctx.p, CGRectMake(0, 0, (CGFloat)w, (CGFloat)h), img.p);

    for (size_t i = 0; i < rgba.size(); i += 4)
    {
        const int a = rgba[i + 3];
        if (a == 0 || a == 255)
            continue;
        for (int k = 0; k < 3; ++k)
        {
            const int v = (rgba[i + k] * 255 + a / 2) / a;
            rgba[i + k] = (uint8_t)(v > 255 ? 255 : v);
        }
    }
    width = (int)w;
    height = (int)h;
    return true;
}

} // namespace dil
