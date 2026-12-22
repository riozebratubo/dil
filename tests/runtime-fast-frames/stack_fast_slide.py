# One-off edit (2026-10-20): StackView's slide runs in fast frames. The slide
# animation is made a native fast one (dil::stack_fast_slide): at each full
# frame it names the page that moves, and after each fast-frame step it moves
# that page's x without a layout pass; the frame that ends the slide lays the
# pages out as before. Run once from the repo root.
import sys


def edit(p, pairs):
    s = open(p, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for old, new in pairs:
        old = old.replace('\n', nl)
        new = new.replace('\n', nl)
        if s.count(old) != 1:
            sys.exit('%s: expected one of: %s' % (p, old[:80]))
        s = s.replace(old, new)
    open(p, 'w', encoding='utf-8', newline='').write(s)


edit('dil/runtime/dil_nav.h', [
    ('''namespace dil {

//-----------------------------------------------------------------------------
// StackView''', '''namespace dil {

class Animation;

//-----------------------------------------------------------------------------
// StackView'''),
    ('''    std::vector<Made> made;
};''', '''    std::vector<Made> made;

    // The slide in fast frames (stack_fast_slide): how far it is, as the
    // control's `slide` says, and which way the box reads (mirrored) when the
    // pages were last placed.
    float (*slide)(void* owner) = nullptr;
    bool  mirrored              = false;
};

// The slide as a fast animation ("Fast frames" in dil.h): `anim` (the
// control's slide animation) moves the page coming in or going out by its x
// alone in the frames between, with what it drew moved as it is; the frame
// that ends it places the pages as stack_place() always has. `value` reads the
// control's `slide`. Not for a stack with transitions of its own (custom).
void stack_fast_slide(void* owner, Animation& anim, float (*value)(void* owner));'''),
])

edit('dil/runtime/dil_nav.cpp', [
    ('''#include "dil/runtime/dil_easing.h"''', '''#include "dil/runtime/dil_animation.h"
#include "dil/runtime/dil_easing.h"'''),
    ('''void stack_place_pages(void* owner, Item& box, float k, float total_ms, bool mirrored)
{
    PageStack& s = stack_for(owner);''', '''namespace {

// The page the slide moves at `k`, and where: coming in when pushing, going
// out when popping. Null when nothing moves (the slide is over, or the stack
// plays transitions of its own).
Item* sliding_page(PageStack& s, float k, float& x)
{
    if (s.custom || !s.box || k >= 1.0f)
        return nullptr;
    const float w = s.mirrored ? -s.box->frame.w : s.box->frame.w;
    if (s.dir > 0.0f)
    {
        x = (1.0f - k) * w;
        return s.pages.empty() ? nullptr : s.pages.back();
    }
    x = k * w;
    return s.leaving;
}

} // namespace

void stack_fast_slide(void* owner, Animation& anim, float (*value)(void* owner))
{
    stack_for(owner).slide = value;
    anim.set_fast_native(
        [](void* o, std::vector<Item*>& out) {
            PageStack& s = stack_for(o);
            float      x = 0.0f;
            if (s.slide)
                if (Item* page = sliding_page(s, s.slide(o), x))
                    out.push_back(page);
        },
        [](void* o) {
            PageStack& s = stack_for(o);
            float      x = 0.0f;
            if (s.slide)
                if (Item* page = sliding_page(s, s.slide(o), x))
                {
                    page->x = x;   // no layout: a fast frame moves what it drew
                    fast_touch(page);
                }
        },
        owner, 8);
}

void stack_place_pages(void* owner, Item& box, float k, float total_ms, bool mirrored)
{
    PageStack& s = stack_for(owner);
    s.mirrored   = mirrored;'''),
])

edit('dil/controls/common/stack_view.dil', [(
    '''    function dil_start() native {
        dil::stack_init(&self, pages, self.initialItem());''',
    '''    function dil_start() native {
        dil::stack_init(&self, pages, self.initialItem());
        // The slide in fast frames: the page moves by what it drew, without
        // the screen being built again, until the frame that ends it.
        dil::stack_fast_slide(&self, slideAnim, +[](void* p_) {
            return (float)static_cast<decltype(&self)>(p_)->slide();
        });''')])
print('done')
