// DIL - documents: HTML with CSS, laid out and paginated.
//
// The module an app's reader is built on, and DocumentPage's engine. The
// markup is read as the HTML standard reads it (dil_html.h), styled as CSS does
// it (dil_style.h; inline <style> and style="" only -- <link> and @import are
// ignored), flowed into blocks and tables (dil_flow.h) and placed in lines and
// pages (dil_layout.h, which says where DIL differs on purpose).
//
// Units are layout units: 1 pt = 1 px = 1 unit, so the default text is 12 units
// and a phone-sized page about 390 x 700. A page is drawn scaled to the pixels
// it is shown in, which is the caller's `scale`.
//
// Built for a font system in em mode (dil::font::set_em_sizes(true)), where a
// size is the em, as CSS has it.
//
// Not built (recorded so it is not mistaken for a bug): right-to-left and
// bidirectional text, complex-script shaping, kerning, floats, `position`,
// background images.
#pragma once

#include <stdint.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "dil/render/dil_draw.h"
#include "dil/render/dil_font.h"

namespace dil {
namespace doc {

struct Options
{
    std::string family;              // "" = the default family
    float  font_px     = 12.0f;      // the document's default size, in units
    float  margin      = 24.0f;      // kept clear around every page
    float  line_height = 1.0f;       // proportional, over every block
    bool   justify     = false;      // over every block, replacing the book's alignment
    float  page_w      = 390.0f;
    float  page_h      = 700.0f;     // <= 0: no pages, one long column (flow)
    uint32_t text      = 0xFF000000u;   // packed 0xAABBGGRR
    uint32_t link      = 0xFFFF0000u;   // blue
    uint32_t page_bg   = 0;             // 0: not painted
    bool   scale_images = true;      // shrink a picture wider than the text to fit

    // Break words with the language's hyphenation patterns where a line would
    // otherwise wrap early; soft hyphens work regardless. Needs the app built with
    // HYPHENATION <lang>... (dil/render/dil_hyphen.h): without the patterns
    // this is quietly nothing. `hyph_language` names the book's language;
    // empty is the app's active one (dil::i18n::current_language()).
    bool        hyphenate = false;
    std::string hyph_language;
};

// Pictures come from the host: a book's are members of an archive.
struct Pictures
{
    // The natural size of `href` (as written in the markup), in units. false: not there.
    std::function<bool(const std::string& href, float& w, float& h)> size;

    // Draw it into the rectangle. Absent: `source` is tried, then a light box.
    std::function<void(DrawList*, const std::string& href, Vec2 a, Vec2 b)> draw;

    // Or say where DIL's own picture cache finds it -- an Image source such as
    // "image://bookart/<book>/<member>" -- and let DIL decode and draw it: on a
    // worker, at the size it is drawn, under the same budget as every other
    // picture found while running (dil_image.cpp). Needs the runtime's painter
    // (set_source_painter; DocumentPage installs it); without one, the box.
    std::function<std::string(const std::string& href)> source;
};

// What draws a picture named by an Image source. DIL's runtime installs it
// (dil_document_page.cpp), so dil::doc on its own -- a layout-only tool, the
// tests -- links no decoder and no texture. It answers what became of the
// picture, as an Image's status does: 1 drawn, 2 still loading (nothing drawn
// yet), 3 it could not be had (nothing drawn; a caller may draw a stand-in).
using SourcePainter = int (*)(DrawList* dl, const std::string& source, Vec2 a, Vec2 b);
void          set_source_painter(SourcePainter painter);
SourcePainter source_painter();

// Pages an app laid out itself, for DocumentPage to show: a book of many
// chapters (a Document each, kept and paginated by the app), where the
// element's own one Document would not do. Registered under a name --
// `DocumentPage { source: name; currentPage: n }` -- the way an image provider
// is. Lengths are layout units, which on a DocumentPage are dp.
//
// Everything is called on the frame thread. The source must outlive its
// registration: remove it before it goes.
class PageSource
{
public:
    virtual ~PageSource() = default;

    // The size of the frame the pages are shown in. Called whenever it moves;
    // a source repaginates to it (when it likes -- it may wait for a drag to
    // stop), and draws what it has meanwhile.
    virtual void set_page_size(float w, float h) = 0;

    virtual int page_count() = 0;

    // Page `page`, its top-left at `origin`, every unit `scale` pixels.
    virtual void draw_page(DrawList* dl, int page, Vec2 origin, float scale) = 0;

    // What is at (x, y) on a page, in the page's own units.
    virtual std::string link_at(int page, float x, float y) { (void)page; (void)x; (void)y; return {}; }
    virtual std::string image_at(int page, float x, float y) { (void)page; (void)x; (void)y; return {}; }

    // A number that moves whenever what draw_page() draws does -- pages
    // repaginated, a picture landed -- so a DocumentPage showing this source
    // is drawn from a recording while it holds (paint caches, P1). 0, the
    // default, says nothing: the page is then painted afresh every frame, as
    // before, whatever else on the screen animates.
    virtual uint64_t revision() { return 0; }
};

void        add_page_source(const std::string& name, PageSource* source);
void        remove_page_source(const std::string& name);
PageSource* find_page_source(const std::string& name);

// A line of a block. `start` and `len` count UTF-16 units of the block's text.
struct LineInfo
{
    float x = 0, y = 0, w = 0;
    int   start = 0, len = 0;
};

struct BlockInfo
{
    int   pos = 0, len = 0;          // in the document's positions
    float top = 0, bottom = 0;
    std::vector<LineInfo> lines;
    struct Img { int pos; float w, h; };
    std::vector<Img> images;
};

class DocumentImpl;

class Document
{
public:
    Document();
    ~Document();

    void set_pictures(Pictures p);

    // The chapter's markup, as UTF-8 bytes.
    void set_html(const char* begin, const char* end);
    void set_options(const Options& o);
    const Options& options() const;

    // Lays the document out; a no-op when nothing changed. Everything below
    // does it first.
    void layout();

    int   page_count();               // >= 1
    float document_height();          // the whole column
    float page_height() const;        // Options::page_h, or the document's when flowing
    int   length();                   // how many positions there are

    // The page, drawn at `origin` (its top-left), every unit `scale` pixels.
    // Flow mode: page 0 is the column, clipped to what is asked of it.
    void draw_page(DrawList* dl, int page, Vec2 origin, float scale);

    // A part of the column, from document y `y0` to `y1`, drawn so that y0 is at origin.
    void draw_range(DrawList* dl, float y0, float y1, Vec2 origin, float scale);

    // Points are in document coordinates: x across, y down the whole column
    // (page * page height + y within the page).
    int  hit_test(float x, float y, bool exact = false);
    std::string link_at(float x, float y);
    std::string image_at(float x, float y);

    int  page_of_position(int pos);       // which page a position is on
    int  first_position_of_page(int page);  // the first position on a page: the reader's anchor
    int  position_of_anchor(const std::string& name);   // "#name"'s place, -1 if none
    float y_of_position(int pos);         // the top of its block, in document units

    const std::string& title() const;

    // For the tests.
    std::vector<BlockInfo> dump();

private:
    std::unique_ptr<DocumentImpl> d_;
};

// A stand-alone use of the pieces, for tests.
std::string to_utf8(const std::u32string&);

} // namespace doc
} // namespace dil
