// chooser-test.dil (DelegateChooser and
// ObjectModel) driven through dil::test::Screen<T> instead of
// chooser-test.cpp's hand-rolled frame()/tap(). Same screen, same checks, at
// the same scale (1.0, so a dp is a px, as the original's comment says).
//
//   .\tests\runtime-models-views\chooser-dtest.ps1
#include "chooser-test.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width = 300.0f;
    o.height = 1000.0f;
    o.scale = 1.0f;
    return o;
}

const std::vector<dil::Item*>& kids(dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it->child_list();
    return k ? *k : none;
}

std::string tree(dil::Item* it)
{
    if (!it)
        return "(none)";
    if (const dil::Text* t = dynamic_cast<dil::Text*>(it))
        return t->text;
    if (!it->child_list())
        return "#";
    std::string out = "[";
    bool first = true;
    for (dil::Item* k : kids(it))
    {
        out += (first ? "" : " ") + tree(k);
        first = false;
    }
    return out + "]";
}

dil::Item* child(Screen<ui::ChooserTest>& s, size_t i) { return kids(&s.root())[i]; }

// The original taps 2 px in from the target's left edge, at its vertical
// centre -- not the middle, so a row's own handler is hit rather than
// whatever else sits at its exact centre.
void tap(Screen<ui::ChooserTest>& s, const dil::Item* it)
{
    const dil::Rect r = it->frame;
    s.tap(r.x + 2.0f, r.y + r.h * 0.5f);
}

} // namespace

DIL_TEST(Chooser, delegate_chooser)
{
    Screen<ui::ChooserTest> s(opts());
    s.frames(2);   // ctor already ran one
    dil::ListView* chat = static_cast<dil::ListView*>(child(s, 1));
    dil::Item*     btns = child(s, 2);

    EXPECT2(std::to_string(chat->rows) == "3", "three messages");
    EXPECT2(tree(chat->item_at_index(0)) == "[note hi 0]", "a note, chosen by its kind");
    EXPECT2(tree(chat->item_at_index(1)) == "[[photo cat]]", "a photo");
    EXPECT2(tree(chat->item_at_index(2)) == "[else 3]", "anything else: the choice with no roleValue");
    EXPECT2(std::to_string((int)chat->item_at_index(1)->frame.h) == "40", "a row as tall as its choice");

    // The chosen element's handler.
    const dil::Item* other = chat->item_at_index(2);
    tap(s, kids(const_cast<dil::Item*>(other))[0]);
    EXPECT2(tree(child(s, 0)) == "tapped ?", "the chosen element's handler");

    // The role changed: the row makes the other choice.
    tap(s, kids(btns)[0]);
    EXPECT2(tree(chat->item_at_index(0)) == "[[photo hi]]", "the first message is a photo now");

    tap(s, kids(btns)[1]);
    EXPECT2(tree(chat->item_at_index(3)) == "[note new 3]", "an added note");

    // A table choosing by column.
    dil::TableView* cells = static_cast<dil::TableView*>(child(s, 4));
    EXPECT2(tree(cells->item_at_cell(0, 1)) == "[K:photo]", "column 0's choice");
    EXPECT2(tree(cells->item_at_cell(1, 1)) == "[T:cat]", "every other column's");
}

DIL_TEST(Chooser, object_model)
{
    Screen<ui::ChooserTest> s(opts());
    s.frames(2);
    dil::ListView* paged = static_cast<dil::ListView*>(child(s, 3));
    dil::Item*     btns  = child(s, 2);

    EXPECT2(std::to_string(paged->rows) == "3", "three items");
    const dil::Item* first = paged->item_at_index(0);
    EXPECT2(tree(const_cast<dil::Item*>(first)) == "[page 0 0]", "the first item, ObjectModel.index 0");
    EXPECT2(tree(paged->item_at_index(1)) == "second 1", "the second");
    EXPECT2(paged->item_at_index(2) == nullptr, "the third is out of view");

    tap(s, first);
    EXPECT2(tree(const_cast<dil::Item*>(first)) == "[page 0 1]", "its handler runs");
    EXPECT2(tree(kids(btns)[2]) == "taps 1", "and changed the component");

    // Scrolled away and back: the same item, as it was.
    paged->set_content_y(60.0f);
    s.frames(2);
    EXPECT2(paged->item_at_index(0) == nullptr, "the first item out of view");
    EXPECT2(tree(paged->item_at_index(2)) == "[third]", "the third in view");
    paged->set_content_y(0.0f);
    s.frames(2);
    EXPECT2(paged->item_at_index(0) == first, "the same item came back");
    EXPECT2(tree(paged->item_at_index(0)) == "[page 0 1]", "with what it showed");
}
