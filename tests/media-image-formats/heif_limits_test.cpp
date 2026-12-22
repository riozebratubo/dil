// The HEIF container parser (dil/runtime/dil_heif.cpp) on files made to make it
// work hard: what a small file can make it hold, and how long it takes. Also
// that a track's samples still land in the chunks stsc puts them in.
//
//   .\tests\media-image-formats\heif-limits-test.ps1
//
// Needs no decoder and no generator: the files are written here, box by box.

#include "dil/runtime/dil_heif.h"

#include <stdio.h>

#include <chrono>
#include <string>
#include <vector>

using namespace dil;

namespace {

int checks = 0, failures = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
        ++failures;
    printf("%s   : %s\n", ok ? "PASS" : "FAIL!", what.c_str());
}

void be(std::vector<uint8_t>& v, uint64_t x, int n)
{
    for (int i = n - 1; i >= 0; --i)
        v.push_back((uint8_t)(x >> (8 * i)));
}

std::vector<uint8_t> cat(std::vector<uint8_t> a, const std::vector<uint8_t>& b)
{
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

std::vector<uint8_t> box(const char* type, const std::vector<uint8_t>& body)
{
    std::vector<uint8_t> v;
    be(v, body.size() + 8, 4);
    v.insert(v.end(), type, type + 4);
    return cat(v, body);
}

std::vector<uint8_t> ftyp()
{
    return box("ftyp", { 'h', 'e', 'i', 'c', 0, 0, 0, 0, 'm', 'i', 'f', '1', 'h', 'e', 'i', 'c' });
}

// meta with pitm 1 and an iloc (version 1) whose offset, length and base
// sizes are 0: an extent takes no bytes of the file.
std::vector<uint8_t> meta_free_extents(int entries, int extents)
{
    std::vector<uint8_t> iloc;
    be(iloc, 1u << 24, 4);
    iloc.push_back(0);
    iloc.push_back(0);
    be(iloc, (uint64_t)entries, 2);
    for (int i = 0; i < entries; ++i)
    {
        be(iloc, 1, 2);   // the same item every time
        be(iloc, 0, 2);
        be(iloc, 0, 2);
        be(iloc, (uint64_t)extents, 2);
    }
    std::vector<uint8_t> pitm;
    be(pitm, 0, 4);
    be(pitm, 1, 2);
    std::vector<uint8_t> meta;
    be(meta, 0, 4);
    return box("meta", cat(cat(meta, box("pitm", pitm)), box("iloc", iloc)));
}

struct Run
{
    uint32_t first, per;
};

std::vector<uint8_t> moov(const std::vector<Run>& runs, const std::vector<uint32_t>& chunks,
                          const std::vector<uint32_t>& sizes)
{
    std::vector<uint8_t> stsc, stco, stsz;
    be(stsc, 0, 4);
    be(stsc, runs.size(), 4);
    for (const Run& r : runs)
    {
        be(stsc, r.first, 4);
        be(stsc, r.per, 4);
        be(stsc, 1, 4);
    }
    be(stco, 0, 4);
    be(stco, chunks.size(), 4);
    for (uint32_t c : chunks)
        be(stco, c, 4);
    be(stsz, 0, 4);
    be(stsz, 0, 4);
    be(stsz, sizes.size(), 4);
    for (uint32_t s : sizes)
        be(stsz, s, 4);
    std::vector<uint8_t> hdlr;
    be(hdlr, 0, 4);
    be(hdlr, 0, 4);
    hdlr.insert(hdlr.end(), { 'p', 'i', 'c', 't' });
    const std::vector<uint8_t> stbl = cat(cat(box("stsc", stsc), box("stco", stco)), box("stsz", stsz));
    return box("moov", box("trak", box("mdia", cat(box("hdlr", hdlr), box("minf", box("stbl", stbl))))));
}

double ms_since(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void free_extents_are_bounded()
{
    // 16 KB of iloc entries, each asking for 65,535 extents of no bytes:
    // 131 million extents, 2 GB, before the limit.
    const std::vector<uint8_t> file = cat(ftyp(), meta_free_extents(2000, 65535));
    heif::File  f;
    std::string err;
    const auto  t0 = std::chrono::steady_clock::now();
    heif::parse(file.data(), file.size(), f, err);
    const double took = ms_since(t0);
    size_t extents = 0;
    for (const heif::Item& it : f.items)
        extents += it.extents.size();
    check(file.size() < 20000, "the file is small (" + std::to_string(file.size()) + " bytes)");
    check(extents <= 65536, "extents held: " + std::to_string(extents) + ", at most 65,536");
    check(took < 200.0, "parsed in " + std::to_string((int)took) + " ms");
}

void chunk_runs_are_not_quadratic()
{
    // 60,000 chunks and 60,000 stsc runs, none of which starts by the last chunk.
    std::vector<Run>      runs(60000, Run{ 0xFFFFFFF0u, 1 });
    std::vector<uint32_t> chunks(60000, 0);
    const std::vector<uint8_t> file = cat(ftyp(), moov(runs, chunks, { 1 }));
    heif::File  f;
    std::string err;
    const auto  t0 = std::chrono::steady_clock::now();
    heif::parse(file.data(), file.size(), f, err);
    const double took = ms_since(t0);
    check(took < 100.0, "60,000 chunks x 60,000 runs parsed in " + std::to_string((int)took) + " ms");
}

void samples_land_in_their_chunks()
{
    // The runs are written out of order. A chunk takes the run written last
    // among those that start at or before it: chunk 1 the first (2 a chunk),
    // chunks 2 to 4 the third (2 a chunk), never the second.
    const std::vector<Run>      runs   = { { 1, 2 }, { 3, 1 }, { 2, 2 } };
    const std::vector<uint32_t> chunks = { 1000, 2000, 3000, 4000 };
    const std::vector<uint32_t> sizes  = { 10, 20, 30, 40, 50, 60, 70 };
    const std::vector<uint8_t>  file   = cat(ftyp(), moov(runs, chunks, sizes));
    heif::File  f;
    std::string err;
    const bool  ok = heif::parse(file.data(), file.size(), f, err);
    check(ok && f.tracks.size() == 1, "one track" + (ok ? std::string() : ": " + err));
    if (f.tracks.size() != 1)
        return;
    const uint64_t want[] = { 1000, 1010, 2000, 2030, 3000, 3050, 4000 };
    const std::vector<heif::Sample>& s = f.tracks[0].samples;
    bool same = s.size() == 7;
    for (size_t i = 0; same && i < 7; ++i)
        same = s[i].offset == want[i] && s[i].size == sizes[i];
    check(same, "samples at 1000 1010 2000 2030 3000 3050 4000 (" + std::to_string(s.size()) + " of them)");
}

void clean_aperture_does_not_overflow()
{
    // A clap whose offset fraction times the margin would overflow 64 bits:
    // refused, so the whole picture shows.
    heif::Props p;
    p.has_clap = true;
    const int64_t c[8] = { 2, 1, 2, 1, 0, 0xFFFFFFFFll, 0, 0xFFFFFFFFll };
    for (int i = 0; i < 8; ++i)
        p.clap[i] = c[i];
    uint32_t w = 0, h = 0;
    heif::shown_size(p, 0xFFFFFFF0u, 0xFFFFFFF0u, w, h);
    check(w == 0xFFFFFFF0u && h == 0xFFFFFFF0u, "an aperture past 64 bits is not applied");

    // And an ordinary one still is: 80 x 60 centred in 100 x 100.
    const int64_t d[8] = { 80, 1, 60, 1, 0, 1, 0, 1 };
    for (int i = 0; i < 8; ++i)
        p.clap[i] = d[i];
    heif::shown_size(p, 100, 100, w, h);
    check(w == 80 && h == 60, "80 x 60 centred in 100 x 100");
}

void extent_offsets_do_not_wrap()
{
    // base_offset + offset past 2^64 used to wrap to 4 and read those bytes
    // (review 2026-11-20b): refused now. An honest one still reads.
    const uint8_t data[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    heif::File f;
    heif::Item it;
    it.base_offset = 0x8000000000000000ull;
    heif::Extent e;
    e.offset = 0x8000000000000004ull;
    e.length = 4;
    it.extents.push_back(e);
    std::vector<uint8_t> out;
    std::string          err;
    check(!heif::item_bytes(f, it, data, sizeof data, out, err), "a wrapping extent offset is refused");
    it.base_offset = 2;
    it.extents[0].offset = 2;
    const bool ok = heif::item_bytes(f, it, data, sizeof data, out, err);
    check(ok && out.size() == 4 && out[0] == 4 && out[3] == 7, "base 2 + offset 2 reads bytes 4..7");
}

} // namespace

int main()
{
    extent_offsets_do_not_wrap();
    free_extents_are_bounded();
    chunk_runs_are_not_quadratic();
    samples_land_in_their_chunks();
    clean_aperture_does_not_overflow();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
