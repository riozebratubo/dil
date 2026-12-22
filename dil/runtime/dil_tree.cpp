// DIL - trees, and the rows a TreeView shows of one. See dil_tree.h.

#include "dil/runtime/dil_tree.h"

#include <algorithm>
#include <iterator>

namespace dil {

//-----------------------------------------------------------------------------
// TreeModelBase
//-----------------------------------------------------------------------------

TreeModelBase::~TreeModelBase()
{
    const std::vector<TreeListener*> ls = listeners_;
    listeners_.clear();
    for (TreeListener* l : ls)
        l->tree_gone();
}

void TreeModelBase::listen(TreeListener* l)
{
    if (l && std::find(listeners_.begin(), listeners_.end(), l) == listeners_.end())
        listeners_.push_back(l);
}

void TreeModelBase::unlisten(TreeListener* l)
{
    listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), l), listeners_.end());
}

void TreeModelBase::inserted(const TreePath& parent, int first, int last)
{
    if (last < first)
        return;
    ++revision_;
    for (TreeListener* l : std::vector<TreeListener*>(listeners_))
        l->tree_inserted(parent, first, last);
}

void TreeModelBase::removed(const TreePath& parent, int first, int last)
{
    if (last < first)
        return;
    ++revision_;
    for (TreeListener* l : std::vector<TreeListener*>(listeners_))
        l->tree_removed(parent, first, last);
}

void TreeModelBase::moved(const TreePath& from, int first, int last, const TreePath& to, int child)
{
    if (last < first)
        return;
    ++revision_;
    for (TreeListener* l : std::vector<TreeListener*>(listeners_))
        l->tree_moved(from, first, last, to, child);
}

void TreeModelBase::changed(const TreePath& node, uint64_t fields)
{
    if (fields == 0)
        return;
    ++revision_;
    for (TreeListener* l : std::vector<TreeListener*>(listeners_))
        l->tree_changed(node, fields);
}

void TreeModelBase::reset()
{
    ++revision_;
    for (TreeListener* l : std::vector<TreeListener*>(listeners_))
        l->tree_reset();
}

//-----------------------------------------------------------------------------
// TreeRowsBase
//-----------------------------------------------------------------------------

int TreeRowsBase::depth(int row) const
{
    return row >= 0 && row < rows_count() ? (int)(rows_[(size_t)row].path.size() - root_.size()) - 1 : -1;
}

bool TreeRowsBase::has_children(int row) const
{
    return src_ && row >= 0 && row < rows_count() && src_->child_count(rows_[(size_t)row].path) > 0;
}

bool TreeRowsBase::is_expanded(int row) const
{
    return row >= 0 && row < rows_count() && open_.count(rows_[(size_t)row].path) > 0;
}

const TreePath& TreeRowsBase::path_of(int row) const
{
    static const TreePath none;
    return row >= 0 && row < rows_count() ? rows_[(size_t)row].path : none;
}

// The rows are the tree depth first, children in order, so their paths are in
// lexicographic order -- a node before its children, a child before the next
// one -- and a path is found by a binary search rather than a walk over them.
// Every change keeps that order: inserting and removing renumber the siblings
// after them in step, and a move takes its rows out before the rest renumber.
int TreeRowsBase::row_of(const TreePath& path) const
{
    const auto it = std::lower_bound(rows_.begin(), rows_.end(), path,
                                     [](const Flat& f, const TreePath& p) { return f.path < p; });
    return it != rows_.end() && it->path == path ? (int)(it - rows_.begin()) : -1;
}

bool TreeRowsBase::under(const TreePath& p, const TreePath& parent)
{
    return p.size() > parent.size() && std::equal(parent.begin(), parent.end(), p.begin());
}

// In path order, parent+[first] starts the block and everything under
// parent+[last] comes before parent+[last + 1]. A walk over every row found it
// (review 2026-11-21d).
void TreeRowsBase::block_rows(const TreePath& parent, int first, int last, int& lo, int& hi) const
{
    TreePath a = parent, b = parent;
    a.push_back(first);
    b.push_back(last + 1);
    const auto less = [](const Flat& f, const TreePath& p) { return f.path < p; };
    lo = (int)(std::lower_bound(rows_.begin(), rows_.end(), a, less) - rows_.begin());
    hi = (int)(std::lower_bound(rows_.begin() + lo, rows_.end(), b, less) - rows_.begin());
}

// A node's children, and theirs where they are expanded, depth first.
void TreeRowsBase::visible_under(const TreePath& node, std::vector<Flat>& out) const
{
    if (!src_)
        return;
    const int n = src_->child_count(node);
    for (int i = 0; i < n; ++i)
    {
        // A copy: `out` grows below, and `node` may be one of its rows.
        TreePath path = node;
        path.push_back(i);
        Flat f;
        f.path = path;
        out.push_back(std::move(f));
        if (open_.count(path))
            visible_under(path, out);
    }
}

int TreeRowsBase::subtree_end(int row) const
{
    const size_t d = rows_[(size_t)row].path.size();
    int r = row + 1;
    while (r < rows_count() && rows_[(size_t)r].path.size() > d)
        ++r;
    return r;
}

void TreeRowsBase::attach(TreeModelBase* m)
{
    if (m != src_)
    {
        if (src_)
            src_->unlisten(this);
        src_ = m;
        if (src_)
            src_->listen(this);
        keyed_.clear();   // another tree: its keys are its own
        keep_keys();
    }
    rebuild();
}

void TreeRowsBase::rebuild()
{
    rows_.clear();
    visible_under(root_, rows_);
    rows_reset();
}

void TreeRowsBase::open_below(const TreePath& path, int levels, std::vector<TreePath>& opened)
{
    if (levels == 0 || !src_)
        return;
    const int n = src_->child_count(path);
    if (n == 0)
        return;
    if (open_.insert(path).second)
        opened.push_back(path);
    if (levels == 1)
        return;
    TreePath child = path;
    child.push_back(0);
    for (int i = 0; i < n; ++i)
    {
        child.back() = i;
        open_below(child, levels < 0 ? -1 : levels - 1, opened);
    }
}

void TreeRowsBase::show_opened(const TreePath& node, int lo, int hi, const std::vector<TreePath>& opened)
{
    std::vector<Flat> want;
    visible_under(node, want);
    // What shows already is a part of what should, in the same order (only
    // opening happened): the rest comes as runs between the rows that stay.
    struct Run { size_t from, to; };
    std::vector<Run> runs;
    const size_t     have = (size_t)(hi - lo);
    size_t           kept = 0;
    for (size_t k = 0; k < want.size();)
    {
        if (kept < have && rows_[(size_t)lo + kept].path == want[k].path)
        {
            ++kept;
            ++k;
            continue;
        }
        const size_t from = k;
        while (k < want.size() && !(kept < have && rows_[(size_t)lo + kept].path == want[k].path))
            ++k;
        runs.push_back({ from, k });
    }

    // A run is one splice of the rows below it, so many runs -- a tree opened a
    // level already, then all of it -- are one splice and a reset instead.
    const size_t kManyRuns = 64;
    if (runs.size() > kManyRuns)
    {
        rows_.erase(rows_.begin() + lo, rows_.begin() + hi);
        rows_.insert(rows_.begin() + lo, std::make_move_iterator(want.begin()), std::make_move_iterator(want.end()));
        rows_reset();
        return;
    }
    // Their `expanded` changed, said in runs of rows next to each other: for
    // rows that showed already, before the rows under them come (as a single
    // expand always said it); for rows that come with them, after.
    const auto say_changed = [this](std::vector<int>& rows) {
        std::sort(rows.begin(), rows.end());
        for (size_t i = 0; i < rows.size();)
        {
            size_t j = i + 1;
            while (j < rows.size() && rows[j] == rows[j - 1] + 1)
                ++j;
            rows_changed(rows[i], rows[j - 1], kAllFields);
            i = j;
        }
    };
    std::vector<int>      showed;
    std::vector<TreePath> came;
    for (const TreePath& p : opened)
    {
        const int r = row_of(p);
        if (r >= 0)
            showed.push_back(r);
        else
            came.push_back(p);
    }
    say_changed(showed);
    // Top to bottom: when run i is told, everything above it is as it ends up,
    // and what is below it as it was -- each notice true when it is sent.
    for (const Run& r : runs)
    {
        const int at = lo + (int)r.from;
        rows_.insert(rows_.begin() + at, std::make_move_iterator(want.begin() + (long)r.from),
                     std::make_move_iterator(want.begin() + (long)r.to));
        rows_inserted(at, at + (int)(r.to - r.from) - 1);
    }
    std::vector<int> later;
    for (const TreePath& p : came)
    {
        const int r = row_of(p);
        if (r >= 0)
            later.push_back(r);
    }
    say_changed(later);
}

// Opened as a whole: it was a splice of the rows below and a notice per node
// opened, so expanding a large tree moved the rows after it once for every
// node -- quadratic (review 2026-11-01b). Now the opening comes first and the
// rows follow in one pass.
void TreeRowsBase::expand_at(int row, int levels)
{
    if (row < 0 || row >= rows_count() || levels == 0 || !src_)
        return;
    const TreePath path = rows_[(size_t)row].path;
    std::vector<TreePath> opened;
    open_below(path, levels, opened);
    if (opened.empty())
        return;
    show_opened(path, row + 1, subtree_end(row), opened);
}

void TreeRowsBase::collapse_at(int row, bool recursively)
{
    if (row < 0 || row >= rows_count())
        return;
    const TreePath path = rows_[(size_t)row].path;
    // In path order everything under a node comes right after it: only that
    // stretch of what is open is looked at, not all of it (review 2026-11-22).
    if (recursively)
        for (auto it = open_.upper_bound(path); it != open_.end() && under(*it, path);)
            it = open_.erase(it);
    if (!open_.count(path))
        return;
    open_.erase(path);
    const int end = subtree_end(row);
    rows_changed(row, row, kAllFields);
    if (end > row + 1)
    {
        rows_.erase(rows_.begin() + row + 1, rows_.begin() + end);
        rows_removed(row + 1, end - 1);
    }
}

// Children first..last of `parent`, and every node after them in that list with
// their descendants, move along by `by`: in the rows and in what is expanded.
void TreeRowsBase::shift(const TreePath& parent, int from, int by)
{
    const size_t d = parent.size();
    auto moved = [&](TreePath& p) {
        if (p.size() > d && std::equal(parent.begin(), parent.end(), p.begin()) && p[d] >= from)
            p[d] += by;
    };
    for (Flat& f : rows_)
        moved(f.path);
    std::set<TreePath> open;
    for (TreePath p : open_)
    {
        moved(p);
        open.insert(p);
    }
    open_.swap(open);
    // The keys go with their nodes: a node that moves along keeps its own.
    if (!keyed_.empty())
    {
        std::map<TreePath, std::vector<std::string>> keyed;
        for (auto& kv : keyed_)
        {
            TreePath p = kv.first;
            moved(p);
            keyed.emplace(std::move(p), std::move(kv.second));
        }
        keyed_.swap(keyed);
    }
    moved(root_);
}

void TreeRowsBase::tree_inserted(const TreePath& parent, int first, int last)
{
    const int k = last - first + 1;
    shift(parent, first, k);
    const bool top   = parent == root_;
    const int  prow  = top ? -1 : row_of(parent);
    const bool shows = top || (prow >= 0 && open_.count(parent));
    if (!shows)
    {
        if (prow >= 0)
            rows_changed(prow, prow, kAllFields);   // it may have children now
        keep_keys();
        return;
    }
    // Where child `first` goes: after the previous child's rows, or right after
    // the parent.
    int at = prow + 1;
    if (first > 0)
    {
        TreePath prev = parent;
        prev.push_back(first - 1);
        const int r = row_of(prev);
        if (r >= 0)
            at = subtree_end(r);
    }
    std::vector<Flat> add;
    for (int i = first; i <= last; ++i)
    {
        Flat f;
        f.path = parent;
        f.path.push_back(i);
        add.push_back(f);
    }
    rows_.insert(rows_.begin() + at, add.begin(), add.end());
    rows_inserted(at, at + k - 1);
    if (prow >= 0 && src_ && src_->child_count(parent) == k)
        rows_changed(prow, prow, kAllFields);   // it had none before
    keep_keys();
}

void TreeRowsBase::tree_removed(const TreePath& parent, int first, int last)
{
    const int k = last - first + 1;
    const size_t d = parent.size();
    // The node the view is rooted at, or one above it, is among them: the view
    // goes back to the whole tree, as a rootIndex that names nothing does.
    const bool root_gone = root_.size() > d && std::equal(parent.begin(), parent.end(), root_.begin()) &&
                           root_[d] >= first && root_[d] <= last;
    // The rows of the removed children and everything under them.
    int lo = -1, hi = -1;
    {
        int a = 0, b = 0;
        block_rows(parent, first, last, a, b);
        if (b > a)
        {
            lo = a;
            hi = b - 1;
        }
    }
    for (auto it = open_.begin(); it != open_.end();)
    {
        const TreePath& p = *it;
        const bool gone = p.size() > d && std::equal(parent.begin(), parent.end(), p.begin()) && p[d] >= first &&
                          p[d] <= last;
        it = gone ? open_.erase(it) : std::next(it);
    }
    // Their keys too, before shift() moves the siblings after them onto their
    // paths (it keeps a path's first entry).
    for (auto it = keyed_.begin(); it != keyed_.end();)
    {
        const TreePath& p = it->first;
        const bool gone = p.size() > d && std::equal(parent.begin(), parent.end(), p.begin()) && p[d] >= first &&
                          p[d] <= last;
        it = gone ? keyed_.erase(it) : std::next(it);
    }
    if (root_gone)
    {
        root_.clear();
        shift(parent, last + 1, -k);
        rebuild();
        keep_keys();
        return;
    }
    if (lo >= 0)
        rows_.erase(rows_.begin() + lo, rows_.begin() + hi + 1);
    shift(parent, last + 1, -k);
    if (lo >= 0)
        rows_removed(lo, hi);
    const int prow = parent == root_ ? -1 : row_of(parent);
    if (prow >= 0)
        rows_changed(prow, prow, kAllFields);
    keep_keys();
}

void TreeRowsBase::tree_changed(const TreePath& node, uint64_t fields)
{
    // A node renamed may have a new key, and so may every open one under it:
    // kept under the old ones, an open folder renamed came back closed after
    // the next reset (review 2026-11-21d).
    rekey_under(node);
    const int r = row_of(node);
    if (r >= 0)
        rows_changed(r, r, fields);
}

void TreeRowsBase::tree_reset()
{
    // A tree that was replaced: what was open stays open where the same keys
    // lead, if there are keys. Then the keys again, by the new paths.
    if (key_of && !keyed_.empty())
    {
        reopen_by_keys();
        keyed_.clear();
        keep_keys();
    }
    rebuild();
}

void TreeRowsBase::tree_gone()
{
    src_ = nullptr;
    rows_.clear();
    rows_reset();
}

//-----------------------------------------------------------------------------
// Opening and closing from the view
//-----------------------------------------------------------------------------

void TreeRowsBase::expand_row(int row, int levels)
{
    const size_t was_open = open_.size();
    const int    was_rows = rows_count();
    if (row >= 0)
    {
        if (row >= rows_count())
            return;
        expand_at(row, levels);
    }
    else if (levels != 0 && src_)
    {
        // Every top-level node, and the rows of all of them in one pass.
        std::vector<TreePath> opened;
        for (int r = 0; r < rows_count(); r = subtree_end(r))
            open_below(rows_[(size_t)r].path, levels, opened);
        if (!opened.empty())
            show_opened(root_, 0, rows_count(), opened);
    }
    if (open_.size() == was_open && rows_count() == was_rows)
        return;
    keep_keys();
    if (events.expanded)
        events.expanded(events.ctx, row, levels);
}

void TreeRowsBase::collapse_row(int row, bool recursively)
{
    const size_t was_open = open_.size();
    if (row >= 0)
    {
        if (row >= rows_count())
            return;
        collapse_at(row, recursively);
    }
    else
    {
        for (int r = 0; r < rows_count(); r = subtree_end(r))
            collapse_at(r, recursively);
    }
    if (open_.size() == was_open)
        return;
    keep_keys();
    if (events.collapsed)
        events.collapsed(events.ctx, row, recursively);
}

void TreeRowsBase::expand_to(const TreePath& path)
{
    // Each node above it, outermost first, once it shows, is opened.
    for (size_t k = 1; k < path.size(); ++k)
    {
        const TreePath prefix(path.begin(), path.begin() + (long)k);
        const int      r = row_of(prefix);
        if (r < 0)
            return;   // not under the root, or a path that leads nowhere
        if (!is_expanded(r))
            expand_row(r, 1);
    }
}

void TreeRowsBase::set_root(const TreePath& path)
{
    if (path == root_)
        return;
    root_ = path;
    rebuild();
}

//-----------------------------------------------------------------------------
// expandKey
//-----------------------------------------------------------------------------

// A node's keys from the top: one for each node on the way to it.
std::vector<std::string> TreeRowsBase::keys_of(const TreePath& p) const
{
    std::vector<std::string> keys;
    TreePath                 at;
    for (int i : p)
    {
        at.push_back(i);
        keys.push_back(key_of ? key_of(at) : std::string());
    }
    return keys;
}

// What is open now, by keys: kept as it changes, since a tree that has been
// replaced has nothing left to ask. One walk of the two sorted sets: the keys
// of a node no longer open go, a node newly open is asked for its own, and the
// rest -- moved along by shift() -- are kept as they are.
void TreeRowsBase::keep_keys()
{
    if (!key_of)
        return;
    auto k = keyed_.begin();
    for (const TreePath& p : open_)
    {
        while (k != keyed_.end() && k->first < p)
            k = keyed_.erase(k);
        if (k != keyed_.end() && k->first == p)
            ++k;
        else
            k = std::next(keyed_.emplace_hint(k, p, keys_of(p)));
    }
    keyed_.erase(k, keyed_.end());
}

// The node's keys again, and those of every open node under it.
void TreeRowsBase::rekey_under(const TreePath& node)
{
    if (!key_of || keyed_.empty())
        return;
    for (auto k = keyed_.lower_bound(node); k != keyed_.end() && (k->first == node || under(k->first, node)); ++k)
        k->second = keys_of(k->first);
}

// A new tree: the nodes whose keys from the top were open are open again.
void TreeRowsBase::reopen_by_keys()
{
    std::set<std::vector<std::string>> open_keys;
    for (const auto& kv : keyed_)
        open_keys.insert(kv.second);
    std::set<std::vector<std::string>> prefixes;
    for (const std::vector<std::string>& k : open_keys)
        for (size_t n = 1; n <= k.size(); ++n)
            prefixes.insert(std::vector<std::string>(k.begin(), k.begin() + (long)n));

    std::set<TreePath> now;
    std::function<void(const TreePath&, const std::vector<std::string>&)> walk =
        [&](const TreePath& node, const std::vector<std::string>& keys) {
            const int n = src_ ? src_->child_count(node) : 0;
            for (int i = 0; i < n; ++i)
            {
                TreePath child = node;
                child.push_back(i);
                std::vector<std::string> ck = keys;
                ck.push_back(key_of(child));
                if (!prefixes.count(ck))
                    continue;
                if (open_keys.count(ck))
                    now.insert(child);
                walk(child, ck);
            }
        };
    walk(TreePath(), {});
    open_.swap(now);
}

//-----------------------------------------------------------------------------
// A node moved
//-----------------------------------------------------------------------------

void TreeRowsBase::tree_moved(const TreePath& from, int first, int last, const TreePath& to, int child)
{
    const int    k = last - first + 1;
    const size_t d = from.size();

    // Where each node goes: the moved ones to their new place, the others as the
    // block takes its places out of the old parent and into the new one.
    const auto moved_node = [&](const TreePath& p) {
        return p.size() > d && std::equal(from.begin(), from.end(), p.begin()) && p[d] >= first && p[d] <= last;
    };
    const auto take_out = [&](TreePath p) {
        if (p.size() > d && std::equal(from.begin(), from.end(), p.begin()) && p[d] > last)
            p[d] -= k;
        return p;
    };
    const TreePath dest    = take_out(to);
    const size_t   dd      = dest.size();
    const int      dest_at = (to == from && child > last) ? child - k : child;
    const auto     remap   = [&](const TreePath& p) {
        if (moved_node(p))
        {
            TreePath q = dest;
            q.push_back(dest_at + (p[d] - first));
            q.insert(q.end(), p.begin() + (long)d + 1, p.end());
            return q;
        }
        TreePath q = take_out(p);
        if (q.size() > dd && std::equal(dest.begin(), dest.end(), q.begin()) && q[dd] >= dest_at)
            q[dd] += k;
        return q;
    };

    // What is expanded goes where its nodes do, and so does the node the view is
    // rooted at, if it is one that moved or is under one.
    const TreePath     root = remap(root_);
    std::set<TreePath> open;
    for (const TreePath& p : open_)
        open.insert(remap(p));
    // The keys go with their nodes; the moved ones have a new parent, so the
    // keys from the top of each are asked again once the move is in.
    if (!keyed_.empty())
    {
        std::map<TreePath, std::vector<std::string>> keyed;
        for (auto& kv : keyed_)
            keyed.emplace(remap(kv.first), std::move(kv.second));
        keyed_.swap(keyed);
    }
    const auto rekey_block = [&]() {
        for (int i = 0; i < k; ++i)
        {
            TreePath p = dest;
            p.push_back(dest_at + i);
            rekey_under(p);
        }
    };

    if (moved_node(root_))
    {
        // The whole view moved with its root: only the paths change.
        for (Flat& f : rows_)
            f.path = remap(f.path);
        open_.swap(open);
        root_ = root;
        rekey_block();
        keep_keys();
        return;
    }

    // The block's rows go out of the rows; the rest are where they are now.
    int lo = -1, hi = -1;
    {
        int a = 0, b = 0;
        block_rows(from, first, last, a, b);
        if (b > a)
        {
            lo = a;
            hi = b - 1;
        }
    }
    if (lo >= 0)
    {
        rows_.erase(rows_.begin() + lo, rows_.begin() + hi + 1);
        rows_removed(lo, hi);
    }
    for (Flat& f : rows_)
        f.path = remap(f.path);
    open_.swap(open);
    root_ = root;

    // The old parent's row: it may have no children now.
    const TreePath old_parent = take_out(from);
    const int      frow       = old_parent == root_ ? -1 : row_of(old_parent);
    if (frow >= 0)
        rows_changed(frow, frow, kAllFields);

    // The block's rows, back under its new parent -- if that shows.
    const bool top   = dest == root_;
    const int  prow  = top ? -1 : row_of(dest);
    const bool shows = top || (prow >= 0 && open_.count(dest));
    if (shows && src_)
    {
        int at = prow + 1;
        if (dest_at > 0)
        {
            TreePath prev = dest;
            prev.push_back(dest_at - 1);
            const int r = row_of(prev);
            if (r >= 0)
                at = subtree_end(r);
        }
        std::vector<Flat> add;
        for (int i = 0; i < k; ++i)
        {
            TreePath p = dest;
            p.push_back(dest_at + i);
            Flat f;
            f.path = p;
            add.push_back(f);
            if (open_.count(p))
                visible_under(p, add);
        }
        rows_.insert(rows_.begin() + at, add.begin(), add.end());
        rows_inserted(at, at + (int)add.size() - 1);
    }
    if (prow >= 0)
        rows_changed(prow, prow, kAllFields);
    rekey_block();
    keep_keys();
}

} // namespace dil
