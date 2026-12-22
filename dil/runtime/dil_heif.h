// DIL - the HEIF container: what AVIF and HEIC files are made of.
//
// A HEIF file is an ISO base media file (boxes, as an MP4 is) holding items --
// coded pictures, grids that tile other items, auxiliary pictures such as an
// alpha plane -- and their properties (size, colour, rotation, mirroring,
// cropping), and, for an image sequence, tracks of samples. This reads that
// structure and nothing more: the pictures themselves are AV1 (AVIF, which
// dil_avif.cpp decodes with dav1d) or HEVC (HEIC, which only the platform
// decodes).
//
// What dilc reads of a packed .avif or .heic (its size) comes from here too.
// Compiled with -fno-exceptions: every failure is a false with a message.
#pragma once

#include <stdint.h>
#include <stddef.h>

#include <string>
#include <vector>

namespace dil {
namespace heif {

// A picture's properties, from an item's ipma associations or a track's
// sample entry.
struct Props
{
    uint32_t width = 0, height = 0;        // ispe
    bool     has_size = false;

    const uint8_t* config     = nullptr;   // av1C or hvcC, as the box holds it
    size_t         config_len = 0;

    int  depth = 0;                        // pixi's first channel, 0 if absent

    bool has_nclx   = false;               // colr nclx: CICP colour description
    int  primaries  = 2, transfer = 2, matrix = 2;
    bool full_range = false;

    int  rotation = 0;                     // irot: quarter turns, anticlockwise
    int  mirror   = -1;                    // imir: 0 top and bottom swap, 1 left and right; -1 none

    bool    has_clap = false;              // clap: the clean aperture, as fractions
    int64_t clap[8]  = {};                 //   width n/d, height n/d, x offset n/d, y offset n/d

    std::string aux_type;                  // auxC / auxi: what an auxiliary picture is
};

struct Extent
{
    uint64_t offset = 0, length = 0;
};

struct Item
{
    uint32_t id = 0;
    char     type[5] = {};                 // "av01", "hvc1", "grid", "Exif", ...
    bool     hidden = false;
    int      construction = 0;             // 0: in the file, 1: in idat
    uint64_t base_offset = 0;
    std::vector<Extent> extents;
    Props    props;

    std::vector<uint32_t> tiles;           // dimg: what a grid is made of, row by row
    uint32_t aux_of   = 0;                 // auxl: this pictures something about that item
    uint32_t prem_by  = 0;                 // prem: this item's colour is premultiplied by that one
};

struct Sample
{
    uint64_t offset   = 0;
    uint32_t size     = 0;
    uint32_t duration = 0;                 // in the track's timescale
};

struct Track
{
    uint32_t id = 0;
    char     handler[5] = {};              // "pict", "vide", "auxv"
    uint32_t timescale = 1;
    uint32_t aux_of    = 0;                // tref auxl: an auxiliary track of that one
    Props    props;                        // from the sample entry
    char     coding[5] = {};               // "av01", "hvc1"
    std::vector<Sample> samples;
};

struct File
{
    bool        avif = false, heic = false;   // from ftyp's brands
    bool        sequence = false;             // "avis" / "msf1": an image sequence
    uint32_t    primary = 0;
    std::vector<Item>  items;
    const uint8_t*     idat = nullptr;
    size_t             idat_len = 0;
    std::vector<Track> tracks;

    const Item* item(uint32_t id) const;
    // The auxiliary item holding `id`'s alpha, if there is one.
    const Item* alpha_of(uint32_t id) const;
    // The track a sequence is shown from (a picture track that is not
    // auxiliary), and its alpha track; null if there are none.
    const Track* picture_track() const;
    const Track* alpha_track_of(uint32_t id) const;
};

bool parse(const uint8_t* data, size_t size, File& f, std::string& error);

// An item's bytes, its extents joined.
bool item_bytes(const File& f, const Item& it, const uint8_t* data, size_t size,
                std::vector<uint8_t>& out, std::string& error);

// A grid item's own bytes: how many tiles across and down, and the size of
// the picture they are cut to.
struct Grid
{
    int      rows = 0, cols = 0;
    uint32_t width = 0, height = 0;
};
bool parse_grid(const std::vector<uint8_t>& bytes, Grid& g);

// Whether an auxiliary type says alpha.
bool is_alpha_type(const std::string& aux_type);

// The size a picture is shown at once its clean aperture, rotation and
// mirroring have been applied to a `w` x `h` picture.
void shown_size(const Props& p, uint32_t w, uint32_t h, uint32_t& sw, uint32_t& sh);

// Crops, rotates and mirrors `rgba` (`w` x `h`) as `p` says, in that order:
// the order the format gives them.
void apply_transforms(const Props& p, std::vector<uint8_t>& rgba, int& w, int& h);

// The colour description an HEVC configuration (hvcC) carries in its sequence
// parameter set's VUI: what describes a HEIC's colour when it has no colr
// nclx box. False when the stream does not say (or says it in a way this does
// not follow).
bool hevc_colour(const Props& p, int& primaries, int& transfer, int& matrix, bool& full_range);

// The primary picture's shown size, and how many frames a sequence has (1 for
// a still): what dilc reads of a packed .avif or .heic.
bool info(const uint8_t* data, size_t size, int& width, int& height, int& frames,
          std::string& error);

} // namespace heif
} // namespace dil
