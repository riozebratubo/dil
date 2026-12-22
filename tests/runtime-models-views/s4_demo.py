"""v9 stage 4's demo: a "v9 views" page -- 2,000 cities from C++ in a ListView
with sections held at the top, a highlight and reused copies, and a sideways
GridView -- with the app logging what the list holds, for the device check."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('src/contacts.h')
h.rep(r'''namespace ui {
struct Contact;
}''', r'''namespace ui {
struct Contact;
struct City;
}''')
h.rep(r'''void notes_counted(int shown, long made, long dropped, long allocated);''', r'''void notes_counted(int shown, long made, long dropped, long allocated);

// v9 stage 4: 2,000 cities in 26 countries, sorted by country, for the views
// page; and what that page's list holds, logged under "dilviews" four times a
// second while it shows: copies live and pooled, section labels, where the
// content is, and the label held at the top.
dil::Model<ui::City>* cities();
void views_counted(int live, int pooled, int labels, int top_dp, const char* section);''')
h.save()

c = Patch('src/contacts.cpp')
c.rep(r'''void notes_counted(int shown, long made, long dropped, long allocated)
{''', r'''namespace {

class Atlas final : public dil::Model<ui::City>
{
public:
    Atlas()
    {
        const int n = 2000;
        rows.resize(n);
        for (int i = 0; i < n; ++i)
        {
            const int country = i * 26 / n;
            char      name[32];
            char      land[32];
            snprintf(name, sizeof(name), "City %04d", i + 1);
            snprintf(land, sizeof(land), "Country %c", 'A' + country);
            rows[(size_t)i].name    = name;
            rows[(size_t)i].country = land;
            rows[(size_t)i].people  = 1000 + (i * 7919) % 90000;
        }
    }
    int count() const override { return (int)rows.size(); }
    const ui::City& row(int i) const override { return rows[(size_t)i]; }

    std::vector<ui::City> rows;
};

} // namespace

dil::Model<ui::City>* cities()
{
    static Atlas a;
    return &a;
}

void views_counted(int live, int pooled, int labels, int top_dp, const char* section)
{
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "dilviews", "live %d pooled %d labels %d top %d section %s",
                        live, pooled, labels, top_dp, section);
#else
    (void)live;
    (void)pooled;
    (void)labels;
    (void)top_dp;
    (void)section;
#endif
}

void notes_counted(int shown, long made, long dropped, long allocated)
{''')
c.save()

m = Patch('ui/main_screen.dil')
m.rep(r'''// NoteCard created while running and destroyed by its own close button.''', r'''// NoteCard created while running and destroyed by its own close button.
// Stage 4, a page of its own too: 2,000 cities from C++ in a ListView with
// sections held at the top, a highlight and reused copies, and a GridView
// flowing sideways.''')
m.rep(r'''// v9: one row of the app's address book, which C++ fills.
struct Contact {
    name: string
    phone: string
    star: bool
}''', r'''// v9: one row of the app's address book, which C++ fills.
struct Contact {
    name: string
    phone: string
    star: bool
}

// v9 stage 4: one row of the views page's list, which C++ fills.
struct City {
    name: string
    country: string
    people: int
}''')
m.rep(r'''    property model<Contact> contacts bind "app::contacts()"''', r'''    property model<Contact> contacts bind "app::contacts()"
    property model<City>    cities bind "app::cities()"''')
m.rep(r'''        Button {
            height: 32
            text: "v9 notes"
            background: root.page == 8 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 8 }
        }''', r'''        Button {
            height: 32
            text: "v9 notes"
            background: root.page == 8 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 8 }
        }
        Button {
            height: 32
            text: "v9 views"
            background: root.page == 9 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 9 }
        }''')
m.rep(r'''            ScrollView {
                id: noteScroll
                stretch: 1
                Flow {
                    id: noteBoard
                    spacing: 6
                }
            }
        }''', r'''            ScrollView {
                id: noteScroll
                stretch: 1
                Flow {
                    id: noteBoard
                    spacing: 6
                }
            }
        }

        // v9 stage 4: views. The list has a copy only for the rows within 80 dp
        // of what shows, and reuses those that scroll away; each country's
        // label is held at the top until the next one pushes it off. Tapping a
        // row makes it current, and the highlight slides to it.
        VerticalLayout {
            spacing: 8

            HorizontalLayout {
                height: 40
                spacing: 8
                Button {
                    width: 64
                    text: "top"
                    onClicked: cityList.positionViewAtBeginning()
                }
                Button {
                    width: 88
                    text: "middle"
                    onClicked: cityList.positionViewAtIndex(1000, ListView.Center)
                }
                Button {
                    width: 64
                    text: "end"
                    onClicked: cityList.positionViewAtEnd()
                }
                Text {
                    alignment: "center"
                    text: "{cityList.count} cities, #{cityList.currentIndex + 1}"
                    color: "#e8e8ee"
                    font.pixelSize: 14
                }
            }

            ListView {
                id: cityList
                stretch: 1
                clip: true
                cacheBuffer: 80
                reuseItems: true
                currentIndex: 0
                highlightMoveDuration: 200
                model: root.cities
                section.property: "country"
                section.labelPositioning: ViewSection.InlineLabels | ViewSection.CurrentLabelAtStart
                section.delegate: Rectangle {
                    height: 28
                    color: "#3a2f5a"
                    Text {
                        x: 12
                        y: 6
                        text: section
                        color: "#e8e8ee"
                        font.pixelSize: 14
                    }
                }
                highlight: Rectangle { color: "#2f2f3c" }
                delegate: Item {
                    height: 44
                    Text {
                        x: 12
                        y: 12
                        text: model.name
                        color: ListView.isCurrentItem ? "#f0c040" : "#e8e8ee"
                        font.pixelSize: 15
                    }
                    Text {
                        x: 200
                        y: 13
                        text: "{model.people} people"
                        color: "#7d7d88"
                        font.pixelSize: 13
                    }
                    onClicked: cityList.currentIndex = index
                }
            }

            GridView {
                id: swatches
                height: 84
                clip: true
                flow: GridView.FlowTopToBottom
                cellWidth: 64
                cellHeight: 42
                model: 60
                delegate: Rectangle {
                    width: 60
                    height: 38
                    radius: 6
                    color: Dil.hsla(index / 60, 0.45, 0.35, 1)
                    Text {
                        x: 8
                        y: 10
                        text: "{index}"
                        color: "#e8e8ee"
                        font.pixelSize: 13
                    }
                }
            }

            // What the list holds, for the device check.
            Timer {
                interval: 250
                repeat: true
                running: root.page == 9
                onTriggered: native {
                    const std::string held = cityList.section_of(cityList.index_at(0.0f, cityList.content_y()));
                    app::views_counted(cityList.live_count(), cityList.pooled_count(),
                                       cityList.section_count(), (int)(cityList.content_y() / 2.75f),
                                       held.c_str());
                }
            }
        }''')
m.save()
print('ok')
