#pragma once

// The address book ui/main_screen.dil's models page shows: app data in a
// dil::Model that app code owns and changes, announcing each change.
//
// Its own header because generated code names it -- the screen's `native { }`
// block includes this, and `bind "app::contacts()"` hands the model over --
// and the preview compiles contacts.cpp through its harness, so the screen
// behaves the same on the desk as on the phone.

namespace ui {
struct Contact;
struct City;
}

namespace dil {
template <class Row>
class Model;
}

namespace app {

// The book, created on first use.
dil::Model<ui::Contact>* contacts();

// What the page's buttons ask for. Each changes the rows and says exactly what
// it did, so the screen adds, removes, moves or redraws only those rows.
void contacts_add();          // a new contact at the top
void contacts_remove();       // the second contact goes
void contacts_rename();       // the third contact's name changes
void contacts_rotate();       // the last contact moves to the top
void contacts_star(int row);  // a contact's star is toggled
void contacts_reset();        // back to the first five

// The notes page reports each change in how many notes its board
// holds -- what its label shows -- with what the NoteCard pool says it has made
// and destroyed, so a device check can compare the two without an inspector.
// Logcat tag "dilnotes"; nothing on the desktop.
void notes_counted(int shown, long made, long dropped, long allocated);

// 2,000 cities in 26 countries, sorted by country, for the views
// page; and what that page's list holds, logged under "dilviews" four times a
// second while it shows: copies live and pooled, section labels, where the
// content is, and the label held at the top.
dil::Model<ui::City>* cities();
void views_counted(int live, int pooled, int labels, int top_dp, const char* section);

// What the page of carousels and tables holds, logged under "dilstage5" four
// times a
// second while it shows: the carousel's current card, its offset in hundredths
// of a card and its copies; the table's live and pooled cells, the row at its
// top, its order and that row's first cell.
void stage5_counted(int current, int offset100, int cards, int cells, int pooled, int top_row,
                    const char* key, bool up, const char* first);

// 10,000 contacts sorted by name, for the scale page. Inserting puts
// a new contact right after `row`, where it sorts; removing takes `row` away;
// a stress step does one or the other in turn, sometimes three rows at once.
// What the page's list holds is logged under "dilscale" four times a second
// while it shows, with the native heap and how many changes were made.
dil::Model<ui::Contact>* scale_contacts();
void scale_insert(int row);
void scale_remove(int row);
void scale_step(int row);
void scale_counted(int live, int pooled, int dying, int labels, int rows, int top_px, bool stress);

} // namespace app
