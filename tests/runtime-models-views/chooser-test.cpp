// Drives v9 stage 5's DelegateChooser and ObjectModel test screen,
// tests\runtime-models-views\chooser-test.dil, frame by frame.
//
//   tests\runtime-models-views\screen-test.ps1 -Name chooser-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include "chooser-test.dil.h"

#include <stdio.h>

#include <string>
#include <vector>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

const float kDt   = 0.016f;
double      g_now = 0.0;

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 300.0f, 1000.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(C& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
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

template <class C>
dil::Item* child(C& s, size_t i)
{
    return kids(&s.root())[i];
}

template <class C>
void tap(C& s, const dil::Item* it)
{
    const dil::Rect r = it->frame;
    dil::input::press(1, r.x + 2.0f, r.y + r.h * 0.5f, g_now);
    frame(s);
    dil::input::release(1, r.x + 2.0f, r.y + r.h * 0.5f, g_now);
    frames(s, 3);
}

void chooser()
{
    ui::ChooserTest s;
    frames(s, 3);
    dil::ListView* chat = static_cast<dil::ListView*>(child(s, 1));
    dil::Item*     btns = child(s, 2);

    same(std::to_string(chat->rows), "3", "three messages");
    same(tree(chat->item_at_index(0)), "[note hi 0]", "a note, chosen by its kind");
    same(tree(chat->item_at_index(1)), "[[photo cat]]", "a photo");
    same(tree(chat->item_at_index(2)), "[else 3]", "anything else: the choice with no roleValue");
    same(std::to_string((int)chat->item_at_index(1)->frame.h), "40", "a row as tall as its choice");

    // The chosen element's handler.
    const dil::Item* other = chat->item_at_index(2);
    tap(s, kids(const_cast<dil::Item*>(other))[0]);
    same(tree(child(s, 0)), "tapped ?", "the chosen element's handler");

    // The role changed: the row makes the other choice.
    tap(s, kids(btns)[0]);
    same(tree(chat->item_at_index(0)), "[[photo hi]]", "the first message is a photo now");

    tap(s, kids(btns)[1]);
    same(tree(chat->item_at_index(3)), "[note new 3]", "an added note");

    // A table choosing by column.
    dil::TableView* cells = static_cast<dil::TableView*>(child(s, 4));
    same(tree(cells->item_at_cell(0, 1)), "[K:photo]", "column 0's choice");
    same(tree(cells->item_at_cell(1, 1)), "[T:cat]", "every other column's");
}

void object_model()
{
    ui::ChooserTest s;
    frames(s, 3);
    dil::ListView* paged = static_cast<dil::ListView*>(child(s, 3));
    dil::Item*     btns  = child(s, 2);

    same(std::to_string(paged->rows), "3", "three items");
    const dil::Item* first = paged->item_at_index(0);
    same(tree(const_cast<dil::Item*>(first)), "[page 0 0]", "the first item, ObjectModel.index 0");
    same(tree(paged->item_at_index(1)), "second 1", "the second");
    check(paged->item_at_index(2) == nullptr, "the third is out of view");

    tap(s, first);
    same(tree(const_cast<dil::Item*>(first)), "[page 0 1]", "its handler runs");
    same(tree(kids(btns)[2]), "taps 1", "and changed the component");

    // Scrolled away and back: the same item, as it was.
    paged->set_content_y(60.0f);
    frames(s, 2);
    check(paged->item_at_index(0) == nullptr, "the first item out of view");
    same(tree(paged->item_at_index(2)), "[third]", "the third in view");
    paged->set_content_y(0.0f);
    frames(s, 2);
    check(paged->item_at_index(0) == first, "the same item came back");
    same(tree(paged->item_at_index(0)), "[page 0 1]", "with what it showed");
}

} // namespace

int main()
{
    chooser();
    object_model();
    printf("\n%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
