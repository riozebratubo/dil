// DIL - DocumentPage. Included from dil.h, after Item.
//
// An HTML chapter laid out and painted with dil::doc (dil/doc/dil_doc.h),
// which is what an app's reader is built on.
//
//     DocumentPage {
//         width: parent.width; height: parent.height
//         text: chapterHtml               // set from the book's own bytes
//         font.pixelSize: 16
//         paged: true                     // false: one flowing column instead
//         currentPage: 0
//     }
//
// linkAt(x, y), imageAt(x, y) and anchorAt(name) are methods, not signals: an
// app calls them from wherever it already has a tap's position -- a
// TapHandler's onTapped, typically.
//
// Every length here is in dp, like the rest of a screen; DocumentPage divides
// by the frame's scale before handing it to dil::doc (which works in its own
// "layout units") and multiplies back by that scale only when
// it draws, so a page holds the same amount of text at any density.
//
// Unpaged (`paged: false`), it reports the whole document's height as its
// implicit height -- put it in a Flickable or a ScrollView's contentItem and it
// scrolls like any other tall content. Paged, it shows one page at frame's size
// and `currentPage` picks which.
//
// Or it shows pages an app laid out itself: `source` names a dil::doc::
// PageSource the app registered (dil::doc::add_page_source) -- a whole book,
// chapters and all -- and `currentPage` is a page of that. The element then
// lays nothing out: it tells the source its frame's size, in dp, and draws the
// page the source has. `text` and the typography are the source's business.
//
// Pictures a document names by an Image source (dil::doc::Pictures::source)
// are drawn through DIL's picture cache, decoded on a worker at the size they
// are shown; each DocumentPage holds the ones it drew last and lets go of the
// rest.
#pragma once

#include "dil/doc/dil_doc.h"

#include <memory>

namespace dil {

struct DocPictureSet;

class DocumentPage : public Item
{
public:
    DocumentPage();
    ~DocumentPage() override;
    uint64_t paint_sig() const override;

    // A picture inside the document landing may move its text: measured again
    // (sync() does nothing when nothing it reads changed).
    bool content_changed() override { return true; }

    // ---- inputs -------------------------------------------------------------
    std::string source;               // a registered PageSource's name; "" = its own document
    std::string text;                 // the chapter's HTML

    std::string font_family;          // font.family; "" is the default
    float       pixel_size  = 0.0f;   // font.pixelSize in device px (dilc scales it); 0 = the host default
    float       margin      = -1.0f;  // device px (dilc scales it from dp); unset = 24 dp; on every page
    float       line_height = 1.0f;   // proportional, 1..3 as the reader uses it
    bool        justify     = false;

    bool        paged        = false; // false: one flowing column (implicit_size reports its height)
    int         current_page = 0;     // which page paged shows; clamped to pageCount()-1

    Color color      = Color::rgba(0, 0, 0, 255);
    Color link_color = Color::rgba(51, 102, 204, 255);
    bool  scale_images = true;        // Q18: shrink a picture wider than the text

    // Images: an app sets this once, before the first paint, from wherever its
    // book's pictures come from (an EPUB's zip, typically). Left unset, every
    // picture draws as a light placeholder box -- dil::doc's own default.
    void set_pictures(doc::Pictures p);

    // ---- what it came to, read back -----------------------------------------
    int   page_count() const;
    float document_height() const;     // dp; the whole flowing column
    std::string link_at(float x, float y) const;     // x, y: item-local px (as a handler's are)
    std::string image_at(float x, float y) const;
    int   anchor_at(const std::string& name) const;  // the page that anchor is on, -1 if none
    const std::string& title() const;

    void paint(const Ctx& c) override;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

private:
    std::unique_ptr<DocPictureSet> pictures_;
    mutable float  source_w_ = -1.0f, source_h_ = -1.0f;   // what `source` was last told

    doc::PageSource* page_source() const { return doc::find_page_source(source); }

    mutable doc::Document doc_;
    mutable doc::Pictures pics_;
    mutable bool   pics_set_ = false;
    mutable std::string synced_text_;
    mutable std::string synced_family_;
    mutable float  synced_px_     = -1.0f;
    mutable float  synced_margin_ = -1.0f;
    mutable float  synced_lh_     = -1.0f;
    mutable bool   synced_justify_ = false;
    mutable bool   synced_scale_images_ = true;
    mutable float  synced_page_w_ = -1.0f;
    mutable float  synced_page_h_ = -1.0f;
    mutable uint32_t synced_text_col_ = 0;
    mutable uint32_t synced_link_col_ = 0;
    mutable float  scale_ = 1.0f;      // the c.scale last synced with, for x/y and drawing
    // Rebuilds the dil::doc::Document's html/options when a property or the
    // frame's dp size changed since the last time. `page_w`/`page_h` are dp;
    // `page_h` <= 0 means flow (dil::doc::Options' own convention).
    void sync(float page_w, float page_h, float scale) const;
};

} // namespace dil
