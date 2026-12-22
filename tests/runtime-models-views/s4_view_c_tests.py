"""v9 stage 4, slice C: section checks in the runtime test and the views test."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

t = Patch('tests/runtime-models-views/view-runtime-test.cpp')
t.rep(r'''} // namespace

int main()''', r'''// Section labels by hand: a Rectangle 12 tall with the label it was given.
struct Label
{
    dil::Rectangle item;
    std::string    text;
};

struct Sections
{
    std::vector<std::unique_ptr<Label>> labels;
    int made = 0, dropped = 0;

    static std::string section(void*, int row) { return std::string(1, (char)('A' + row / 5)); }

    static void* make(void* s, const std::string& text, const dil::Ctx*)
    {
        Sections& sc = *static_cast<Sections*>(s);
        auto l = std::make_unique<Label>();
        l->text        = text;
        l->item.h_mode = dil::SizeMode::Affine;
        l->item.h_off  = 12.0f;
        Label* raw = l.get();
        sc.labels.push_back(std::move(l));
        ++sc.made;
        return raw;
    }

    static void drop(void* s, void* copy)
    {
        Sections& sc = *static_cast<Sections*>(s);
        for (size_t i = 0; i < sc.labels.size(); ++i)
            if (sc.labels[i].get() == copy)
            {
                sc.labels.erase(sc.labels.begin() + (long)i);
                ++sc.dropped;
                return;
            }
    }

    static dil::Item* item(void* copy) { return &static_cast<Label*>(copy)->item; }
    static void text(void* copy, const std::string& t) { static_cast<Label*>(copy)->text = t; }
};

// The label shown at a y, or "".
std::string label_at(const Sections& sc, float y)
{
    for (const auto& l : sc.labels)
        if ((long)l->item.frame.y == (long)y)
            return l->text;
    return std::string();
}

void sections()
{
    Scope    s;
    Sections sc;
    s.model   = model(100);
    s.uniform = true;
    dil::ListView v;
    v.cache_buffer = 0.0f;
    v.delegate     = s.hooks(false);
    // Rows share the scope as their section source: the hooks ignore it.
    v.delegate.section      = &Sections::section;
    v.delegate.make_section = [](void*, const std::string& t, const dil::Ctx* c) -> void* {
        return Sections::make(g_sections, t, c);
    };
    v.delegate.drop_section = [](void*, void* copy) { Sections::drop(g_sections, copy); };
    v.delegate.section_item = &Sections::item;
    v.delegate.section_text = &Sections::text;
    g_sections = &sc;
    frame(v);

    same(v.section_of(7), 'B', "row 7 is in section B");
    // Rows of five: A's label (12) then rows 0-4 (150), B's label, rows 5-9...
    same((long)v.item_at_index(0)->frame.y, 12, "row 0 after its section's label");
    same((long)v.item_at_index(5)->frame.y, 12 + 150 + 12, "row 5 after A's rows and B's label");
    check(label_at(sc, 0.0f) == "A" && label_at(sc, 162.0f) == "B", "labels where their sections start");
    same((long)v.content_size().h, 100 * 30 + 20 * 12, "content: every row and every label");
    same(v.section_count(), 2, "two labels in a 300 px window");

    // Scrolled into section C, with its label held at the top.
    v.section_labels = dil::ListView::InlineLabels | dil::ListView::CurrentLabelAtStart;
    v.set_content_y(340.0f);
    frame(v);
    // C starts at 324: its label at -16 inline, the held one at 0.
    check(label_at(sc, 0.0f) == "C", "the current section's label is held at the top");
    // D's label comes at 486 - 340 = 146; nearer than the held label's height
    // it pushes the held one up.
    v.set_content_y(480.0f);
    frame(v);
    check(label_at(sc, -6.0f) == "C", "D's label pushes C's up: " + label_at(sc, -6.0f));
    check(label_at(sc, 6.0f) == "D", "D's inline label below it");

    // The next section's label at the end.
    v.section_labels = dil::ListView::NextLabelAtEnd;
    v.set_content_y(0.0f);
    frame(v);
    check(label_at(sc, 288.0f) == "C", "the next section beyond the viewport, at its end: " + label_at(sc, 288.0f));
    same(v.item_at_index(0)->frame.y == 0.0f ? 1 : 0, 1, "no inline labels without InlineLabels");
    g_sections = nullptr;
}

} // namespace

int main()''')
t.rep(r'''// Along a horizontal view a row's size is its width.
bool g_wide = false;''', r'''// Along a horizontal view a row's size is its width.
bool g_wide = false;

struct Sections;
Sections* g_sections = nullptr;''')
t.rep(r'''    extras();
    snapping();''', r'''    extras();
    snapping();
    sections();''')
t.save()

d = Patch('tests/runtime-models-views/views-test.dil')
d.rep(r'''//   7 recycled Text: what the tag view's copies said as they were pooled and reused''', r'''//   7 recycled Text: what the tag view's copies said as they were pooled and reused
//   8 grouped ListView over the people model, sectioned by the first letter of
//             `team`, labels inline and held at the start''')
d.rep(r'''struct Person { name: string, age: int }''', r'''struct Person { name: string, age: int, team: string }''')
d.rep(r'''    Text { text: "pooled {pooled} reused {reused}" }
}''', r'''    Text { text: "pooled {pooled} reused {reused}" }

    ListView {
        id: grouped
        height: 200
        cacheBuffer: 0
        model: root.people
        section.property: "team"
        section.criteria: ViewSection.FirstCharacter
        section.labelPositioning: ViewSection.InlineLabels | ViewSection.CurrentLabelAtStart
        section.delegate: Rectangle {
            height: 10
            Text { text: "[{section}]" }
        }
        delegate: Text {
            height: 20
            text: "{model.name} {ListView.section}{ListView.previousSection == ListView.section ? 0 : 1}"
        }
    }
}''')
d.save()

c = Patch('tests/runtime-models-views/views-test.cpp')
c.rep(r'''    p.name = "p" + std::to_string(i);
    p.age  = i;
    return p;''', r'''    p.name = "p" + std::to_string(i);
    p.age  = i;
    p.team = std::string(1, (char)('a' + (i / 4) % 26)) + "team";
    return p;''')
c.rep(r'''void int_view()
{''', r'''void sectioned()
{
    ui::ViewsTest s;
    People        people;
    for (int i = 0; i < 400; ++i)
        people.rows.push_back(person(i));
    s.set_people(&people);
    frame(s);
    frame(s);
    dil::ListView* v = view(s, 8);
    same(v->section_of(5), "b", "the first letter of row 5's team");
    same(tree(v->item_at_index(0)), "p0 a1", "a delegate reads its section, and that it starts one");
    same(tree(v->item_at_index(1)), "p1 a0", "and that it does not");
    // a's label (10), four rows (80), b's label...
    same(std::to_string((int)(v->item_at_index(4)->frame.y - v->frame.y)), "100", "row 4 after a's rows and b's label");
    // The labels: two in the window, and the one held at the top.
    same(std::to_string(v->section_count()), "3", "three label copies");
    v->set_content_y(95.0f);
    frame(s);
    frame(s);
    // b starts at 90 in content, so the held label shows b at the top.
    bool held = false;
    for (dil::Item* k : kids(v))
        if (tree(k) == "[[b]]" && (int)k->frame.y == (int)v->frame.y)
            held = true;
    check(held, "b's label is held at the top");
}

void int_view()
{''')
c.rep(r'''    int_view();
    list_view();''', r'''    sectioned();
    int_view();
    list_view();''')
c.save()
print('ok')
