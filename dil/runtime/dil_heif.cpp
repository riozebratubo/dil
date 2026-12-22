// DIL - the HEIF container. See dil_heif.h.
//
// ISO/IEC 14496-12 boxes and the ISO/IEC 23008-12 items and properties built
// on them: ftyp, meta (hdlr, pitm, iinf/infe, iloc, iref, iprp/ipco/ipma,
// idat), and moov's tracks (tkhd, tref, mdia/mdhd/hdlr, stbl's stsd, stts,
// stsc, stsz, stco/co64). Anything else is skipped.

#include "dil/runtime/dil_heif.h"

#include <stdint.h>
#include <string.h>

#include <algorithm>

namespace dil {
namespace heif {

namespace {

constexpr size_t kMaxItems = 4096;
constexpr size_t kMaxSamples = 1u << 20;
// iloc's extents, all items together. With offset and length sizes of 0 an
// extent takes no bytes of the file, so the count alone has to be bounded: a
// 16 KB file used to ask for 2 GB of them.
constexpr size_t kMaxExtents = 1u << 16;

struct Reader
{
    const uint8_t* p   = nullptr;
    const uint8_t* end = nullptr;
    bool           bad = false;

    Reader() {}
    Reader(const uint8_t* d, size_t n) : p(d), end(d + n) {}

    size_t left() const { return (size_t)(end - p); }
    bool   has(size_t n) const { return left() >= n; }

    uint64_t uN(int bytes)
    {
        if (!has((size_t)bytes))
        {
            bad = true;
            p = end;
            return 0;
        }
        uint64_t v = 0;
        for (int i = 0; i < bytes; ++i)
            v = (v << 8) | *p++;
        return v;
    }
    uint8_t  u8()  { return (uint8_t)uN(1); }
    uint16_t u16() { return (uint16_t)uN(2); }
    uint32_t u32() { return (uint32_t)uN(4); }
    uint64_t u64() { return uN(8); }

    void skip(size_t n)
    {
        if (!has(n))
        {
            bad = true;
            p = end;
            return;
        }
        p += n;
    }

    std::string cstring()
    {
        std::string s;
        while (p < end && *p)
            s += (char)*p++;
        if (p < end)
            ++p;
        return s;
    }
};

struct Box
{
    char           type[5] = {};
    const uint8_t* body = nullptr;
    size_t         len = 0;
};

bool next_box(Reader& r, Box& b)
{
    if (!r.has(8))
        return false;
    const uint8_t* start = r.p;
    uint64_t size = r.u32();
    memcpy(b.type, r.p, 4);
    b.type[4] = 0;
    r.p += 4;
    size_t header = 8;
    if (size == 1)
    {
        size = r.u64();
        header = 16;
    }
    else if (size == 0)
    {
        size = (uint64_t)(r.end - start);
    }
    if (r.bad || size < header || size - header > (uint64_t)(r.end - start) - header)
    {
        r.bad = true;
        return false;
    }
    b.body = start + header;
    b.len  = (size_t)(size - header);
    r.p    = b.body + b.len;
    return true;
}

bool is(const Box& b, const char* t) { return memcmp(b.type, t, 4) == 0; }

// A FullBox's version and flags, read off the front of its body.
void full(Reader& r, int& version, uint32_t& flags)
{
    const uint32_t v = r.u32();
    version = (int)(v >> 24);
    flags = v & 0xFFFFFFu;
}

void parse_prop(const Box& b, Props& p)
{
    Reader r(b.body, b.len);
    int v = 0;
    uint32_t fl = 0;
    if (is(b, "ispe"))
    {
        full(r, v, fl);
        p.width = r.u32();
        p.height = r.u32();
        p.has_size = !r.bad;
    }
    else if (is(b, "av1C") || is(b, "hvcC"))
    {
        p.config = b.body;
        p.config_len = b.len;
    }
    else if (is(b, "pixi"))
    {
        full(r, v, fl);
        if (r.u8() > 0)
            p.depth = r.u8();
    }
    else if (is(b, "colr"))
    {
        if (b.len >= 4 && memcmp(b.body, "nclx", 4) == 0)
        {
            r.skip(4);
            p.primaries = r.u16();
            p.transfer = r.u16();
            p.matrix = r.u16();
            p.full_range = (r.u8() & 0x80) != 0;
            p.has_nclx = !r.bad;
        }
    }
    else if (is(b, "irot"))
    {
        p.rotation = r.u8() & 3;
    }
    else if (is(b, "imir"))
    {
        p.mirror = r.u8() & 1;
    }
    else if (is(b, "clap"))
    {
        for (int i = 0; i < 8; ++i)
        {
            const uint32_t x = r.u32();
            // Widths and heights are unsigned; the offsets' numerators are signed.
            p.clap[i] = (i == 4 || i == 6) ? (int64_t)(int32_t)x : (int64_t)x;
        }
        p.has_clap = !r.bad && p.clap[1] && p.clap[3] && p.clap[5] && p.clap[7];
    }
    else if (is(b, "auxC"))
    {
        full(r, v, fl);
        p.aux_type = r.cstring();
    }
}

void parse_iloc(const Box& b, std::vector<Item>& items)
{
    Reader r(b.body, b.len);
    int version = 0;
    uint32_t flags = 0;
    full(r, version, flags);
    const uint8_t a = r.u8(), c = r.u8();
    const int offset_size = a >> 4, length_size = a & 15, base_size = c >> 4;
    const int index_size = (version == 1 || version == 2) ? (c & 15) : 0;
    const uint32_t count = version < 2 ? r.u16() : r.u32();
    size_t total = 0;
    for (const Item& x : items)
        total += x.extents.size();
    for (uint32_t i = 0; i < count && !r.bad; ++i)
    {
        const uint32_t id = version < 2 ? r.u16() : r.u32();
        int construction = 0;
        if (version == 1 || version == 2)
            construction = r.u16() & 15;
        r.u16();   // data_reference_index
        const uint64_t base = r.uN(base_size);
        const uint16_t extents = r.u16();
        total += extents;
        if (total > kMaxExtents)
        {
            r.bad = true;   // what is read so far stays; an item with no extents reads as missing
            break;
        }
        Item* it = nullptr;
        for (Item& x : items)
            if (x.id == id)
                it = &x;
        if (!it && items.size() < kMaxItems)
        {
            items.push_back(Item());
            it = &items.back();
            it->id = id;
        }
        for (uint16_t e = 0; e < extents && !r.bad; ++e)
        {
            if (index_size)
                r.uN(index_size);
            Extent x;
            x.offset = r.uN(offset_size);
            x.length = r.uN(length_size);
            if (it)
                it->extents.push_back(x);
        }
        if (it)
        {
            it->construction = construction;
            it->base_offset  = base;
        }
    }
}

Item* find_or_add(std::vector<Item>& items, uint32_t id)
{
    for (Item& x : items)
        if (x.id == id)
            return &x;
    if (items.size() >= kMaxItems)
        return nullptr;
    items.push_back(Item());
    items.back().id = id;
    return &items.back();
}

void parse_meta(const Box& meta, File& f)
{
    Reader r(meta.body, meta.len);
    int v = 0;
    uint32_t fl = 0;
    full(r, v, fl);

    std::vector<Box> props;           // ipco's, in order; ipma indexes them from 1
    struct Assoc
    {
        uint32_t item;
        std::vector<int> props;
    };
    std::vector<Assoc> assoc;

    Box b;
    while (next_box(r, b))
    {
        Reader br(b.body, b.len);
        if (is(b, "pitm"))
        {
            int ver = 0;
            uint32_t fls = 0;
            full(br, ver, fls);
            f.primary = ver == 0 ? br.u16() : br.u32();
        }
        else if (is(b, "iinf"))
        {
            int ver = 0;
            uint32_t fls = 0;
            full(br, ver, fls);
            if (ver == 0)
                br.u16();
            else
                br.u32();
            Box e;
            while (next_box(br, e))
            {
                if (!is(e, "infe"))
                    continue;
                Reader er(e.body, e.len);
                int ev = 0;
                uint32_t efl = 0;
                full(er, ev, efl);
                if (ev < 2)
                    continue;
                const uint32_t id = ev == 2 ? er.u16() : er.u32();
                er.u16();   // protection index
                Item* it = find_or_add(f.items, id);
                if (it && er.has(4))
                {
                    memcpy(it->type, er.p, 4);
                    it->hidden = (efl & 1) != 0;
                }
            }
        }
        else if (is(b, "iloc"))
        {
            parse_iloc(b, f.items);
        }
        else if (is(b, "iref"))
        {
            int ver = 0;
            uint32_t fls = 0;
            full(br, ver, fls);
            Box rb;
            while (next_box(br, rb))
            {
                Reader rr(rb.body, rb.len);
                const uint32_t from = ver == 0 ? rr.u16() : rr.u32();
                const uint16_t n = rr.u16();
                std::vector<uint32_t> to;
                for (uint16_t i = 0; i < n && !rr.bad; ++i)
                    to.push_back(ver == 0 ? rr.u16() : rr.u32());
                if (rr.bad)
                    continue;
                Item* it = find_or_add(f.items, from);
                if (!it)
                    continue;
                if (is(rb, "dimg"))
                    it->tiles = to;
                else if (is(rb, "auxl") && !to.empty())
                    it->aux_of = to[0];
                else if (is(rb, "prem") && !to.empty())
                    it->prem_by = to[0];
            }
        }
        else if (is(b, "iprp"))
        {
            Box pb;
            while (next_box(br, pb))
            {
                Reader pr(pb.body, pb.len);
                if (is(pb, "ipco"))
                {
                    Box prop;
                    while (next_box(pr, prop))
                        props.push_back(prop);
                }
                else if (is(pb, "ipma"))
                {
                    int ver = 0;
                    uint32_t fls = 0;
                    full(pr, ver, fls);
                    const uint32_t n = pr.u32();
                    for (uint32_t i = 0; i < n && !pr.bad && assoc.size() < kMaxItems; ++i)
                    {
                        Assoc a;
                        a.item = ver < 1 ? pr.u16() : pr.u32();
                        const uint8_t count = pr.u8();
                        for (uint8_t k = 0; k < count && !pr.bad; ++k)
                            a.props.push_back((fls & 1) ? (pr.u16() & 0x7FFF) : (pr.u8() & 0x7F));
                        assoc.push_back(a);
                    }
                }
            }
        }
        else if (is(b, "idat"))
        {
            f.idat = b.body;
            f.idat_len = b.len;
        }
    }

    for (const Assoc& a : assoc)
    {
        Item* it = nullptr;
        for (Item& x : f.items)
            if (x.id == a.item)
                it = &x;
        if (!it)
            continue;
        for (int k : a.props)
            if (k >= 1 && (size_t)k <= props.size())
                parse_prop(props[(size_t)k - 1], it->props);
    }
}

// A visual sample entry's own fields, then its boxes (av1C, colr, auxi, ...).
void parse_sample_entry(const Box& e, Track& t)
{
    memcpy(t.coding, e.type, 4);
    Reader r(e.body, e.len);
    r.skip(24);   // reserved, the data reference, pre-defined
    const uint32_t w = r.u16(), h = r.u16();
    r.skip(50);   // the rest of the fixed part of a VisualSampleEntry
    if (r.bad)
        return;
    if (w && h)
    {
        t.props.width    = w;
        t.props.height   = h;
        t.props.has_size = true;
    }
    Box b;
    while (next_box(r, b))
    {
        if (is(b, "auxi"))
        {
            Reader ar(b.body, b.len);
            int v = 0;
            uint32_t fl = 0;
            full(ar, v, fl);
            t.props.aux_type = ar.cstring();
        }
        else
        {
            parse_prop(b, t.props);
        }
    }
}

void parse_stbl(const Box& stbl, Track& t)
{
    Reader r(stbl.body, stbl.len);
    std::vector<uint32_t> sizes;
    std::vector<uint64_t> chunks;
    struct Run
    {
        uint32_t first_chunk, per_chunk;
    };
    std::vector<Run> runs;
    std::vector<uint32_t> durations;

    Box b;
    while (next_box(r, b))
    {
        Reader br(b.body, b.len);
        int v = 0;
        uint32_t fl = 0;
        if (is(b, "stsd"))
        {
            full(br, v, fl);
            br.u32();
            Box e;
            if (next_box(br, e))
                parse_sample_entry(e, t);
        }
        else if (is(b, "stts"))
        {
            full(br, v, fl);
            const uint32_t n = br.u32();
            for (uint32_t i = 0; i < n && !br.bad; ++i)
            {
                const uint32_t count = br.u32(), delta = br.u32();
                for (uint32_t k = 0; k < count && durations.size() < kMaxSamples; ++k)
                    durations.push_back(delta);
            }
        }
        else if (is(b, "stsc"))
        {
            full(br, v, fl);
            const uint32_t n = br.u32();
            for (uint32_t i = 0; i < n && !br.bad && runs.size() < kMaxSamples; ++i)
            {
                Run run;
                run.first_chunk = br.u32();
                run.per_chunk   = br.u32();
                br.u32();
                runs.push_back(run);
            }
        }
        else if (is(b, "stsz"))
        {
            full(br, v, fl);
            const uint32_t fixed = br.u32(), n = br.u32();
            for (uint32_t i = 0; i < n && !br.bad && sizes.size() < kMaxSamples; ++i)
                sizes.push_back(fixed ? fixed : br.u32());
        }
        else if (is(b, "stco") || is(b, "co64"))
        {
            full(br, v, fl);
            const uint32_t n = br.u32();
            const bool wide = is(b, "co64");
            for (uint32_t i = 0; i < n && !br.bad && chunks.size() < kMaxSamples; ++i)
                chunks.push_back(wide ? br.u64() : br.u32());
        }
    }

    // Samples lie in chunks, so many to a chunk as stsc says from each
    // chunk it names on: the last run, in the box's order, that starts at or
    // before the chunk. The runs sorted by where they start, walked alongside
    // the chunks; scanning them all for every chunk was chunks x runs.
    std::vector<uint32_t> by_start(runs.size());
    for (size_t i = 0; i < runs.size(); ++i)
        by_start[i] = (uint32_t)i;
    std::stable_sort(by_start.begin(), by_start.end(),
                     [&](uint32_t a, uint32_t b) { return runs[a].first_chunk < runs[b].first_chunk; });
    size_t next_run = 0;
    long   last_run = -1;   // the latest in the box's order among those started
    size_t s = 0;
    for (size_t ci = 0; ci < chunks.size() && s < sizes.size(); ++ci)
    {
        while (next_run < by_start.size() && runs[by_start[next_run]].first_chunk <= ci + 1)
        {
            if ((long)by_start[next_run] > last_run)
                last_run = (long)by_start[next_run];
            ++next_run;
        }
        const uint32_t per = last_run >= 0 ? runs[(size_t)last_run].per_chunk : 0;
        uint64_t off = chunks[ci];
        for (uint32_t k = 0; k < per && s < sizes.size(); ++k, ++s)
        {
            Sample smp;
            smp.offset   = off;
            smp.size     = sizes[s];
            smp.duration = s < durations.size() ? durations[s] : 0;
            t.samples.push_back(smp);
            off += sizes[s];
        }
    }
}

void parse_trak(const Box& trak, File& f)
{
    Track t;
    Reader r(trak.body, trak.len);
    Box b;
    while (next_box(r, b))
    {
        Reader br(b.body, b.len);
        if (is(b, "tkhd"))
        {
            int v = 0;
            uint32_t fl = 0;
            full(br, v, fl);
            br.skip(v == 1 ? 16 : 8);
            t.id = br.u32();
        }
        else if (is(b, "tref"))
        {
            Box rb;
            while (next_box(br, rb))
                if (is(rb, "auxl") && rb.len >= 4)
                {
                    Reader rr(rb.body, rb.len);
                    t.aux_of = rr.u32();
                }
        }
        else if (is(b, "mdia"))
        {
            Box mb;
            while (next_box(br, mb))
            {
                Reader mr(mb.body, mb.len);
                int v = 0;
                uint32_t fl = 0;
                if (is(mb, "mdhd"))
                {
                    full(mr, v, fl);
                    mr.skip(v == 1 ? 16 : 8);
                    t.timescale = mr.u32();
                    if (t.timescale == 0)
                        t.timescale = 1;
                }
                else if (is(mb, "hdlr"))
                {
                    full(mr, v, fl);
                    mr.u32();
                    if (mr.has(4))
                        memcpy(t.handler, mr.p, 4);
                }
                else if (is(mb, "minf"))
                {
                    Box nb;
                    while (next_box(mr, nb))
                        if (is(nb, "stbl"))
                            parse_stbl(nb, t);
                }
            }
        }
    }
    if (!t.samples.empty())
        f.tracks.push_back(std::move(t));
}

} // namespace

const Item* File::item(uint32_t id) const
{
    for (const Item& x : items)
        if (x.id == id)
            return &x;
    return nullptr;
}

bool is_alpha_type(const std::string& t)
{
    return t == "urn:mpeg:mpegB:cicp:systems:auxiliary:alpha" || t == "urn:mpeg:hevc:2015:auxid:1";
}

const Item* File::alpha_of(uint32_t id) const
{
    for (const Item& x : items)
        if (x.aux_of == id && is_alpha_type(x.props.aux_type))
            return &x;
    return nullptr;
}

const Track* File::picture_track() const
{
    for (const Track& t : tracks)
        if (t.aux_of == 0 && (memcmp(t.handler, "pict", 4) == 0 || memcmp(t.handler, "vide", 4) == 0))
            return &t;
    return nullptr;
}

const Track* File::alpha_track_of(uint32_t id) const
{
    for (const Track& t : tracks)
        if (t.aux_of == id && (is_alpha_type(t.props.aux_type) || memcmp(t.handler, "auxv", 4) == 0))
            return &t;
    return nullptr;
}

bool parse(const uint8_t* data, size_t size, File& f, std::string& error)
{
    f = File();
    Reader r(data, size);
    Box b;
    bool ftyp = false, meta = false;
    while (next_box(r, b))
    {
        if (is(b, "ftyp"))
        {
            ftyp = true;
            for (size_t at = 0; at + 4 <= b.len; at += 4)
            {
                if (at == 4)
                    continue;   // the minor version
                const uint8_t* br = b.body + at;
                if (!memcmp(br, "avif", 4) || !memcmp(br, "avis", 4))
                    f.avif = true;
                if (!memcmp(br, "heic", 4) || !memcmp(br, "heix", 4) || !memcmp(br, "heim", 4) ||
                    !memcmp(br, "heis", 4) || !memcmp(br, "hevc", 4) || !memcmp(br, "hevx", 4))
                    f.heic = true;
                if (!memcmp(br, "avis", 4) || !memcmp(br, "msf1", 4) || !memcmp(br, "hevc", 4))
                    f.sequence = true;
            }
        }
        else if (is(b, "meta"))
        {
            meta = true;
            parse_meta(b, f);
        }
        else if (is(b, "moov"))
        {
            Reader mr(b.body, b.len);
            Box t;
            while (next_box(mr, t))
                if (is(t, "trak"))
                    parse_trak(t, f);
        }
    }
    if (!ftyp)
    {
        error = "not a HEIF file";
        return false;
    }
    if (!meta && f.tracks.empty())
    {
        error = "a HEIF file with no pictures in it";
        return false;
    }
    if (meta && !f.item(f.primary) && f.tracks.empty())
    {
        error = "a HEIF file whose primary picture is missing";
        return false;
    }
    return true;
}

bool item_bytes(const File& f, const Item& it, const uint8_t* data, size_t size,
                std::vector<uint8_t>& out, std::string& error)
{
    out.clear();
    const uint8_t* src = data;
    size_t src_len = size;
    if (it.construction == 1)
    {
        src = f.idat;
        src_len = f.idat_len;
    }
    else if (it.construction != 0)
    {
        error = "a HEIF item made from other items";
        return false;
    }
    for (const Extent& e : it.extents)
    {
        // Two numbers of the file's: a sum that wraps would land on the wrong bytes.
        if (e.offset > UINT64_MAX - it.base_offset)
        {
            error = "a HEIF item whose data is not in the file";
            return false;
        }
        const uint64_t off = it.base_offset + e.offset;
        uint64_t len = e.length;
        if (len == 0 && it.extents.size() == 1)
            len = off <= src_len ? src_len - off : 0;   // to the end
        if (!src || off > src_len || len > src_len - off || out.size() + len > (64u << 20))
        {
            error = "a HEIF item whose data is not in the file";
            return false;
        }
        out.insert(out.end(), src + off, src + off + len);
    }
    return true;
}

bool parse_grid(const std::vector<uint8_t>& bytes, Grid& g)
{
    Reader r(bytes.data(), bytes.size());
    if (r.u8() != 0)
        return false;
    const bool wide = (r.u8() & 1) != 0;
    g.rows   = r.u8() + 1;
    g.cols   = r.u8() + 1;
    g.width  = wide ? r.u32() : r.u16();
    g.height = wide ? r.u32() : r.u16();
    return !r.bad && g.width > 0 && g.height > 0;
}

namespace {

// The clean aperture as a rectangle of a `w` x `h` picture, if it is one: whole
// pixels, inside the picture.
bool clap_rect(const Props& p, uint32_t w, uint32_t h, uint32_t& x, uint32_t& y, uint32_t& cw,
               uint32_t& ch)
{
    if (!p.has_clap)
        return false;
    const int64_t* c = p.clap;
    if (c[0] % c[1] || c[2] % c[3])
        return false;
    const int64_t cw64 = c[0] / c[1], ch64 = c[2] / c[3];
    if (cw64 <= 0 || ch64 <= 0 || cw64 > (int64_t)w || ch64 > (int64_t)h)
        return false;
    // The offset is of the aperture's centre from the picture's: x = off + (w - cw) / 2.
    // Both factors are below 2^32, so the products fit unsigned; one that would
    // not fit signed is no aperture of a picture.
    const uint64_t xp = (uint64_t)(w - (uint32_t)cw64) * (uint64_t)c[5];
    const uint64_t yp = (uint64_t)(h - (uint32_t)ch64) * (uint64_t)c[7];
    if (xp > (uint64_t)INT64_MAX / 2 || yp > (uint64_t)INT64_MAX / 2)
        return false;
    const int64_t xn = 2 * c[4] + (int64_t)xp;
    const int64_t yn = 2 * c[6] + (int64_t)yp;
    const int64_t xd = 2 * c[5], yd = 2 * c[7];
    if (xn % xd || yn % yd)
        return false;
    const int64_t x64 = xn / xd, y64 = yn / yd;
    if (x64 < 0 || y64 < 0 || x64 + cw64 > (int64_t)w || y64 + ch64 > (int64_t)h)
        return false;
    x = (uint32_t)x64;
    y = (uint32_t)y64;
    cw = (uint32_t)cw64;
    ch = (uint32_t)ch64;
    return true;
}

} // namespace

void shown_size(const Props& p, uint32_t w, uint32_t h, uint32_t& sw, uint32_t& sh)
{
    uint32_t x = 0, y = 0;
    if (!clap_rect(p, w, h, x, y, sw, sh))
    {
        sw = w;
        sh = h;
    }
    if (p.rotation & 1)
    {
        const uint32_t t = sw;
        sw = sh;
        sh = t;
    }
}

void apply_transforms(const Props& p, std::vector<uint8_t>& rgba, int& w, int& h)
{
    uint32_t x = 0, y = 0, cw = 0, ch = 0;
    if (clap_rect(p, (uint32_t)w, (uint32_t)h, x, y, cw, ch) && (cw != (uint32_t)w || ch != (uint32_t)h))
    {
        std::vector<uint8_t> out((size_t)cw * ch * 4);
        for (uint32_t r = 0; r < ch; ++r)
            memcpy(&out[(size_t)r * cw * 4], &rgba[(((size_t)(y + r)) * (size_t)w + x) * 4], (size_t)cw * 4);
        rgba.swap(out);
        w = (int)cw;
        h = (int)ch;
    }
    if (p.rotation)
    {
        // Anticlockwise, a quarter turn at a time.
        const int nw = (p.rotation & 1) ? h : w, nh = (p.rotation & 1) ? w : h;
        std::vector<uint8_t> out((size_t)nw * nh * 4);
        for (int sy = 0; sy < h; ++sy)
            for (int sx = 0; sx < w; ++sx)
            {
                int dx, dy;
                switch (p.rotation)
                {
                case 1:  dx = sy;         dy = w - 1 - sx; break;
                case 2:  dx = w - 1 - sx; dy = h - 1 - sy; break;
                default: dx = h - 1 - sy; dy = sx;         break;
                }
                memcpy(&out[((size_t)dy * nw + dx) * 4], &rgba[((size_t)sy * w + sx) * 4], 4);
            }
        rgba.swap(out);
        w = nw;
        h = nh;
    }
    // ISO/IEC 23008-12:2022 6.5.12: axis 0 exchanges the top and bottom parts,
    // axis 1 the left and right (Exif orientations 4 and 2).
    if (p.mirror == 1)
    {
        for (int r = 0; r < h; ++r)
            for (int a = 0, b = w - 1; a < b; ++a, --b)
            {
                uint8_t t[4];
                uint8_t* pa = &rgba[((size_t)r * w + a) * 4];
                uint8_t* pb = &rgba[((size_t)r * w + b) * 4];
                memcpy(t, pa, 4);
                memcpy(pa, pb, 4);
                memcpy(pb, t, 4);
            }
    }
    else if (p.mirror == 0)
    {
        std::vector<uint8_t> row((size_t)w * 4);
        for (int a = 0, b = h - 1; a < b; ++a, --b)
        {
            uint8_t* pa = &rgba[(size_t)a * w * 4];
            uint8_t* pb = &rgba[(size_t)b * w * 4];
            memcpy(row.data(), pa, row.size());
            memcpy(pa, pb, row.size());
            memcpy(pb, row.data(), row.size());
        }
    }
}

namespace {

// The bits of an HEVC NAL unit, emulation prevention bytes taken out.
struct Rbsp
{
    std::vector<uint8_t> d;
    size_t               p = 0;
    bool                 bad = false;

    Rbsp(const uint8_t* nal, size_t n)
    {
        int zeros = 0;
        for (size_t i = 0; i < n; ++i)
        {
            if (zeros >= 2 && nal[i] == 3)
            {
                zeros = 0;
                continue;
            }
            d.push_back(nal[i]);
            zeros = nal[i] == 0 ? zeros + 1 : 0;
        }
    }

    uint32_t u(int n)
    {
        uint32_t v = 0;
        for (int i = 0; i < n; ++i)
        {
            if ((p >> 3) >= d.size())
            {
                bad = true;
                return 0;
            }
            v = (v << 1) | ((d[p >> 3] >> (7 - (p & 7))) & 1u);
            ++p;
        }
        return v;
    }

    uint32_t ue()
    {
        int z = 0;
        while (!bad && u(1) == 0)
            if (++z > 31)
            {
                bad = true;
                return 0;
            }
        return ((1u << z) - 1u) + u(z);
    }
};

} // namespace

bool hevc_colour(const Props& p, int& primaries, int& transfer, int& matrix, bool& full_range)
{
    if (!p.config || p.config_len < 23)
        return false;
    // hvcC: 22 bytes of fixed fields, then arrays of parameter set NAL units.
    Reader r(p.config, p.config_len);
    r.skip(22);
    const uint8_t arrays = r.u8();
    for (uint8_t a = 0; a < arrays && !r.bad; ++a)
    {
        const uint8_t type = r.u8() & 0x3F;
        const uint16_t count = r.u16();
        for (uint16_t k = 0; k < count && !r.bad; ++k)
        {
            const uint16_t len = r.u16();
            if (!r.has(len))
                return false;
            const uint8_t* nal = r.p;
            r.skip(len);
            if (type != 33 || len < 3)
                continue;   // not a sequence parameter set

            Rbsp b(nal + 2, len - 2u);
            b.u(4);
            const uint32_t max_sub = b.u(3);
            b.u(1);
            b.u(32); b.u(32); b.u(32);   // the general profile, tier and level
            if (max_sub)
            {
                bool prof[8] = {}, lev[8] = {};
                for (uint32_t i = 0; i < max_sub; ++i)
                {
                    prof[i] = b.u(1) != 0;
                    lev[i]  = b.u(1) != 0;
                }
                for (uint32_t i = max_sub; i < 8; ++i)
                    b.u(2);
                for (uint32_t i = 0; i < max_sub; ++i)
                {
                    if (prof[i])
                    {
                        b.u(32); b.u(32); b.u(24);
                    }
                    if (lev[i])
                        b.u(8);
                }
            }
            b.ue();
            if (b.ue() == 3)
                b.u(1);
            b.ue();
            b.ue();
            if (b.u(1))
            {
                b.ue(); b.ue(); b.ue(); b.ue();
            }
            b.ue(); b.ue(); b.ue();
            const bool sub_info = b.u(1) != 0;
            for (uint32_t i = sub_info ? 0 : max_sub; i <= max_sub; ++i)
            {
                b.ue(); b.ue(); b.ue();
            }
            for (int i = 0; i < 6; ++i)
                b.ue();
            if (b.u(1) && b.u(1))
                return false;   // scaling lists: not followed
            b.u(1);
            b.u(1);
            if (b.u(1))
            {
                b.u(4); b.u(4); b.ue(); b.ue(); b.u(1);
            }
            if (b.ue() != 0)
                return false;   // short-term reference picture sets: not in a still
            if (b.u(1))
                return false;   // long-term references: likewise
            b.u(1);
            b.u(1);
            if (!b.u(1))
                return false;   // no VUI
            if (b.u(1) && b.u(8) == 255)
                b.u(32);
            if (b.u(1))
                b.u(1);
            if (!b.u(1))
                return false;   // no video signal type
            b.u(3);
            full_range = b.u(1) != 0;
            if (!b.u(1))
                return false;   // no colour description
            primaries = (int)b.u(8);
            transfer  = (int)b.u(8);
            matrix    = (int)b.u(8);
            return !b.bad;
        }
    }
    return false;
}

bool info(const uint8_t* data, size_t size, int& width, int& height, int& frames, std::string& error)
{
    File f;
    if (!parse(data, size, f, error))
        return false;
    uint32_t w = 0, h = 0;
    const Item* it = f.item(f.primary);
    if (it)
    {
        if (memcmp(it->type, "grid", 4) == 0)
        {
            std::vector<uint8_t> bytes;
            Grid g;
            if (!item_bytes(f, *it, data, size, bytes, error) || !parse_grid(bytes, g))
            {
                if (error.empty())
                    error = "a HEIF grid that does not read";
                return false;
            }
            shown_size(it->props, g.width, g.height, w, h);
        }
        else if (it->props.has_size)
        {
            shown_size(it->props, it->props.width, it->props.height, w, h);
        }
    }
    frames = 1;
    if (const Track* t = f.picture_track())
    {
        if (f.sequence || !it)
            frames = (int)t->samples.size();
        if (!w && t->props.has_size)
            shown_size(t->props, t->props.width, t->props.height, w, h);
    }
    if (!w || !h)
    {
        error = "a HEIF file that does not say its picture's size";
        return false;
    }
    width = (int)w;
    height = (int)h;
    return true;
}

} // namespace heif
} // namespace dil
