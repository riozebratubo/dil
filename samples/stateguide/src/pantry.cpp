#include "pantry.h"

#include "dil/runtime/dil_after.h"

#include <chrono>
#include <string>
#include <thread>
#include <vector>

namespace app::pantry {

namespace {

dil::VecModel<ui::Grocery> g_rows;
int                        g_next_id = 1;
bool                       g_started = false;

// What the snackbar's Undo puts back: the row and where it was.
ui::Grocery g_removed;
int         g_removed_at = -1;

int index_of(int id)
{
    const std::vector<ui::Grocery>& r = g_rows.rows();
    for (size_t i = 0; i < r.size(); ++i)
        if (r[i].id == id)
            return (int)i;
    return -1;
}

// Everything the screens read besides the rows, in one place: called after
// every change, so no function can forget a count.
void publish()
{
    int left = 0;
    for (const ui::Grocery& g : g_rows.rows())
        if (!g.done)
            ++left;
    ui::Pantry::set_count(g_rows.count());
    ui::Pantry::set_left(left);
}

void changed(int id)
{
    publish();
    ui::Pantry::itemChanged(id);
}

} // namespace

void start()
{
    if (g_started)
        return;
    g_started = true;
    add("Coffee beans", 2);
    add("Oat milk", 1);
    add("Rice", 3);
}

// The preview does not run main.cpp: whichever asks first -- main.cpp on the
// device, the first page that binds the rows or calls Pantry.start() in the
// preview -- starts the pantry.
dil::Model<ui::Grocery>* rows()
{
    start();
    return &g_rows;
}

int add(const std::string& name, int qty)
{
    ui::Grocery g;
    g.id      = g_next_id++;
    g.name    = name;
    g.qty     = qty;
    g.done    = false;
    g.pending = false;
    g_rows.append(g);
    changed(g.id);
    return g.id;
}

void save(int id, const std::string& name, int qty)
{
    const int i = index_of(id);
    if (i < 0)
        return;
    ui::Grocery* g = g_rows.edit(i);
    g->name = name;
    g->qty  = qty;
    // Only what reads `name` or `qty` in that row's delegate is recomputed.
    g_rows.changed(i, i, ui::Grocery::F_name | ui::Grocery::F_qty);
    changed(id);
}

// The optimistic update: the row flips now and says it is pending; a fake
// server answers 600 ms later. A failure (Pantry.failSync, a switch on the
// lists page) puts the old value back and says so.
void toggle(int id)
{
    const int i = index_of(id);
    if (i < 0)
        return;
    ui::Grocery* g    = g_rows.edit(i);
    const bool   was  = g->done;
    g->done           = !was;
    g->pending        = true;
    g_rows.changed(i, i, ui::Grocery::F_done | ui::Grocery::F_pending);
    changed(id);

    const bool fail = ui::Pantry::failSync();
    dil::after(600, [id, was, fail] {
        const int j = index_of(id);   // the row may have moved, or gone
        if (j < 0)
            return;
        ui::Grocery* h = g_rows.edit(j);
        if (fail)
            h->done = was;            // roll back
        h->pending = false;
        g_rows.changed(j, j, ui::Grocery::F_done | ui::Grocery::F_pending);
        changed(id);
        if (fail)
            ui::Pantry::toast("Could not save \"" + h->name + "\": put back");
    });
}

void remove(int id)
{
    const int i = index_of(id);
    if (i < 0)
        return;
    g_removed    = g_rows.rows()[(size_t)i];
    g_removed_at = i;
    g_rows.remove(i);
    changed(id);
    ui::Pantry::set_canRestore(true);
}

void restore_last_removed()
{
    if (g_removed_at < 0)
        return;
    g_rows.insert(g_removed_at, g_removed);
    g_removed_at = -1;
    ui::Pantry::set_canRestore(false);
    changed(g_removed.id);
}

std::string name_of(int id)
{
    const int i = index_of(id);
    return i < 0 ? std::string() : g_rows.rows()[(size_t)i].name;
}

int qty_of(int id)
{
    const int i = index_of(id);
    return i < 0 ? 0 : g_rows.rows()[(size_t)i].qty;
}

bool done_of(int id)
{
    const int i = index_of(id);
    return i >= 0 && g_rows.rows()[(size_t)i].done;
}

bool exists(int id) { return index_of(id) >= 0; }

// A thread of the app's own. It builds plain values and touches nothing
// shared; dil::post() carries them to the frame thread, where the model and
// the global may be written.
void import_slowly(int n)
{
    if (ui::Pantry::importing())
        return;
    ui::Pantry::set_importing(true);
    std::thread([n] {
        std::vector<std::string> names;
        for (int k = 0; k < n; ++k)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));   // "slow work"
            names.push_back("Imported " + std::to_string(k + 1));
        }
        dil::post([names] {
            for (const std::string& s : names)
                add(s, 1);
            ui::Pantry::set_importing(false);
            ui::Pantry::toast(std::to_string(names.size()) + " items imported");
        });
    }).detach();
}

} // namespace app::pantry
