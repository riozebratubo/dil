"""v9 stage 6 demo, answers 25 and 28: a "v9 scale" page. 10,000 contacts from a
C++ model, sectioned by first letter with the current letter held at the top,
in a ListView that reuses its copies and plays add, remove and displaced
transitions. "insert" and "remove" change the row in the middle of the view;
"stress" keeps doing both, eleven times a second, while the list is flung. The
page logs what the list holds and the native heap under "dilscale" four times a
second while it shows."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

d = Patch('ui/main_screen.dil')
d.rep(r'''    // v9 stage 5: the table's order, which its header's titles set.''', r'''    // v9 stage 6: 10,000 contacts, and whether the page keeps changing them.
    property model<Contact> crowd bind "app::scale_contacts()"
    property bool           stress: false

    // v9 stage 5: the table's order, which its header's titles set.''')
d.rep(r'''        Button {
            height: 32
            text: "v9 stage 5"
            background: root.page == 10 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 10 }
        }''', r'''        Button {
            height: 32
            text: "v9 stage 5"
            background: root.page == 10 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 10 }
        }
        Button {
            height: 32
            text: "v9 scale"
            background: root.page == 11 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 11 }
        }''')
d.rep(r'''                    app::stage5_counted(carousel.current_index(), (int)(carousel.offset() * 100.0f),
                                        carousel.live_count(), cityTable.live_count(),
                                        cityTable.pooled_count(), row, self.sortKey().c_str(),
                                        self.sortUp(), name.c_str());
                }
            }
        }''', r'''                    app::stage5_counted(carousel.current_index(), (int)(carousel.offset() * 100.0f),
                                        carousel.live_count(), cityTable.live_count(),
                                        cityTable.pooled_count(), row, self.sortKey().c_str(),
                                        self.sortUp(), name.c_str());
                }
            }
        }

        // v9 stage 6: scale. 10,000 contacts, a copy only for the rows in view
        // and 120 dp around them, reused as they scroll. "insert" and "remove"
        // change the row in the middle of the view, which fades in or out while
        // the rows below slide; "stress" keeps doing both while you fling.
        VerticalLayout {
            spacing: 8

            HorizontalLayout {
                height: 40
                spacing: 8
                Button {
                    width: 84
                    text: "insert"
                    onClicked: native {
                        app::scale_insert(scaleList.index_at(1.0f, scaleList.content_y() + scaleList.viewport().h * 0.5f));
                    }
                }
                Button {
                    width: 84
                    text: "remove"
                    onClicked: native {
                        app::scale_remove(scaleList.index_at(1.0f, scaleList.content_y() + scaleList.viewport().h * 0.5f));
                    }
                }
                Button {
                    width: 96
                    text: root.stress ? "stop" : "stress"
                    background: root.stress ? "#7a5af0" : "#2a2a34"
                    onClicked: { root.stress = !root.stress }
                }
                Text {
                    alignment: "center"
                    text: "{scaleList.count}"
                    color: "#e8e8ee"
                    font.pixelSize: 14
                }
            }

            ListView {
                id: scaleList
                stretch: 1
                clip: true
                cacheBuffer: 120
                reuseItems: true
                model: root.crowd
                section.property: "name"
                section.criteria: ViewSection.FirstCharacter
                section.labelPositioning: ViewSection.InlineLabels | ViewSection.CurrentLabelAtStart
                section.delegate: Rectangle {
                    height: 28
                    color: "#3a2f5a"
                    Text {
                        x: 16
                        y: 6
                        text: section
                        color: "#e8e8ee"
                        font.pixelSize: 14
                    }
                }
                add: Transition {
                    NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 180 }
                }
                remove: Transition {
                    NumberAnimation { property: "opacity"; to: 0; duration: 180 }
                }
                displaced: Transition {
                    NumberAnimation { properties: "x,y"; duration: 180 }
                }
                delegate: Item {
                    height: 56
                    Rectangle {
                        x: 12
                        y: 10
                        width: 36
                        height: 36
                        radius: 18
                        color: model.star ? "#f0c040" : "#4a3f7a"
                    }
                    Text {
                        x: 60
                        y: 8
                        text: model.name
                        color: "#e8e8ee"
                        font.pixelSize: 15
                    }
                    Text {
                        x: 60
                        y: 30
                        text: model.phone
                        color: "#7d7d88"
                        font.pixelSize: 12
                    }
                }
            }

            // Stress: a row inserted or removed in the middle of the view,
            // eleven times a second.
            Timer {
                interval: 90
                repeat: true
                running: root.page == 11 && root.stress
                onTriggered: native {
                    app::scale_step(scaleList.index_at(1.0f, scaleList.content_y() + scaleList.viewport().h * 0.5f));
                }
            }

            // What the list holds, and the native heap, for the device check.
            Timer {
                interval: 250
                repeat: true
                running: root.page == 11
                onTriggered: native {
                    app::scale_counted(scaleList.live_count(), scaleList.pooled_count(), scaleList.dying_count(),
                                       scaleList.section_count(), scaleList.rows, (int)scaleList.content_y(),
                                       self.stress());
                }
            }
        }''')
d.save()

h = Patch('src/contacts.h')
h.rep(r'''void stage5_counted(int current, int offset100, int cards, int cells, int pooled, int top_row,
                    const char* key, bool up, const char* first);''', r'''void stage5_counted(int current, int offset100, int cards, int cells, int pooled, int top_row,
                    const char* key, bool up, const char* first);

// v9 stage 6: 10,000 contacts sorted by name, for the scale page. Inserting puts
// a new contact right after `row`, where it sorts; removing takes `row` away;
// a stress step does one or the other in turn, sometimes three rows at once.
// What the page's list holds is logged under "dilscale" four times a second
// while it shows, with the native heap and how many changes were made.
dil::Model<ui::Contact>* scale_contacts();
void scale_insert(int row);
void scale_remove(int row);
void scale_step(int row);
void scale_counted(int live, int pooled, int dying, int labels, int rows, int top_px, bool stress);''')
h.save()

c = Patch('src/contacts.cpp')
c.rep(r'''#ifdef __ANDROID__
#include <android/log.h>
#endif''', r'''#ifdef __ANDROID__
#include <android/log.h>
#include <malloc.h>
#endif''')
c.rep(r'''void stage5_counted(int current, int offset100, int cards, int cells, int pooled, int top_row,
                    const char* key, bool up, const char* first)
{''', r'''namespace {

class Crowd final : public dil::Model<ui::Contact>
{
public:
    Crowd()
    {
        static const char* const kFirst[] = {
            "Ada", "Alan", "Beatrix", "Boris", "Clara", "Cyrus", "Dora", "Dmitri", "Edith", "Emil",
            "Flora", "Felix", "Greta", "Gustav", "Hilda", "Hugo", "Ines", "Igor", "Joan", "Jonas",
            "Kira", "Kurt", "Lena", "Lucas", "Mara", "Milo", "Nora", "Nils", "Olga", "Otto",
            "Paula", "Pavel", "Quinn", "Quentin", "Rosa", "Rafael", "Sofia", "Stefan", "Tara", "Tomas",
            "Uma", "Ulrich", "Vera", "Victor", "Wanda", "Walter", "Xenia", "Xavier", "Yara", "Yusuf",
            "Zoe", "Zeno",
        };
        static const char* const kLast[] = {
            "Abbott", "Barros", "Castell", "Dunmore", "Eriksen", "Fontaine", "Garrido", "Holm", "Iversen",
            "Jansen", "Kowalski", "Lindqvist", "Moreau", "Novak", "Okafor", "Petrov", "Quiroga", "Rossi",
            "Sato", "Tanaka", "Ueda", "Vargas", "Weber", "Xu", "Yilmaz", "Zapata",
        };
        const int nf = (int)(sizeof(kFirst) / sizeof(kFirst[0]));
        const int nl = (int)(sizeof(kLast) / sizeof(kLast[0]));
        uint32_t seed = 20260917u;
        auto rnd = [&](int n) {
            seed = seed * 1664525u + 1013904223u;
            return (int)((seed >> 8) % (uint32_t)n);
        };
        rows.resize(10000);
        for (size_t i = 0; i < rows.size(); ++i)
        {
            char name[64];
            char phone[32];
            snprintf(name, sizeof(name), "%s %c. %s", kFirst[rnd(nf)], 'A' + rnd(26), kLast[rnd(nl)]);
            snprintf(phone, sizeof(phone), "+1 555 %03d %04d", rnd(1000), rnd(10000));
            rows[i].name  = name;
            rows[i].phone = phone;
            rows[i].star  = rnd(9) == 0;
        }
        std::sort(rows.begin(), rows.end(),
                  [](const ui::Contact& a, const ui::Contact& b) { return a.name < b.name; });
    }
    int count() const override { return (int)rows.size(); }
    const ui::Contact& row(int i) const override { return rows[(size_t)i]; }

    std::vector<ui::Contact> rows;
    int inserts = 0, removes = 0, step = 0;
};

Crowd& crowd()
{
    static Crowd c;
    return c;
}

} // namespace

dil::Model<ui::Contact>* scale_contacts()
{
    return &crowd();
}

void scale_insert(int row)
{
    Crowd& c = crowd();
    if (c.rows.empty())
        return;
    row = row < 0 ? 0 : (row >= c.count() ? c.count() - 1 : row);
    ui::Contact n = c.rows[(size_t)row];
    n.name += " +";   // sorts right after the row it copies
    n.star = !n.star;
    c.rows.insert(c.rows.begin() + row + 1, n);
    c.inserted(row + 1, row + 1);
    ++c.inserts;
}

void scale_remove(int row)
{
    Crowd& c = crowd();
    if (c.rows.size() <= 1)
        return;
    row = row < 0 ? 0 : (row >= c.count() ? c.count() - 1 : row);
    c.rows.erase(c.rows.begin() + row);
    c.removed(row, row);
    ++c.removes;
}

void scale_step(int row)
{
    // Insert, remove, insert three, remove three: the count stays near 10,000.
    const int phase = crowd().step++ % 4;
    const int times = phase < 2 ? 1 : 3;
    for (int i = 0; i < times; ++i)
    {
        if (phase % 2 == 0)
            scale_insert(row);
        else
            scale_remove(row);
    }
}

void scale_counted(int live, int pooled, int dying, int labels, int rows, int top_px, bool stress)
{
#ifdef __ANDROID__
    const struct mallinfo mi = mallinfo();
    __android_log_print(ANDROID_LOG_INFO, "dilscale",
                        "live %d pooled %d dying %d labels %d rows %d top %d stress %d heap %zu inserts %d removes %d",
                        live, pooled, dying, labels, rows, top_px, stress ? 1 : 0, (size_t)mi.uordblks,
                        crowd().inserts, crowd().removes);
#else
    (void)live;
    (void)pooled;
    (void)dying;
    (void)labels;
    (void)rows;
    (void)top_px;
    (void)stress;
#endif
}

void stage5_counted(int current, int offset100, int cards, int cells, int pooled, int top_row,
                    const char* key, bool up, const char* first)
{''')
c.rep(r'''#include <stdio.h>

#include <vector>''', r'''#include <stdio.h>

#include <algorithm>
#include <vector>''')
c.save()
print('ok')
