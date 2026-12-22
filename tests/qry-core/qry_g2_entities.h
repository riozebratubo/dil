// The app's own classes for qry_g2.qry: a row, and a model
// with the calls `into model` needs.
#pragma once

#include <stdint.h>

#include <string>
#include <utility>
#include <vector>

namespace app {

struct Note
{
    int64_t     id = 0;
    int64_t     owner = 0;
    std::string title;
    int64_t     stars = 0;
    bool        pinned = false;
    std::string created;
};

// The shape dil::VecModel<Row> has, as far as `into model` uses it.
struct NoteModel
{
    std::vector<Note> rows;
    int               resets = 0;

    // fill_model()
    void assign(std::vector<Note>&& v)
    {
        rows = std::move(v);
        ++resets;
    }
    // merge_model()
    int   count() const { return (int)rows.size(); }
    Note& row(int i) { return rows[(size_t)i]; }
    void  insert(int at, const Note& r) { rows.insert(rows.begin() + at, r); }
    void  remove(int at, int n) { rows.erase(rows.begin() + at, rows.begin() + at + n); }
    void  set(int at, const Note& r) { rows[(size_t)at] = r; }
    void move(int from, int to)
    {
        Note r = rows[(size_t)from];
        rows.erase(rows.begin() + from);
        rows.insert(rows.begin() + to, r);
    }
};

NoteModel& same_owner();

} // namespace app
