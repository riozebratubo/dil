// DIL models: rows a repeated block or a view is made from.
//
// A model is a count and a way to read row i. What makes it a model rather
// than an array is that it says when it changes -- rows inserted, removed,
// moved or changed, or everything replaced -- so what was built from it can
// follow the change instead of starting again.
//
// `dil::Model<Row>` is what app code implements for data it owns: dilc
// generates `Row` from a DIL `struct`, with one flag per field, so a change
// can say which fields it touched and only the bindings reading those are
// recomputed:
//
//     class Book : public dil::Model<ui::Contact>
//     {
//     public:
//         int count() const override { return (int)rows.size(); }
//         const ui::Contact& row(int i) const override { return rows[(size_t)i]; }
//         std::vector<ui::Contact> rows;
//     };
//
//     book.rows.insert(book.rows.begin() + 2, c);
//     book.inserted(2, 2);                          // rows 2..2, inclusive
//     book.rows[3].name = "Ada";
//     book.changed(3, 3, ui::Contact::F_name);
//     screen.set_contacts(&book);
//
// Notices come after the change, with inclusive ranges. `moved(first,
// last, to)` takes rows first..last to index `to`, as ListModel.move()
// does: `to` is where the first of them is once they have moved.
//
// Nothing here rebuilds anything when told. A listener -- dil::ModelQueue,
// which is what generated code uses -- writes the notice down and asks for a
// frame, and the frame applies what was written at a point where no handler
// is running. So a delegate's own button can remove its row: the delegate
// goes away after its handler has returned.
//
// The notices are the non-template part and live in dil_model.cpp; the rest is
// templates, instantiated by the generated code that names a row type. A
// screen with no model links none of it.
#pragma once

#include <string>
#include <stdint.h>

#include <algorithm>
#include <vector>
#include <climits>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

namespace dil {

struct Wake;   // dil.h

class ModelBase;

// What hears a model change. Called after the model has changed, so a
// listener that reads rows reads the new ones.
class ModelListener
{
public:
    virtual void model_inserted(int first, int last) = 0;
    virtual void model_removed(int first, int last) = 0;
    virtual void model_moved(int first, int last, int to) = 0;
    virtual void model_changed(int first, int last, uint64_t fields) = 0;
    virtual void model_reset() = 0;

    // The model is being destroyed: it has no rows from now on, and no longer
    // knows this listener.
    virtual void model_gone(ModelBase* m) = 0;

protected:
    ~ModelListener() = default;
};

// Every field of a row, for a change that does not say.
constexpr uint64_t kAllFields = ~0ull;

class ModelBase
{
public:
    ModelBase() = default;
    ModelBase(const ModelBase&) = delete;
    ModelBase& operator=(const ModelBase&) = delete;
    virtual ~ModelBase();

    virtual int count() const = 0;

    // Bumped by every notice. What reads a model outside a delegate -- its
    // count in a binding -- compares this once a frame.
    uint32_t revision() const { return revision_; }

    void listen(ModelListener* l);
    void unlisten(ModelListener* l);

    // After the change, with inclusive ranges. A range that is empty (last <
    // first) says nothing.
    void inserted(int first, int last);
    void removed(int first, int last);
    void moved(int first, int last, int to);
    void changed(int first, int last, uint64_t fields = kAllFields);
    void reset();

private:
    // Each listener told, from a copy of the list: a listener may make others
    // stop or start listening from its notice (see dil_model.cpp).
    template <class F>
    void tell(F f);

    std::vector<ModelListener*> listeners_;
    uint32_t                    revision_ = 0;
};

template <class Row>
class Model : public ModelBase
{
public:
    // i is in [0, count()). Generated code checks before it asks.
    virtual const Row& row(int i) const = 0;
};

// Row i, or a default row when there is no model or no row i: what a delegate
// reads in the moment between a model shrinking and the frame that removes
// the delegate.
template <class Row>
const Row& row_at(const Model<Row>* m, int i)
{
    if (m && i >= 0 && i < m->count())
        return m->row(i);
    static const Row fallback{};
    return fallback;
}

template <class Row>
int count_of(const Model<Row>* m)
{
    return m ? m->count() : 0;
}

// A model's rows as one field of each, as text: a ComboBox's textRole and
// valueRole over a ListModel (dilc picks the field; see project_text() for
// a list in dil_builtins.h).
template <class Row, class Text>
std::vector<std::string> project_text(const Model<Row>* m, Text text)
{
    std::vector<std::string> out;
    const int n = count_of(m);
    out.reserve((size_t)n);
    for (int i = 0; i < n; ++i)
        out.push_back(text(m->row(i)));
    return out;
}

// Source rows first..last removed from a map of source rows: the positions
// they held go to `gone`, ascending, and the rest close up and renumber.
inline void drop_rows(std::vector<int>& map, int first, int last, std::vector<int>& gone)
{
    const int k = last - first + 1;
    size_t    w = 0;
    for (size_t i = 0; i < map.size(); ++i)
    {
        if (map[i] >= first && map[i] <= last)
            gone.push_back((int)i);
        else
            map[w++] = map[i] > last ? map[i] - k : map[i];
    }
    map.resize(w);
}

// `map` made into `next`, each step told to `m`'s listeners as it is taken.
// A row in both keeps its copy, wherever it went. The rows already in order
// with each other -- the longest run of them, as next orders them -- stay
// where they are; only the others move (review 2026-11-02g: every row out of
// place moved, with a linear search and a notice each, so one row going from
// the front to the back of a sorted list moved all the rest, O(n^2)).
//
//   1. the rows that left, one notice each, the last first (as before: a
//      GroupModel's changed() reports each where it was);
//   2. each row that is not staying, to the end (from the back, so the
//      indexes before it hold still);
//   3. in next's order: a staying row is next already, a moving one comes
//      back from the end, a new one is inserted.
//
// Before any of it (review 2026-12-11 A1): the rows both lists begin and end
// with are left out, so a change at one place -- a row appended, a run gone --
// is one notice and no map of every row; and a change that would take more
// steps than a listener keeps apart (kReconcileMost: dil::ModelQueue folds a
// longer run into a reset anyway) is said as one reset, where each step moved
// the rest of the list (most rows of a sorted list given new keys: n steps of
// n). True when it was said as a reset.
constexpr size_t kReconcileMost = 4096;

inline bool reconcile_rows(ModelBase& m, std::vector<int>& map, const std::vector<int>& next)
{
    // What both begin with, and end with.
    size_t head = 0;
    while (head < map.size() && head < next.size() && map[head] == next[head])
        ++head;
    size_t tail = 0;
    while (tail < map.size() - head && tail < next.size() - head &&
           map[map.size() - 1 - tail] == next[next.size() - 1 - tail])
        ++tail;
    const size_t old_n = map.size() - head - tail;    // what is between, in each
    const size_t new_n = next.size() - head - tail;
    if (old_n == 0 && new_n == 0)
        return false;
    const int off = (int)head;
    if (old_n == 0)
    {
        map.insert(map.begin() + (long)head, next.begin() + (long)head, next.begin() + (long)(head + new_n));
        m.inserted(off, off + (int)new_n - 1);
        return false;
    }
    if (new_n == 0)
    {
        // One notice each, the last first, as step 1 below says them (a
        // GroupModel's rows are told each where it was).
        map.erase(map.begin() + (long)head, map.begin() + (long)(head + old_n));
        for (size_t r = old_n; r-- > 0;)
            m.removed(off + (int)r, off + (int)r);
        return false;
    }

    const int* const nx = next.data() + head;         // next's middle
    std::unordered_map<int, int> at_next;   // source row -> where next's middle has it
    at_next.reserve(new_n);
    for (size_t j = 0; j < new_n; ++j)
        at_next.emplace(nx[j], (int)j);

    // The middle's rows that stay in the list, and where each one that left was.
    std::vector<int> mid, gone;
    mid.reserve(old_n);
    for (size_t i = 0; i < old_n; ++i)
    {
        const int v = map[head + i];
        if (at_next.count(v))
            mid.push_back(v);
        else
            gone.push_back((int)i);
    }

    // Which rows stay: a longest increasing run of their places in next.
    const size_t n = mid.size();
    std::vector<char> stays(n, 0);
    size_t            staying = 0;
    {
        std::vector<int> tail_at, prev(n, -1);   // patience sorting
        for (size_t i = 0; i < n; ++i)
        {
            const int key = at_next[mid[i]];
            size_t lo = 0, hi = tail_at.size();
            while (lo < hi)
            {
                const size_t at = (lo + hi) / 2;
                if (at_next[mid[(size_t)tail_at[at]]] < key)
                    lo = at + 1;
                else
                    hi = at;
            }
            prev[i] = lo > 0 ? tail_at[lo - 1] : -1;
            if (lo == tail_at.size())
                tail_at.push_back((int)i);
            else
                tail_at[lo] = (int)i;
        }
        for (int i = tail_at.empty() ? -1 : tail_at.back(); i >= 0; i = prev[(size_t)i])
        {
            stays[(size_t)i] = 1;
            ++staying;
        }
    }

    // Too many steps to be worth taking one by one: the new order, at once.
    if (gone.size() + 2 * (n - staying) + (new_n - n) > kReconcileMost)
    {
        map.assign(next.begin(), next.end());
        m.reset();
        return true;
    }

    // 1. Gone, the last first: the list closes up once, and each notice is
    // true when it is sent, since only rows after it have gone yet.
    map.erase(map.begin() + (long)head, map.begin() + (long)(head + old_n));
    map.insert(map.begin() + (long)head, mid.begin(), mid.end());
    for (size_t r = gone.size(); r-- > 0;)
        m.removed(off + gone[r], off + gone[r]);

    // From here on `mid` is the middle, and `map` follows it step by step:
    // a listener may read the model from its notice.
    auto take = [&](size_t i) {
        mid.erase(mid.begin() + (long)i);
        map.erase(map.begin() + (long)(head + i));
    };
    auto put = [&](size_t i, int v) {
        mid.insert(mid.begin() + (long)i, v);
        map.insert(map.begin() + (long)(head + i), v);
    };

    // 2. The others to the end, from the back.
    size_t movers = 0;
    for (size_t i = n; i-- > 0;)
        if (!stays[i])
        {
            const int v = mid[i];
            take(i);
            put(n - 1, v);
            ++movers;
            if (i + 1 != n)
                m.moved(off + (int)i, off + (int)i, off + (int)n - 1);
        }

    // 3. In next's order. mid[0, j) is next's middle [0, j); then come the
    // staying rows not reached yet, in order, then the movers not placed yet.
    for (size_t j = 0; j < new_n; ++j)
    {
        if (j < mid.size() && mid[j] == nx[j])
            continue;
        size_t k = mid.size();
        for (size_t t = mid.size(); movers > 0 && t-- > j;)
            if (mid[t] == nx[j])
            {
                k = t;
                break;
            }
        if (k < mid.size())
        {
            take(k);
            put(j, nx[j]);
            m.moved(off + (int)k, off + (int)k, off + (int)j);
            --movers;
        }
        else
        {
            put(j, nx[j]);
            m.inserted(off + (int)j, off + (int)j);
        }
    }
    return false;
}

// Three-way comparison, for the compare functions dilc writes for a
// SortFilterModel's rows.
template <class T>
int cmp3(const T& a, const T& b)
{
    return a < b ? -1 : (b < a ? 1 : 0);
}

// A model a component holds, as the pointer a model<T> value is. The
// pointer is not const because a model<T> property's is not: generated code
// only ever reads through it.
template <class Row>
Model<Row>* model_ptr(const Model<Row>& m)
{
    return const_cast<Model<Row>*>(&m);
}

//-----------------------------------------------------------------------------
// A model sorted and filtered
//-----------------------------------------------------------------------------
//
// What `SortFilterModel { model: m; sortBy: "age"; filter: adults }` is: the
// rows of another model, in an order of their own and without the ones the
// filter leaves out, as a model of its own. The source is never changed.
//
// It follows the source's notices one by one, so a view over it keeps its
// copies: a row inserted in the source is inserted where it sorts, a row that
// changed moves if its key did and comes or goes if the filter says so. A new
// sort order starts the rows again; a new filter -- or what the filter reads
// changing -- only adds and removes.
//
// The key is a number the generated compare function understands: which field
// to compare by, -1 for the source's own order. Ties keep the source's order.
template <class Row>
class SortFilter final : public Model<Row>, public ModelListener
{
public:
    // How string keys compare: null is code point order; dil::str_collate is
    // the active language's (sortLocaleAware).
    using StrCmp  = int (*)(const std::string& a, const std::string& b);
    using Compare = int (*)(const Row& a, const Row& b, int key, StrCmp str);
    using Keep    = bool (*)(void* ctx, const Row& row);

    SortFilter() = default;
    ~SortFilter() override
    {
        if (src_)
            src_->unlisten(this);
    }

    void set_source(Model<Row>* m)
    {
        if (m == src_)
            return;
        if (src_)
            src_->unlisten(this);
        src_ = m;
        if (src_)
            src_->listen(this);
        start_again();
    }
    Model<Row>* source() const { return src_; }

    void set_compare(Compare c) { cmp_ = c; }

    // `str` and `epoch` are sortLocaleAware's: the collation, and the language
    // version it was asked under -- a new language sorts the rows again.
    void set_sort(int key, bool ascending, StrCmp str = nullptr, uint32_t epoch = 0)
    {
        if (key == key_ && ascending == asc_ && str == str_ && epoch == epoch_)
            return;
        key_   = key;
        asc_   = ascending;
        str_   = str;
        epoch_ = epoch;
        start_again();
    }

    void set_filter(Keep keep, void* ctx)
    {
        keep_ = keep;
        ctx_  = ctx;
        refilter();
    }

    // What the filter reads changed: rows come and go, the rest stay put.
    void refilter()
    {
        std::vector<int> next;
        collect(next);
        // Both lists are in the same order: walk them together. Rows that come
        // or go side by side do so in one step and one notice, so a search
        // that drops most rows costs a move of the rest per run, not per row.
        size_t i = 0, j = 0;
        // next[j] is a row that comes in before map_[i].
        auto comes = [&](size_t m, size_t n) {
            return n < next.size() && (m >= map_.size() || (map_[m] != next[n] && before(next[n], map_[m])));
        };
        // map_[i] is a row that goes: it is not next[j], and sorts before it.
        auto goes = [&](size_t m, size_t n) { return m < map_.size() && (n >= next.size() || map_[m] != next[n]); };
        while (i < map_.size() || j < next.size())
        {
            if (comes(i, j))
            {
                size_t e = j + 1;
                while (comes(i, e))
                    ++e;
                map_.insert(map_.begin() + (long)i, next.begin() + (long)j, next.begin() + (long)e);
                this->inserted((int)i, (int)(i + (e - j)) - 1);
                i += e - j;
                j = e;
            }
            else if (goes(i, j))
            {
                size_t e = i + 1;
                while (e < map_.size() && !comes(e, j) && goes(e, j))
                    ++e;
                map_.erase(map_.begin() + (long)i, map_.begin() + (long)e);
                this->removed((int)i, (int)e - 1);
            }
            else
            {
                ++i;
                ++j;
            }
        }
    }

    int count() const override { return (int)map_.size(); }
    const Row& row(int i) const override { return src_->row(map_[(size_t)i]); }

    int map_to_source(int i) const
    {
        return i >= 0 && (size_t)i < map_.size() ? map_[(size_t)i] : -1;
    }

    int map_from_source(int s) const
    {
        for (size_t i = 0; i < map_.size(); ++i)
            if (map_[i] == s)
                return (int)i;
        return -1;
    }

    // ---- ModelListener ------------------------------------------------------

    void model_inserted(int first, int last) override
    {
        const int k = last - first + 1;
        for (int& s : map_)
            if (s >= first)
                s += k;
        // Many at once: sorted among themselves and merged in, one pass, where
        // each took a search and moved the rows after it -- and past what a
        // listener keeps apart, said as one reset (review 2026-12-11 A2).
        if (k > 64)
        {
            std::vector<int> fresh;
            for (int s = first; s <= last; ++s)
                if (keeps(s))
                    fresh.push_back(s);
            if (fresh.empty())
                return;
            const auto lt = [this](int x, int y) { return before(x, y); };
            std::stable_sort(fresh.begin(), fresh.end(), lt);
            std::vector<int> next(map_.size() + fresh.size());
            std::merge(map_.begin(), map_.end(), fresh.begin(), fresh.end(), next.begin(), lt);
            reconcile_rows(*this, map_, next);
            return;
        }
        for (int s = first; s <= last; ++s)
            if (keeps(s))
            {
                const int at = place(s);
                map_.insert(map_.begin() + at, s);
                this->inserted(at, at);
            }
    }

    void model_removed(int first, int last) override
    {
        std::vector<int> gone;
        drop_rows(map_, first, last, gone);
        // The last first, rows that were side by side as one notice: a model
        // cleared under a filter was a notice a row (review 2026-12-11 A3).
        for (size_t j = gone.size(); j > 0;)
        {
            size_t b = j - 1;
            while (b > 0 && gone[b - 1] == gone[b] - 1)
                --b;
            this->removed(gone[b], gone[j - 1]);
            j = b;
        }
    }

    void model_moved(int first, int last, int to) override
    {
        const int k = last - first + 1;
        for (int& s : map_)
        {
            if (s >= first && s <= last)
                s = to + (s - first);
            else
            {
                if (s > last)
                    s -= k;
                if (s >= to)
                    s += k;
            }
        }
        // Sorted by a key, the order stands, but ties follow the source; in
        // the source's own order, everything follows it.
        start_again_if_unsorted();
    }

    void model_changed(int first, int last, uint64_t fields) override
    {
        if (last > first)
        {
            // Several rows: placing them one at a time binary-searched the
            // rows later in the range by their new keys while they still sat
            // where their old ones put them, and a row could come to rest out
            // of order for good. The whole order again instead, reached by
            // moves, so the copies stay.
            std::vector<int> next;
            collect(next);
            if (reconcile_rows(*this, map_, next))
                return;   // said as a reset: every row is read again
            // The changed rows where they are now, side by side as one notice.
            for (size_t i = 0; i < map_.size();)
            {
                if (map_[i] < first || map_[i] > last)
                {
                    ++i;
                    continue;
                }
                size_t e = i + 1;
                while (e < map_.size() && map_[e] >= first && map_[e] <= last)
                    ++e;
                this->changed((int)i, (int)e - 1, fields);
                i = e;
            }
            return;
        }
        for (int s = first; s <= last; ++s)
        {
            int       at   = -1;
            for (size_t i = 0; i < map_.size(); ++i)
                if (map_[i] == s)
                {
                    at = (int)i;
                    break;
                }
            const bool keep = keeps(s);
            if (at < 0 && keep)
            {
                const int to = place(s);
                map_.insert(map_.begin() + to, s);
                this->inserted(to, to);
            }
            else if (at >= 0 && !keep)
            {
                map_.erase(map_.begin() + at);
                this->removed(at, at);
            }
            else if (at >= 0)
            {
                // Its key may have changed: where it sorts now.
                map_.erase(map_.begin() + at);
                const int to = place(s);
                map_.insert(map_.begin() + to, s);
                if (to != at)
                    this->moved(at, at, to);
                this->changed(to, to, fields);
            }
        }
    }

    void model_reset() override { start_again(); }

    void model_gone(ModelBase*) override
    {
        src_ = nullptr;
        start_again();
    }

private:
    bool keeps(int s) const { return !keep_ || keep_(ctx_, src_->row(s)); }

    // Source row a goes before source row b.
    bool before(int a, int b) const
    {
        if (key_ >= 0 && cmp_)
        {
            const int c = cmp_(src_->row(a), src_->row(b), key_, str_);
            if (c != 0)
                return asc_ ? c < 0 : c > 0;
        }
        return a < b;
    }

    int place(int s) const
    {
        const auto it = std::lower_bound(map_.begin(), map_.end(), s,
                                         [this](int x, int y) { return before(x, y); });
        return (int)(it - map_.begin());
    }

    void collect(std::vector<int>& out) const
    {
        out.clear();
        const int n = src_ ? src_->count() : 0;
        for (int s = 0; s < n; ++s)
            if (keeps(s))
                out.push_back(s);
        std::stable_sort(out.begin(), out.end(), [this](int x, int y) { return before(x, y); });
    }

    void start_again()
    {
        collect(map_);
        this->reset();
    }

    void start_again_if_unsorted()
    {
        std::vector<int> next;
        collect(next);
        if (next != map_)
        {
            map_ = next;
            this->reset();
        }
    }

    Model<Row>*      src_  = nullptr;
    Compare          cmp_  = nullptr;
    StrCmp           str_  = nullptr;
    uint32_t         epoch_ = 0;
    Keep             keep_ = nullptr;
    void*            ctx_  = nullptr;
    int              key_  = -1;
    bool             asc_  = true;
    std::vector<int> map_;
};

//-----------------------------------------------------------------------------
// A model in groups
//-----------------------------------------------------------------------------

// What addGroups, removeGroups and setGroups do to the groups they name.
enum class GroupsHow
{
    Add,
    Remove,
    Set,
};

// One change a group heard, as DelegateModelGroup.changed() reports it:
// `count` rows at `index` of the group, removed or inserted.
struct GroupChange
{
    int index = 0;
    int count = 0;
};
inline bool operator==(const GroupChange& a, const GroupChange& b) { return a.index == b.index && a.count == b.count; }
inline bool operator!=(const GroupChange& a, const GroupChange& b) { return !(a == b); }
// What a DelegateModelGroup's get(i) gives: an item object,
// typed -- its row as `model`, the names of the groups it is in, whether it is
// a row of the DelegateModel's own (unresolved), and for each group whether it
// is in it and where. dilc names the fields; in_group(b) and index_in(b) are
// what `inSelected` and `selectedIndex` read.
template <class Row>
struct DelegateItem
{
    Row                      model{};
    std::vector<std::string> groups;
    bool                     is_unresolved = false;
    uint32_t                 bits          = 0;
    int                      index[32]     = {};

    bool in_group(int b) const { return b >= 0 && b < 32 && ((bits >> b) & 1u); }
    int  index_in(int b) const { return b >= 0 && b < 32 ? index[b] : -1; }
};
template <class Row>
inline bool operator==(const DelegateItem<Row>& a, const DelegateItem<Row>& b)
{
    return a.bits == b.bits && a.is_unresolved == b.is_unresolved && a.groups == b.groups &&
           a.model == b.model;
}
template <class Row>
inline bool operator!=(const DelegateItem<Row>& a, const DelegateItem<Row>& b)
{
    return !(a == b);
}


//
// What DelegateModel with `groups` is. Each row is in some of up to 32
// groups, one bit each: `items`, bit 0, holds every row; the rest are the
// DelegateModelGroups written (and persistedItems), and a row joins those whose
// `includeByDefault` is set when it arrives. As a model it is the rows of one
// group -- `filterOnGroup`.
//
// The rows are kept in one order, which every group's rows follow: the source's
// to begin with, and what a group's move() makes of it. Beside
// the source's rows it can hold rows of its own, which a group's insert() puts
// there and resolve() swaps for one of the source's: unresolved items. A
// row is named inside by its key: the source row for one of those, and
// -(k + 1) for the kth of its own.
template <class Row>
class GroupModel final : public Model<Row>, public ModelListener
{
public:
    GroupModel() = default;
    ~GroupModel() override
    {
        if (src_)
            src_->unlisten(this);
    }

    void set_source(Model<Row>* m)
    {
        if (m == src_)
            return;
        if (src_)
            src_->unlisten(this);
        src_ = m;
        if (src_)
            src_->listen(this);
        restart();
    }

    // The groups a row arriving joins, besides `items`.
    void set_defaults(uint32_t bits) { defaults_ = bits; }

    void set_filter_group(int g)
    {
        if (g < 0 || g > 31)
            g = 0;
        if (g == group_)
            return;
        group_ = g;
        rebuild();
    }
    int filter_group() const { return group_; }

    // A group's onChanged: told, after each change, what each
    // group in `watched` lost and gained.
    void (*on_changed)(void* ctx, int group, const std::vector<GroupChange>& removed,
                       const std::vector<GroupChange>& inserted) = nullptr;
    void*    changed_ctx = nullptr;
    uint32_t watched     = 0;

    // ---- by source row -----------------------------------------------------

    bool in(int src, int g) const
    {
        return src >= 0 && (size_t)src < bits_.size() && g >= 0 && g < 32 && ((bits_[(size_t)src] >> g) & 1u);
    }

    void set_in(int src, int g, bool on)
    {
        if (src < 0 || (size_t)src >= bits_.size())
            return;
        set_key_in(src, g, on);
        flush();
    }

    // Where a source row is among group g's rows (-1 when not in it).
    int index_in(int src, int g) const { return key_index(src, g); }

    // ---- by group position ---------------------------------------------------

    // How many rows group g has.
    int group_count(int g) const
    {
        int n = 0;
        for (int k : order_)
            n += key_in(k, g) ? 1 : 0;
        return n;
    }

    // The source row that is group g's ith, or -1 (also for a row of its own).
    int source_in(int g, int i) const
    {
        const int k = key_at(g, i);
        return k >= 0 ? k : -1;
    }

    // Group g's ith row, or a default row when it has none.
    const Row& group_row(int g, int i) const { return row_of(key_at(g, i)); }

    // The groups group g's ith row is in, as bits; whether it is one of its own.
    uint32_t groups_at(int g, int i) const { return key_bits(key_at(g, i)); }
    bool unresolved_at(int g, int i) const
    {
        const int k = key_at(g, i);
        return k != kNone && k < 0;
    }
    // Where group g's ith row is in group h (-1 when not in it).
    int index_at_in(int g, int i, int h) const { return key_index(key_at(g, i), h); }

    // Rows of group g, n of them from its `at`th, joining, leaving or being put
    // in exactly the groups `mask` names. Nobody leaves `items`.
    void change_groups(int g, int at, int n, uint32_t mask, GroupsHow how)
    {
        if (g < 0 || g > 31 || n <= 0 || at < 0)
            return;
        // Group g's rows at..at+n, with where each is in the order: one walk.
        // (key_at() per row walked the order once a row: addGroups over every
        // row of 20k was 0.3 s, of 100k ten.)
        std::vector<std::pair<size_t, int>> keys;
        {
            int seen = 0;
            for (size_t p = 0; p < order_.size() && seen < at + n; ++p)
                if (key_in(order_[p], g) && seen++ >= at)
                    keys.push_back({ p, order_[p] });
        }
        // Each group's rows before the one being changed, counted from where
        // the last one left off: the keys come in the order's order, so each
        // group's count moves forward only, and a change made to one row is
        // counted by the next. That count is where the row is in the group,
        // and where it goes in when it joins -- set_key_in's index.
        size_t cur_at[32] = {};
        int    cur_n[32]  = {};
        for (const auto& pk : keys)
            for (int b = 1; b < 32; ++b)
            {
                const int  k     = pk.second;
                const bool named = (mask >> b) & 1u;
                const bool now   = key_in(k, b);
                const bool on    = how == GroupsHow::Add ? (now || named)
                                 : how == GroupsHow::Remove ? (now && !named) : named;
                if (on == now)
                    continue;
                for (; cur_at[b] < pk.first; ++cur_at[b])
                    cur_n[b] += key_in(order_[cur_at[b]], b) ? 1 : 0;
                set_key_in(k, b, on, cur_n[b]);
            }
        flush();
    }

    // Removes rows of group g, from its `at`th, from that group.
    void remove_from(int g, int at, int n) { change_groups(g, at, n, 1u << g, GroupsHow::Remove); }

    // `n` of group g's rows from `from` go to where the group's `to`th is once
    // they are out -- DelegateModelGroup.move(). The one order every group
    // follows changes with them.
    void move(int g, int from, int to, int n = 1)
    {
        const int total = group_count(g);
        if (g < 0 || g > 31 || n <= 0 || from < 0 || from + n > total || to < 0 || to + n > total || to == from)
            return;
        // The rows that move, found and taken out in one walk each.
        std::vector<int> moving;
        {
            int seen = 0;
            for (int k : order_)
                if (key_in(k, g) && seen++ >= from && (int)moving.size() < n)
                    moving.push_back(k);
            const std::unordered_set<int> going(moving.begin(), moving.end());
            order_.erase(std::remove_if(order_.begin(), order_.end(), [&](int k) { return going.count(k) != 0; }),
                         order_.end());
        }
        // What follows them in the group once they are in: its `to`th row of
        // those left, or nothing when they go last.
        int    before = kNone, seen = 0;
        for (int k : order_)
            if (key_in(k, g) && seen++ == to)
            {
                before = k;
                break;
            }
        auto at = before == kNone ? order_.end() : std::find(order_.begin(), order_.end(), before);
        if (before == kNone)
        {
            // After the group's last row, not at the very end of the order.
            int last = kNone;
            for (int k : order_)
                if (key_in(k, g))
                    last = k;
            at = last == kNone ? order_.end() : std::find(order_.begin(), order_.end(), last) + 1;
        }
        order_.insert(at, moving.begin(), moving.end());
        if (watched & (1u << g))
        {
            pending_.push_back({ g, true, { from, n } });
            pending_.push_back({ g, false, { to, n } });
        }
        ++counts_rev_;
        refilter();
        flush();
    }

    // A row of its own at group g's `index` (insert(index, data, groups)),
    // in g, `items` and the groups `mask` names: unresolved, until resolve().
    void insert(int g, int index, const Row& row, uint32_t mask)
    {
        if (g < 0 || g > 31)
            return;
        extra_.push_back(row);
        extra_bits_.push_back(mask | (1u << g) | 1u);
        const int key = -(int)extra_.size();
        const int k   = key_at(g, index);
        auto      at  = k == kNone ? order_.end() : std::find(order_.begin(), order_.end(), k);
        order_.insert(at, key);
        joined(key);
        ++counts_rev_;
        refilter();
        flush();
    }

    // The unresolved row at group g's `from` gives way to the source's row at
    // group g's `to`: that row takes its place in the order, keeping its own
    // groups, and the row of its own is gone -- resolve().
    void resolve(int g, int from, int to)
    {
        const int u = key_at(g, from), r = key_at(g, to);
        if (u == kNone || u >= 0 || r == kNone || r < 0)
            return;
        left(u);
        left(r);
        const auto ri = std::find(order_.begin(), order_.end(), r);
        order_.erase(ri);
        *std::find(order_.begin(), order_.end(), u) = r;
        extra_bits_[(size_t)(-u - 1)] = 0;   // its slot stays, empty, so keys do not move
        joined(r);
        ++counts_rev_;
        refilter();
        flush();
    }

    int count() const override { return (int)map_.size(); }
    const Row& row(int i) const override { return row_of(map_[(size_t)i]); }

    int map_to_source(int i) const
    {
        return i >= 0 && (size_t)i < map_.size() && map_[(size_t)i] >= 0 ? map_[(size_t)i] : -1;
    }
    int map_from_source(int s) const { return index_of(s); }

    // ---- ModelListener ------------------------------------------------------

    void model_inserted(int first, int last) override
    {
        const int k = last - first + 1;
        bits_.insert(bits_.begin() + first, (size_t)k, defaults_ | 1u);
        for (int& key : order_)
            if (key >= first)
                key += k;
        for (int& key : map_)   // the rows shown are the same rows, renumbered
            if (key >= first)
                key += k;
        // Where the source has them: after the row before them in the order.
        auto at = order_.begin();
        if (first > 0)
        {
            const auto prev = std::find(order_.begin(), order_.end(), first - 1);
            if (prev != order_.end())
                at = prev + 1;
        }
        std::vector<int> fresh;
        for (int s = first; s <= last; ++s)
            fresh.push_back(s);
        order_.insert(at, fresh.begin(), fresh.end());
        for (int s = first; s <= last; ++s)
            joined(s);
        ++counts_rev_;
        refilter();
        flush();
    }

    void model_removed(int first, int last) override
    {
        for (int s = last; s >= first; --s)
            left(s);
        bits_.erase(bits_.begin() + first, bits_.begin() + last + 1);
        const int k = last - first + 1;
        order_.erase(std::remove_if(order_.begin(), order_.end(),
                                    [&](int key) { return key >= first && key <= last; }),
                     order_.end());
        for (int& key : order_)
            if (key > last)
                key -= k;
        // The rows shown, renumbered; a removed one keyed as no row is, so the
        // walk in refilter() finds it gone.
        for (int& key : map_)
            if (key >= first && key <= last)
                key = kGone;
            else if (key > last)
                key -= k;
        ++counts_rev_;
        refilter();
        flush();
    }

    void model_moved(int first, int last, int to) override
    {
        std::vector<uint32_t> part(bits_.begin() + first, bits_.begin() + last + 1);
        bits_.erase(bits_.begin() + first, bits_.begin() + last + 1);
        bits_.insert(bits_.begin() + to, part.begin(), part.end());
        // The source's own order again, its rows' own groups kept; rows of its
        // own keep their places after the source rows they followed.
        restart_order();
        rebuild();
    }

    void model_changed(int first, int last, uint64_t fields) override
    {
        if (last < first)
            return;
        // Where each changed row is shown, from one walk of the rows shown
        // (index_of() per row walked them once a row), told in the source's order.
        std::vector<int> at((size_t)(last - first + 1), -1);
        for (size_t i = 0; i < map_.size(); ++i)
            if (map_[i] >= first && map_[i] <= last)
                at[(size_t)(map_[i] - first)] = (int)i;
        for (int i : at)
            if (i >= 0)
                this->changed(i, i, fields);
    }

    void model_reset() override { restart(); }

    void model_gone(ModelBase*) override
    {
        src_ = nullptr;
        bits_.clear();
        restart_order();
        rebuild();
    }

    // Group g's ith row as an item object; `names` is the groups' names by
    // bit (null where a bit names none), which `groups` lists.
    DelegateItem<Row> item_info(int g, int i, const char* const* names) const
    {
        DelegateItem<Row> it;
        const int k = key_at(g, i);
        it.model         = row_of(k);
        it.bits          = key_bits(k);
        it.is_unresolved = k != kNone && k < 0;
        // Where it is in each group: one walk of the order counting every
        // group's rows before it (key_index() a group walked it 32 times).
        int before[32] = {};
        for (int x : order_)
        {
            if (x == k)
                break;
            uint32_t xb = key_bits(x);
            for (int b = 0; xb; ++b, xb >>= 1)
                before[b] += (int)(xb & 1u);
        }
        for (int b = 0; b < 32; ++b)
        {
            it.index[b] = ((it.bits >> b) & 1u) ? before[b] : -1;
            if (((it.bits >> b) & 1u) && names && names[b])
                it.groups.push_back(names[b]);
        }
        return it;
    }

    // Moves when any membership changes, which a group's count follows.
    uint32_t groups_revision() const { return counts_rev_; }

private:
    static constexpr int kNone = INT32_MIN;

    bool key_in(int k, int g) const { return k != kNone && g >= 0 && g < 32 && ((key_bits(k) >> g) & 1u); }

    uint32_t key_bits(int k) const
    {
        if (k == kNone)
            return 0;
        if (k >= 0)
            return (size_t)k < bits_.size() ? bits_[(size_t)k] : 0;
        return (size_t)(-k - 1) < extra_bits_.size() ? extra_bits_[(size_t)(-k - 1)] : 0;
    }

    const Row& row_of(int k) const
    {
        if (k != kNone && k < 0 && (size_t)(-k - 1) < extra_.size())
            return extra_[(size_t)(-k - 1)];
        return row_at<Row>(src_, k == kNone ? -1 : k);
    }

    // Group g's ith row's key, or kNone.
    int key_at(int g, int i) const
    {
        if (g < 0 || g > 31 || i < 0)
            return kNone;
        int n = 0;
        for (int k : order_)
            if (key_in(k, g) && n++ == i)
                return k;
        return kNone;
    }

    int key_index(int key, int g) const
    {
        if (!key_in(key, g))
            return -1;
        int n = 0;
        for (int k : order_)
        {
            if (k == key)
                return n;
            n += key_in(k, g) ? 1 : 0;
        }
        return -1;
    }

    // `rows_before`: how many of g's rows come before k in the order, when the
    // caller knows (-1: counted here). It is k's index in g while k is in it,
    // and the index k takes when it joins.
    void set_key_in(int k, int g, bool on, int rows_before = -1)
    {
        if (k == kNone || g <= 0 || g > 31 || key_in(k, g) == on)
            return;
        const bool told = (watched & (1u << g)) != 0 || g == group_;
        if (told && rows_before < 0)
            rows_before = members_before(k, g);
        uint32_t& b = k >= 0 ? bits_[(size_t)k] : extra_bits_[(size_t)(-k - 1)];
        b = on ? (b | (1u << g)) : (b & ~(1u << g));
        ++counts_rev_;
        if (!told)
            return;   // only a group's count sees it: groups_revision() moved
        if (watched & (1u << g))
            pending_.push_back({ g, !on, { rows_before, 1 } });
        if (g != group_)
            return;
        if (on)
        {
            map_.insert(map_.begin() + rows_before, k);
            this->inserted(rows_before, rows_before);
        }
        else
        {
            map_.erase(map_.begin() + rows_before);
            this->removed(rows_before, rows_before);
        }
    }

    // How many of group g's rows are before key k in the order (k itself, in
    // the group or not, not counted).
    int members_before(int k, int g) const
    {
        int n = 0;
        for (int x : order_)
        {
            if (x == k)
                return n;
            n += key_in(x, g) ? 1 : 0;
        }
        return n;
    }

    // A row arrived in, or is about to leave, every group it is in: what the
    // groups being watched hear.
    void joined(int k)
    {
        for (int g = 0; g < 32; ++g)
            if ((watched & (1u << g)) && key_in(k, g))
                pending_.push_back({ g, false, { key_index(k, g), 1 } });
    }
    void left(int k)
    {
        for (int g = 0; g < 32; ++g)
            if ((watched & (1u << g)) && key_in(k, g))
                pending_.push_back({ g, true, { key_index(k, g), 1 } });
    }

    // The filter group's rows again after the order or a row of its own
    // changed: said as a reset when they differ.
    // The filter group's rows again, said as removals and inserts where they
    // are rather than a reset: first the rows that left, last
    // first, then the rows that joined, first first. Both lists are in order_'s
    // order, so the rows that stay keep theirs. A row the old list keys as
    // kGone was removed from the source.
    static constexpr int kGone = INT_MIN;

    void refilter()
    {
        std::vector<int> now;
        for (int k : order_)
            if (key_in(k, group_))
                now.push_back(k);
        if (now == map_)
            return;
        // The rows that stay need not stay in their order: after move() they
        // do not, and inserting each row not where it should be made copies of
        // rows already there (3 rows, items.move(0, 2): 5 rows).
        reconcile_rows(*this, map_, now);
    }

    void restart_order()
    {
        std::vector<int> keep;
        for (int k : order_)
            if (k < 0 && key_bits(k))
                keep.push_back(k);
        order_.clear();
        for (size_t s = 0; s < bits_.size(); ++s)
            order_.push_back((int)s);
        order_.insert(order_.end(), keep.begin(), keep.end());
    }

    void restart()
    {
        bits_.assign((size_t)(src_ ? src_->count() : 0), defaults_ | 1u);
        restart_order();
        rebuild();
    }

    // Says what the groups being watched heard, one call each.
    void flush()
    {
        if (pending_.empty())
            return;
        std::vector<Pending> todo;
        todo.swap(pending_);
        if (!on_changed)
            return;
        for (int g = 0; g < 32; ++g)
        {
            std::vector<GroupChange> rm, in;
            for (const Pending& p : todo)
                if (p.group == g)
                    (p.removed ? rm : in).push_back(p.change);
            if (!rm.empty() || !in.empty())
                on_changed(changed_ctx, g, rm, in);
        }
    }

    int index_of(int src) const
    {
        for (size_t i = 0; i < map_.size(); ++i)
            if (map_[i] == src)
                return (int)i;
        return -1;
    }

    void rebuild()
    {
        map_.clear();
        for (int k : order_)
            if (key_in(k, group_))
                map_.push_back(k);
        ++counts_rev_;
        this->reset();
    }

    struct Pending
    {
        int         group;
        bool        removed;
        GroupChange change;
    };

    Model<Row>*           src_      = nullptr;
    std::vector<uint32_t> bits_;        // per source row
    std::vector<Row>      extra_;       // rows of its own
    std::vector<uint32_t> extra_bits_;  // ...and their groups; 0 for one resolved
    std::vector<int>      order_;       // every row's key, in the one order
    std::vector<int>      map_;         // the filter group's, in that order
    std::vector<Pending>  pending_;
    uint32_t              defaults_ = 0;
    int                   group_    = 0;
    uint32_t              counts_rev_ = 0;
};


//-----------------------------------------------------------------------------
// Models DIL makes itself
//-----------------------------------------------------------------------------

// Rows in a vector this model owns, changed only through it, so every change
// is announced: a ListModel that a handler changes, and what app code can
// use instead of writing a Model of its own.
template <class Row>
class VecModel : public Model<Row>
{
public:
    VecModel() = default;
    explicit VecModel(std::vector<Row> rows) : rows_(static_cast<std::vector<Row>&&>(rows)) {}

    int count() const override { return (int)rows_.size(); }
    const Row& row(int i) const override { return rows_[(size_t)i]; }

    const std::vector<Row>& rows() const { return rows_; }

    void append(const Row& r)
    {
        rows_.push_back(r);
        this->inserted(count() - 1, count() - 1);
    }

    // At `at`, clamped to the ends.
    void insert(int at, const Row& r)
    {
        at = at < 0 ? 0 : (at > count() ? count() : at);
        rows_.insert(rows_.begin() + at, r);
        this->inserted(at, at);
    }

    // Several rows at `at` (clamped to the ends), as one notice: the rows
    // after them move once, not once for each row put in.
    void insert_many(int at, std::vector<Row> rows)
    {
        if (rows.empty())
            return;
        at            = at < 0 ? 0 : (at > count() ? count() : at);
        const int n   = (int)rows.size();
        rows_.insert(rows_.begin() + at, std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
        this->inserted(at, at + n - 1);
    }

    // `n` rows from `at`; what is out of range is left alone.
    void remove(int at, int n = 1)
    {
        if (at < 0 || n <= 0 || at >= count())
            return;
        if (at + n > count())
            n = count() - at;
        rows_.erase(rows_.begin() + at, rows_.begin() + at + n);
        this->removed(at, at + n - 1);
    }

    // `n` rows from `from` to `to`, where the first of them ends up.
    void move(int from, int to, int n = 1)
    {
        if (n <= 0 || from < 0 || to < 0 || from + n > count() || to + n > count() || from == to)
            return;
        std::vector<Row> part(rows_.begin() + from, rows_.begin() + from + n);
        rows_.erase(rows_.begin() + from, rows_.begin() + from + n);
        rows_.insert(rows_.begin() + to, part.begin(), part.end());
        this->moved(from, from + n - 1, to);
    }

    // Row i replaced; `fields` says which fields may differ.
    void set(int i, const Row& r, uint64_t fields = kAllFields)
    {
        if (i < 0 || i >= count())
            return;
        rows_[(size_t)i] = r;
        this->changed(i, i, fields);
    }

    // Row i to change in place; call changed() once it has.
    Row* edit(int i)
    {
        return (i >= 0 && i < count()) ? &rows_[(size_t)i] : nullptr;
    }

    void clear()
    {
        if (rows_.empty())
            return;
        const int n = count();
        rows_.clear();
        this->removed(0, n - 1);
    }

    // Everything replaced at once.
    void assign(std::vector<Row> rows)
    {
        rows_ = static_cast<std::vector<Row>&&>(rows);
        this->reset();
    }

private:
    std::vector<Row> rows_;
};

// std::vector<bool> hands out no references, so a bool row is read into a
// member first. Models of bool are rare enough for that to be fine.
template <>
class VecModel<bool> : public Model<bool>
{
public:
    VecModel() = default;
    explicit VecModel(std::vector<bool> rows) : rows_(static_cast<std::vector<bool>&&>(rows)) {}

    int count() const override { return (int)rows_.size(); }
    const bool& row(int i) const override
    {
        last_ = rows_[(size_t)i];
        return last_;
    }
    const std::vector<bool>& rows() const { return rows_; }

    void append(bool r)
    {
        rows_.push_back(r);
        inserted(count() - 1, count() - 1);
    }
    void insert(int at, bool r)
    {
        at = at < 0 ? 0 : (at > count() ? count() : at);
        rows_.insert(rows_.begin() + at, r);
        inserted(at, at);
    }
    void remove(int at, int n = 1)
    {
        if (at < 0 || n <= 0 || at >= count())
            return;
        if (at + n > count())
            n = count() - at;
        rows_.erase(rows_.begin() + at, rows_.begin() + at + n);
        removed(at, at + n - 1);
    }
    void set(int i, bool r, uint64_t fields = kAllFields)
    {
        if (i < 0 || i >= count())
            return;
        rows_[(size_t)i] = r;
        changed(i, i, fields);
    }
    void clear()
    {
        if (rows_.empty())
            return;
        const int n = count();
        rows_.clear();
        removed(0, n - 1);
    }
    void assign(std::vector<bool> rows)
    {
        rows_ = static_cast<std::vector<bool>&&>(rows);
        reset();
    }

private:
    std::vector<bool> rows_;
    mutable bool      last_ = false;
};

// Rows compiled into the binary: a ListModel nothing ever changes. It
// never announces anything, because nothing can change it.
template <class Row>
class ArrayModel : public Model<Row>
{
public:
    ArrayModel() = default;
    ArrayModel(const Row* rows, int n) : rows_(rows), n_(n) {}

    // Set once, before anything reads it: a component points its ListModel at
    // rows that are only built the first time they are asked for.
    void point_at(const Row* rows, int n)
    {
        rows_ = rows;
        n_    = n;
    }

    int count() const override { return n_; }
    const Row& row(int i) const override { return rows_[i]; }

private:
    const Row* rows_ = nullptr;
    int        n_    = 0;
};

// A component's `list<T>` property, as a model. Generated code changes the
// vector itself and says what it did, which is how `xs.append(v)` becomes one
// new delegate rather than a new set of them.
template <class Row>
class ListRef : public Model<Row>
{
public:
    explicit ListRef(const std::vector<Row>* v) : v_(v) {}

    int count() const override { return (int)v_->size(); }
    const Row& row(int i) const override { return (*v_)[(size_t)i]; }

private:
    const std::vector<Row>* v_;
};

template <>
class ListRef<bool> : public Model<bool>
{
public:
    explicit ListRef(const std::vector<bool>* v) : v_(v) {}

    int count() const override { return (int)v_->size(); }
    const bool& row(int i) const override
    {
        last_ = (*v_)[(size_t)i];
        return last_;
    }

private:
    const std::vector<bool>* v_;
    mutable bool             last_ = false;
};

//-----------------------------------------------------------------------------
// Following a model
//-----------------------------------------------------------------------------

// One change, as a queue keeps it until the frame applies it.
struct ModelOp
{
    enum Kind : uint8_t { Insert, Remove, Move, Change, Reset };

    Kind     kind   = Reset;
    int      first  = 0;
    int      last   = -1;
    int      to     = 0;
    uint64_t fields = 0;
};

// What a repeated block or a view listens to its model through. It writes
// each notice down, asks for a frame, and hands the list over when the frame
// is ready for it. Following a different model -- or a model going away --
// is written down as a reset.
//
// A long run of notices is folded into one reset: past a point, starting
// again is cheaper than replaying each one. A run of changes only is folded
// into one change over all their rows instead: nothing moved, so a view keeps
// its selection and current row.
class ModelQueue final : public ModelListener
{
public:
    ModelQueue() = default;
    explicit ModelQueue(Wake* holder) : wake(holder) {}
    ModelQueue(const ModelQueue&) = delete;
    ModelQueue& operator=(const ModelQueue&) = delete;
    ~ModelQueue();

    // Follows `m`, which may be null. A model other than the one followed so
    // far queues a reset and says so; the same one does nothing.
    bool follow(ModelBase* m);
    ModelBase* model() const { return model_; }

    bool pending() const { return !ops_.empty(); }

    // Its holder's (dil::Wake): a notice marks it, so a component at rest
    // reads the queue in its next recompute. Set by the generated constructor.
    Wake* wake = nullptr;

    // Hands over what was queued and empties the queue. Valid until the next
    // notice.
    const std::vector<ModelOp>& ops() const { return ops_; }
    void                        clear() { ops_.clear(); }

    // For tests and the inspector: notices folded into a reset.
    unsigned folded() const { return folded_; }

    void model_inserted(int first, int last) override;
    void model_removed(int first, int last) override;
    void model_moved(int first, int last, int to) override;
    void model_changed(int first, int last, uint64_t fields) override;
    void model_reset() override;
    void model_gone(ModelBase* m) override;

private:
    void push(const ModelOp& op);
    static bool merge(ModelOp& into, const ModelOp& op);

    ModelBase*           model_ = nullptr;
    std::vector<ModelOp> ops_;
    unsigned             folded_ = 0;
};

// What a copy of a repeated block is after a queued change: where each old
// copy went, for generated code that holds its copies in a vector. Applies
// `op` to `v` -- a vector of pointers -- creating with `make(index)` and
// destroying with `drop(p)`. Returns false when the op does not fit the
// vector, which means the notices were wrong and the caller should reset.
template <class T, class Make, class Drop>
bool apply_op(std::vector<T*>& v, const ModelOp& op, Make make, Drop drop)
{
    const int n = (int)v.size();
    switch (op.kind)
    {
    case ModelOp::Insert:
    {
        if (op.first < 0 || op.first > n || op.last < op.first)
            return false;
        const int k = op.last - op.first + 1;
        v.insert(v.begin() + op.first, (size_t)k, nullptr);
        for (int i = 0; i < k; ++i)
            v[(size_t)(op.first + i)] = make(op.first + i);
        return true;
    }
    case ModelOp::Remove:
    {
        if (op.first < 0 || op.last >= n || op.last < op.first)
            return false;
        for (int i = op.first; i <= op.last; ++i)
            drop(v[(size_t)i]);
        v.erase(v.begin() + op.first, v.begin() + op.last + 1);
        return true;
    }
    case ModelOp::Move:
    {
        const int k = op.last - op.first + 1;
        if (op.first < 0 || op.last >= n || k <= 0 || op.to < 0 || op.to + k > n)
            return false;
        std::vector<T*> part(v.begin() + op.first, v.begin() + op.last + 1);
        v.erase(v.begin() + op.first, v.begin() + op.last + 1);
        v.insert(v.begin() + op.to, part.begin(), part.end());
        return true;
    }
    default:
        return true;
    }
}

} // namespace dil
