// The app's own classes for qry_async.qry: a row, and a model with the calls
// `into model` needs (the shape dil::VecModel<Row> has), counting what was done
// to it so a test can tell a merge from a wholesale replace.
#pragma once

#include <stdint.h>

#include <string>
#include <utility>
#include <vector>

namespace app {

struct Note
{
    int64_t     id = 0;
    std::string title;
    int64_t     stars = 0;
};

// A row with a getter and a setter, for `key` read through a getter.
class NoteCls
{
public:
    void set_id(int64_t v) { id_ = v; }
    void set_title(const std::string& v) { title_ = v; }
    int64_t            id() const { return id_; }
    const std::string& title() const { return title_; }

private:
    int64_t     id_ = 0;
    std::string title_;
};

template <class Row>
struct CountingModel
{
    std::vector<Row> rows;

    // What was done to it since the last reset().
    int assigns = 0, sets = 0, inserts = 0, removes = 0, moves = 0;

    void reset() { assigns = sets = inserts = removes = moves = 0; }

    // fill_model()
    void assign(std::vector<Row>&& v)
    {
        rows = std::move(v);
        ++assigns;
    }

    // merge_model()
    int  count() const { return (int)rows.size(); }
    Row& row(int i) { return rows[(size_t)i]; }
    void set(int i, const Row& r)
    {
        rows[(size_t)i] = r;
        ++sets;
    }
    void insert(int at, const Row& r)
    {
        rows.insert(rows.begin() + at, r);
        ++inserts;
    }
    void remove(int at, int n)
    {
        rows.erase(rows.begin() + at, rows.begin() + at + n);
        ++removes;
    }
    void move(int from, int to)
    {
        Row r = rows[(size_t)from];
        rows.erase(rows.begin() + from);
        rows.insert(rows.begin() + to, r);
        ++moves;
    }
};

CountingModel<Note>&    notes();
CountingModel<NoteCls>& notes_cls();

} // namespace app
