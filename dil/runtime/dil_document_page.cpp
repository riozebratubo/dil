// DIL - DocumentPage. See dil_document_page.h.
#include "dil/runtime/dil.h"

#include <math.h>

#include <algorithm>

namespace dil {

//-----------------------------------------------------------------------------
// Pictures named by an Image source
//-----------------------------------------------------------------------------
//
// dil::doc asks the painter below to draw "image://bookart/<book>/<member>" in
// a rectangle. It is drawn by an Image that belongs to no tree -- the same
// cache, decoder and budget as every other picture found while running --
// held by the DocumentPage whose paint drew it. What a paint did not draw is
// let go of at its end, so a page turn releases the last page's pictures (and
// the cache keeps them while they fit, for the turn back).

struct DocPictureSet
{
    struct Entry
    {
        std::string            key;
        std::unique_ptr<Image> image;
        bool                   used = false;
    };
    std::vector<Entry> entries;
};

namespace {

// The paint in progress: set around a DocumentPage's own drawing, which is
// the only time dil::doc calls the painter from a frame.
thread_local DocPictureSet* t_pictures = nullptr;
thread_local const Ctx*     t_ctx      = nullptr;

// Decoded to at least the width it is drawn at, rounded up to 64 pixels so
// a slightly different layout does not decode it again.
int decode_width(float w)
{
    const int px = (int)ceilf(w);
    return ((px + 63) / 64) * 64;
}

int paint_source(DrawList* dl, const std::string& source, Vec2 a, Vec2 b)
{
    const float w = b.x - a.x, h = b.y - a.y;
    if (w <= 0.0f || h <= 0.0f)
        return (int)ImageStatus::Error;
    if (!t_pictures || !t_ctx || source.empty())
    {
        dl->add_rect(a, b, 0xFFC0C0C0u);
        return (int)ImageStatus::Error;
    }

    const int dw = decode_width(w);
    const std::string key = source + "|" + std::to_string(dw);

    DocPictureSet::Entry* e = nullptr;
    for (DocPictureSet::Entry& x : t_pictures->entries)
        if (x.key == key)
        {
            e = &x;
            break;
        }
    if (!e)
    {
        t_pictures->entries.push_back(DocPictureSet::Entry());
        e = &t_pictures->entries.back();
        e->key = key;
        e->image.reset(new Image());
        e->image->asynchronous = true;
        e->image->source_w = (float)dw;
        e->image->set_source(source);
    }
    e->used = true;

    Ctx c = *t_ctx;
    c.dl = dl;
    Image& im = *e->image;
    im.frame = Rect{ a.x, a.y, w, h };
    im.tick(c);
    const int status = im.status();
    if (status == (int)ImageStatus::Ready)
        im.paint(c);
    return status;
}

// What the paint drew stays; the rest goes.
void end_paint(DocPictureSet& set)
{
    std::vector<DocPictureSet::Entry>& v = set.entries;
    v.erase(std::remove_if(v.begin(), v.end(), [](const DocPictureSet::Entry& e) { return !e.used; }), v.end());
    for (DocPictureSet::Entry& e : v)
        e.used = false;
}

struct PaintScope
{
    PaintScope(DocPictureSet* set, const Ctx& c)
    {
        t_pictures = set;
        t_ctx      = &c;
    }
    ~PaintScope()
    {
        if (t_pictures)
            end_paint(*t_pictures);
        t_pictures = nullptr;
        t_ctx      = nullptr;
    }
};

} // namespace

DocumentPage::DocumentPage()
    : pictures_(new DocPictureSet())
{
    doc::set_source_painter(&paint_source);
    watch_content(this);
    // Drawn from pages laid out and pictures decoded as they come: watched
    // (P1), by what it draws from (paint_sig()).
    watch_paint();
}

// Its own document is laid out from its properties and its frame, which
// move the stamps, and drawn with its pictures: kept while those hold. It was
// painted afresh every frame before, whatever animated elsewhere on the
// screen. An app's page source draws from state of its own, and is kept only
// when it says when that moves (PageSource::revision()).
uint64_t DocumentPage::paint_sig() const
{
    if (!source.empty())
    {
        doc::PageSource* const s = page_source();
        const uint64_t         r = s ? s->revision() : 0;
        return r ? paint_mix(paint_mix(0, (uint64_t)(uintptr_t)s), r) : paint_sig_volatile();
    }
    uint64_t h = paint_mix(0x0D0C, (uint64_t)pictures_->entries.size());
    for (const DocPictureSet::Entry& e : pictures_->entries)
        h = paint_mix(h, e.image ? e.image->paint_sig() : 0);
    return h;
}

DocumentPage::~DocumentPage()
{
    unwatch_content(this);
}

//-----------------------------------------------------------------------------
// DocumentPage
//-----------------------------------------------------------------------------

void DocumentPage::set_pictures(doc::Pictures p)
{
    pics_ = std::move(p);
    pics_set_ = true;
    doc_.set_pictures(pics_);
    relayout(this);
}

void DocumentPage::sync(float page_w, float page_h, float px_scale) const
{
    scale_ = px_scale > 0.0f ? px_scale : 1.0f;

    bool changed = false;
    if (synced_text_ != text)
    {
        synced_text_ = text;
        doc_.set_html(text.data(), text.data() + text.size());
        changed = true;
    }

    // font.pixelSize arrives in device pixels -- dilc scales it from dp as it
    // does every Text's -- but the document is laid out in dp and scaled when
    // drawn, so it goes back to dp here. (Taken as dp until A7, which drew a
    // phone's description at 2.75 times its size; the preview, at ~1.1, hid it.)
    const float px = font::size_px(pixel_size) / scale_;
    if (synced_family_ != font_family || synced_px_ != px || synced_margin_ != margin || synced_lh_ != line_height ||
        synced_justify_ != justify || synced_scale_images_ != scale_images || synced_page_w_ != page_w ||
        synced_page_h_ != page_h || synced_text_col_ != color.u32() || synced_link_col_ != link_color.u32())
    {
        doc::Options o = doc_.options();
        o.family       = font_family;
        o.font_px      = px;
        o.margin       = margin < 0.0f ? 24.0f : margin / scale_;   // dilc hands device px; back to dp
        o.line_height  = line_height;
        o.justify      = justify;
        o.page_w       = page_w;
        o.page_h       = page_h;
        o.text         = color.u32();
        o.link         = link_color.u32();
        o.scale_images = scale_images;
        doc_.set_options(o);

        synced_family_       = font_family;
        synced_px_           = px;
        synced_margin_       = margin;
        synced_lh_           = line_height;
        synced_justify_      = justify;
        synced_scale_images_ = scale_images;
        synced_page_w_       = page_w;
        synced_page_h_       = page_h;
        synced_text_col_     = color.u32();
        synced_link_col_     = link_color.u32();
        changed = true;
    }

    if (changed)
        doc_.layout();
}

int DocumentPage::page_count() const
{
    if (doc::PageSource* s = page_source())
        return std::max(0, s->page_count());
    return doc_.page_count();
}

float DocumentPage::document_height() const
{
    if (page_source())
        return frame.h;
    return doc_.document_height() * scale_;
}

std::string DocumentPage::link_at(float at_x, float at_y) const
{
    if (scale_ <= 0.0f)
        return std::string();
    if (doc::PageSource* s = page_source())
        return s->link_at(current_page, at_x / scale_, at_y / scale_);
    const float dx = at_x / scale_;
    const float dy = at_y / scale_ + (paged ? (float)current_page * doc_.page_height() : 0.0f);
    return doc_.link_at(dx, dy);
}

std::string DocumentPage::image_at(float at_x, float at_y) const
{
    if (scale_ <= 0.0f)
        return std::string();
    if (doc::PageSource* s = page_source())
        return s->image_at(current_page, at_x / scale_, at_y / scale_);
    const float dx = at_x / scale_;
    const float dy = at_y / scale_ + (paged ? (float)current_page * doc_.page_height() : 0.0f);
    return doc_.image_at(dx, dy);
}

int DocumentPage::anchor_at(const std::string& name) const
{
    if (page_source())
        return -1;
    const int pos = doc_.position_of_anchor(name);
    if (pos < 0)
        return -1;
    return doc_.page_of_position(pos);
}

const std::string& DocumentPage::title() const
{
    static const std::string kNone;
    if (page_source())
        return kNone;
    return doc_.title();
}

Size DocumentPage::measure_content(const Ctx& c, Constraints con)
{
    const float px_scale = c.scale > 0.0f ? c.scale : 1.0f;

    // A page needs some width to wrap text at; an unbounded one (implicit_size,
    // or a container that hands down no limit) falls back to dil::doc's own
    // default page width.
    const doc::Options defaults;
    const float avail_w_px = bounded(con.max_w) ? con.max_w : defaults.page_w * px_scale;

    // Another's pages are whatever size the frame is: nothing to measure.
    if (page_source())
        return { avail_w_px, bounded(con.max_h) ? con.max_h : defaults.page_h * px_scale };

    const float page_w = avail_w_px / px_scale;

    float page_h = -1.0f;   // flow, unless paged and bounded
    if (paged)
        page_h = (bounded(con.max_h) ? con.max_h : defaults.page_h * px_scale) / px_scale;

    sync(page_w, page_h, px_scale);

    const float h_px = paged ? (bounded(con.max_h) ? con.max_h : defaults.page_h * px_scale)
                             : doc_.document_height() * px_scale;
    return { avail_w_px, h_px };
}

void DocumentPage::paint(const Ctx& c)
{
    if (!visible)
        return;
    const float px_scale = c.scale > 0.0f ? c.scale : 1.0f;
    const Vec2 origin(frame.x, frame.y);

    PaintScope scope(pictures_.get(), c);

    if (doc::PageSource* s = page_source())
    {
        scale_ = px_scale;
        const float w = frame.w / px_scale;
        const float h = frame.h / px_scale;
        if (w != source_w_ || h != source_h_)
        {
            source_w_ = w;
            source_h_ = h;
            s->set_page_size(w, h);
        }
        const int pc = s->page_count();
        if (pc <= 0)
            return;
        const int pg = std::min(std::max(0, current_page), pc - 1);
        c.dl->push_clip(origin, Vec2(frame.x + frame.w, frame.y + frame.h));
        s->draw_page(c.dl, pg, origin, px_scale);
        c.dl->pop_clip();
        return;
    }

    const float page_w = frame.w / px_scale;
    const float page_h = paged ? frame.h / px_scale : -1.0f;
    sync(page_w, page_h, px_scale);

    c.dl->push_clip(origin, Vec2(frame.x + frame.w, frame.y + frame.h));
    if (paged)
    {
        const int pc = std::max(1, doc_.page_count());
        const int pg = std::min(std::max(0, current_page), pc - 1);
        doc_.draw_page(c.dl, pg, origin, px_scale);
    }
    else
        doc_.draw_page(c.dl, 0, origin, px_scale);
    c.dl->pop_clip();
}

} // namespace dil
