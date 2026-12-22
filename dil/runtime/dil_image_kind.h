// DIL - what kind of picture some bytes are, from the way they start.
//
// Every format DIL knows of, whether or not this build can decode it: a WebP
// in an app without IMAGE_WEBP is still recognised, so it can be refused by
// name ("needs IMAGE_WEBP in dil_app()") rather than as "not a picture". dilc
// asks the same question of a packed asset.
//
// Header only and table free, so asking costs nothing to link.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace dil {

enum class ImageKind : uint8_t { Unknown, Png, Jpeg, Gif, Webp, Avif, Heic };

inline const char* image_kind_name(ImageKind k)
{
    switch (k)
    {
    case ImageKind::Png:  return "PNG";
    case ImageKind::Jpeg: return "JPEG";
    case ImageKind::Gif:  return "GIF";
    case ImageKind::Webp: return "WebP";
    case ImageKind::Avif: return "AVIF";
    case ImageKind::Heic: return "HEIC";
    default:              return "unknown";
    }
}

// AVIF and HEIC are both HEIF: an ISO base media file whose `ftyp` box names
// brands. One that names an AV1 brand is AVIF; one that names an HEVC brand,
// or only the generic HEIF ones, is HEIC.
inline ImageKind heif_kind(const uint8_t* d, size_t n)
{
    if (n < 16 || memcmp(d + 4, "ftyp", 4) != 0)
        return ImageKind::Unknown;
    size_t box = ((size_t)d[0] << 24) | ((size_t)d[1] << 16) | ((size_t)d[2] << 8) | d[3];
    if (box < 16 || box > n)
        box = n;
    bool heif = false;
    for (size_t at = 8; at + 4 <= box; at += 4)
    {
        if (at == 12)
            continue;   // the minor version, not a brand
        const uint8_t* b = d + at;
        if (memcmp(b, "avif", 4) == 0 || memcmp(b, "avis", 4) == 0)
            return ImageKind::Avif;
        if (memcmp(b, "heic", 4) == 0 || memcmp(b, "heix", 4) == 0 || memcmp(b, "heim", 4) == 0 ||
            memcmp(b, "heis", 4) == 0 || memcmp(b, "hevc", 4) == 0 || memcmp(b, "hevx", 4) == 0 ||
            memcmp(b, "mif1", 4) == 0 || memcmp(b, "msf1", 4) == 0)
            heif = true;
    }
    return heif ? ImageKind::Heic : ImageKind::Unknown;
}

inline ImageKind image_kind(const uint8_t* d, size_t n)
{
    if (!d)
        return ImageKind::Unknown;
    if (n >= 8 && memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0)
        return ImageKind::Png;
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF)
        return ImageKind::Jpeg;
    if (n >= 6 && memcmp(d, "GIF8", 4) == 0 && (d[4] == '7' || d[4] == '9') && d[5] == 'a')
        return ImageKind::Gif;
    if (n >= 12 && memcmp(d, "RIFF", 4) == 0 && memcmp(d + 8, "WEBP", 4) == 0)
        return ImageKind::Webp;
    return heif_kind(d, n);
}

} // namespace dil
