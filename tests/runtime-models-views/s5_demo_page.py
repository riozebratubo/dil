"""v9 stage 5 demo: a "v9 stage 5" page on the app's main screen -- a carousel
PathView of twelve cards along two curves, scaled, faded and raised by
PathAttributes, and a sortable TableView of the views page's 2,000 cities under
a HorizontalHeaderView whose titles sort it. What both hold is logged under
"dilstage5" four times a second while the page shows, for the device check."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

d = Patch('ui/main_screen.dil')
d.rep(r'''    property model<City>    cities bind "app::cities()"''', r'''    property model<City>    cities bind "app::cities()"

    // v9 stage 5: the table's order, which its header's titles set.
    property string         sortKey: "name"
    property bool           sortUp:  true''')
d.rep(r'''        Button {
            height: 32
            text: "v9 views"
            background: root.page == 9 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 9 }
        }
    }''', r'''        Button {
            height: 32
            text: "v9 views"
            background: root.page == 9 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 9 }
        }
        Button {
            height: 32
            text: "v9 stage 5"
            background: root.page == 10 ? "#7a5af0" : "#2a2a34"
            onClicked: { root.page = 10 }
        }
    }

    // v9 stage 5: the cities in the table's order.
    SortFilterModel {
        id: citySorted
        model: root.cities
        sortBy: root.sortKey
        ascending: root.sortUp
    }

    function cityColumn(column: int) -> real {
        return column == 0 ? 120 : (column == 1 ? 112 : 96)
    }''')
d.rep(r'''            // What the list holds, for the device check.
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
        }''', r'''            // What the list holds, for the device check.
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
        }

        // v9 stage 5: a carousel and a sortable table. The carousel's cards
        // ride two curves, largest, brightest and on top in the middle; drag
        // them, or tap one to bring it there. The table shows the cities
        // sorted by the column whose title was tapped last -- tapped again, the
        // other way -- with only the cells in view made, and reused as it
        // scrolls.
        VerticalLayout {
            spacing: 8

            PathView {
                id: carousel
                height: 200
                clip: true
                model: 12
                pathItemCount: 7
                preferredHighlightBegin: 0.5
                preferredHighlightEnd: 0.5
                path: Path {
                    startX: 0
                    startY: 120
                    PathAttribute { name: "itemScale"; value: 0.55 }
                    PathAttribute { name: "itemFade"; value: 0.4 }
                    PathAttribute { name: "itemZ"; value: 0 }
                    PathQuad { x: carousel.width / 2; y: 96; controlX: carousel.width / 4; controlY: 90 }
                    PathAttribute { name: "itemScale"; value: 1.0 }
                    PathAttribute { name: "itemFade"; value: 1.0 }
                    PathAttribute { name: "itemZ"; value: 10 }
                    PathQuad { x: carousel.width; y: 120; controlX: carousel.width * 0.75; controlY: 90 }
                    PathAttribute { name: "itemScale"; value: 0.55 }
                    PathAttribute { name: "itemFade"; value: 0.4 }
                    PathAttribute { name: "itemZ"; value: 0 }
                }
                delegate: Rectangle {
                    width: 110
                    height: 150
                    radius: 14
                    color: Dil.hsla(index / 12, 0.55, 0.42, 1)
                    border.width: PathView.isCurrentItem ? 3 : 0
                    border.color: "#f0c040"
                    scale: PathView.itemScale
                    opacity: PathView.itemFade
                    z: PathView.itemZ
                    Text {
                        x: 14
                        y: 12
                        text: "{index + 1}"
                        color: "#ffffff"
                        font.pixelSize: 30
                    }
                    onClicked: carousel.currentIndex = index
                }
            }

            Text {
                text: "card {carousel.currentIndex + 1} of {carousel.count}, sorted by {root.sortKey}"
                color: "#e8e8ee"
                font.pixelSize: 14
            }

            HorizontalHeaderView {
                id: cityHeader
                height: 34
                clip: true
                syncView: cityTable
                delegate: Rectangle {
                    property string arrow: root.sortKey == display ? (root.sortUp ? " ^" : " v") : ""
                    implicitHeight: 34
                    color: root.sortKey == display ? "#4a3f7a" : "#2a2a34"
                    Text {
                        x: 8
                        y: 8
                        text: "{display}{arrow}"
                        color: "#e8e8ee"
                        font.pixelSize: 14
                    }
                    onClicked: {
                        if (root.sortKey == display) {
                            root.sortUp = !root.sortUp
                        } else {
                            root.sortKey = display
                            root.sortUp = true
                        }
                    }
                }
            }

            TableView {
                id: cityTable
                stretch: 1
                clip: true
                columnSpacing: 1
                rowSpacing: 1
                model: citySorted
                columns: ["name", "country", "people"]
                columnWidthProvider: cityColumn
                delegate: Rectangle {
                    implicitHeight: 32
                    color: row % 2 == 0 ? "#24242e" : "#1c1c24"
                    Text {
                        x: 8
                        y: 7
                        text: display
                        color: column == 2 ? "#9ad0a0" : "#e8e8ee"
                        font.pixelSize: 14
                    }
                }
            }

            // What the carousel and the table hold, for the device check.
            Timer {
                interval: 250
                repeat: true
                running: root.page == 10
                onTriggered: native {
                    int col = -1, row = -1;
                    cityTable.cell_at_position(1.0f, 1.0f, col, row);
                    dil::Item* first = cityTable.item_at_cell(0, row < 0 ? 0 : row);
                    std::string name;
                    if (first && first->child_list() && !first->child_list()->empty())
                        if (auto* t = dynamic_cast<dil::Text*>(first->child_list()->front()))
                            name = t->text;
                    app::stage5_counted(carousel.current_index(), (int)(carousel.offset() * 100.0f),
                                        carousel.live_count(), cityTable.live_count(),
                                        cityTable.pooled_count(), row, self.sortKey().c_str(),
                                        self.sortUp(), name.c_str());
                }
            }
        }''')
d.save()

h = Patch('src/contacts.h')
h.rep(r'''void views_counted(int live, int pooled, int labels, int top_dp, const char* section);''', r'''void views_counted(int live, int pooled, int labels, int top_dp, const char* section);

// v9 stage 5: what the stage 5 page holds, logged under "dilstage5" four times a
// second while it shows: the carousel's current card, its offset in hundredths
// of a card and its copies; the table's live and pooled cells, the row at its
// top, its order and that row's first cell.
void stage5_counted(int current, int offset100, int cards, int cells, int pooled, int top_row,
                    const char* key, bool up, const char* first);''')
h.save()

c = Patch('src/contacts.cpp')
c.rep(r'''void views_counted(int live, int pooled, int labels, int top_dp, const char* section)
{''', r'''void stage5_counted(int current, int offset100, int cards, int cells, int pooled, int top_row,
                    const char* key, bool up, const char* first)
{
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "dilstage5",
                        "current %d offset %d cards %d cells %d pooled %d top %d key %s up %d first %s",
                        current, offset100, cards, cells, pooled, top_row, key, up ? 1 : 0, first);
#else
    (void)current;
    (void)offset100;
    (void)cards;
    (void)cells;
    (void)pooled;
    (void)top_row;
    (void)key;
    (void)up;
    (void)first;
#endif
}

void views_counted(int live, int pooled, int labels, int top_dp, const char* section)
{''')
c.save()
print('ok')
