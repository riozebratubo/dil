"""v9 stage 5, slice A runtime: dil::SortFilter<Row>, a model's rows sorted and
filtered without touching them, following the source's notices one by one."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

m = Patch('dil/runtime/dil_model.h')
m.rep(r'''#include <stdint.h>

#include <vector>''', r'''#include <stdint.h>

#include <algorithm>
#include <vector>''')
m.rep(r'''//-----------------------------------------------------------------------------
// Models DIL makes itself
//-----------------------------------------------------------------------------''', r'''//-----------------------------------------------------------------------------
// A model sorted and filtered (v9 stage 5)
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
    using Compare = int (*)(const Row& a, const Row& b, int key);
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

    void set_sort(int key, bool ascending)
    {
        if (key == key_ && ascending == asc_)
            return;
        key_ = key;
        asc_ = ascending;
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
        // Both lists are in the same order: walk them together.
        size_t i = 0, j = 0;
        int    at = 0;
        std::vector<int> now;
        now.reserve(next.size());
        while (i < map_.size() || j < next.size())
        {
            if (j < next.size() && (i >= map_.size() || (map_[i] != next[j] && before(next[j], map_[i]))))
            {
                // Came in.
                map_.insert(map_.begin() + (long)i, next[j]);
                this->inserted(at, at);
                ++i;
                ++j;
                ++at;
            }
            else if (i < map_.size() && (j >= next.size() || map_[i] != next[j]))
            {
                // Went.
                map_.erase(map_.begin() + (long)i);
                this->removed(at, at);
            }
            else
            {
                ++i;
                ++j;
                ++at;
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
        const int k = last - first + 1;
        for (size_t i = map_.size(); i-- > 0;)
            if (map_[i] >= first && map_[i] <= last)
            {
                map_.erase(map_.begin() + (long)i);
                this->removed((int)i, (int)i);
            }
        for (int& s : map_)
            if (s > last)
                s -= k;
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
        for (int s = first; s <= last; ++s)
        {
            int       at   = -1;
            for (size_t i = 0; i < map_.size(); ++i)
                if (map_[i] == s)
                    at = (int)i;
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
            const int c = cmp_(src_->row(a), src_->row(b), key_);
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
    Keep             keep_ = nullptr;
    void*            ctx_  = nullptr;
    int              key_  = -1;
    bool             asc_  = true;
    std::vector<int> map_;
};

//-----------------------------------------------------------------------------
// Models DIL makes itself
//-----------------------------------------------------------------------------''')
m.save()
print('ok')
