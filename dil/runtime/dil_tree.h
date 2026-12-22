// DIL - trees, and the rows a TreeView shows of one. Included by
// generated code that has a TreeView.
//
// A tree's node is named by its path: the child indexes that lead to it from
// the top, so {} is the top -- never shown -- {2} its third child and {2, 0}
// that one's first. App code implements dil::TreeModel<Row> for a tree it owns
// and says what changed, as a flat model does:
//
//     class Files : public dil::TreeModel<ui::File>
//     {
//         int child_count(const dil::TreePath& p) const override;
//         const ui::File& node(const dil::TreePath& p) const override;
//     };
//
//     files.inserted({ 2 }, 0, 1);   // node {2} has two new children, first
//
// A DIL list of a struct whose children are a list of itself -- `struct Node {
// name: string, children: list<Node> }` -- is a tree too, through ListTree.
//
// TreeRows is the tree as a TreeView shows it: the top level, and after each
// expanded node its children, depth first. It is a Model<Row>, so a table
// follows it as it follows any model, and it turns each notice from the tree
// into the rows it adds, removes or changes. Which nodes are expanded is the
// view's, not the tree's, and survives the tree being started again.
#pragma once

#include "dil/runtime/dil_model.h"

#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace dil {

using TreePath = std::vector<int>;

class TreeListener
{
public:
    virtual void tree_inserted(const TreePath& parent, int first, int last) = 0;
    virtual void tree_removed(const TreePath& parent, int first, int last) = 0;
    virtual void tree_moved(const TreePath& from, int first, int last, const TreePath& to, int child) = 0;
    virtual void tree_changed(const TreePath& node, uint64_t fields) = 0;
    virtual void tree_reset() = 0;
    virtual void tree_gone() = 0;

protected:
    ~TreeListener() = default;
};

class TreeModelBase
{
public:
    TreeModelBase() = default;
    TreeModelBase(const TreeModelBase&) = delete;
    TreeModelBase& operator=(const TreeModelBase&) = delete;
    virtual ~TreeModelBase();

    // How many children a node has; the top's are the first level.
    virtual int child_count(const TreePath& node) const = 0;

    void listen(TreeListener* l);
    void unlisten(TreeListener* l);

    // Bumped by every notice, as a flat model's is.
    uint32_t revision() const { return revision_; }

    // After the change, with inclusive ranges of children of `parent`.
    void inserted(const TreePath& parent, int first, int last);
    void removed(const TreePath& parent, int first, int last);
    void changed(const TreePath& node, uint64_t fields = kAllFields);
    void reset();

    // Children first..last of `from` went to be children of `to`, the first of
    // them at index `child` -- both as the tree was before it moved
    // moveRows says them (a block moved down inside one parent has `child` after
    // its own last). They keep what a view knew of them: expanded stays expanded,
    // and so do the nodes under them. Said after the change, like the rest.
    void moved(const TreePath& from, int first, int last, const TreePath& to, int child);

private:
    std::vector<TreeListener*> listeners_;
    uint32_t                   revision_ = 0;
};

template <class Row>
class TreeModel : public TreeModelBase
{
public:
    // A node that exists: generated code only asks for those.
    virtual const Row& node(const TreePath& path) const = 0;
};

// A DIL list of recursive structs as a tree. Anything that changes the list is
// a reset; which nodes a view has expanded outlives it.
template <class Row>
class ListTree final : public TreeModel<Row>
{
public:
    using Children = const std::vector<Row>& (*)(const Row& row);

    Children children = nullptr;

    void set(const std::vector<Row>* top)
    {
        top_ = top;
        this->reset();
    }

    int child_count(const TreePath& p) const override
    {
        const std::vector<Row>* v = list_of(p);
        return v ? (int)v->size() : 0;
    }

    const Row& node(const TreePath& p) const override
    {
        static const Row none{};
        if (p.empty() || !top_ || !children)
            return none;
        const std::vector<Row>* v = top_;
        for (size_t i = 0; i < p.size(); ++i)
        {
            if (p[i] < 0 || (size_t)p[i] >= v->size())
                return none;
            const Row& r = (*v)[(size_t)p[i]];
            if (i + 1 == p.size())
                return r;
            v = &children(r);
        }
        return none;
    }

private:
    // The list a node's children are in.
    const std::vector<Row>* list_of(const TreePath& p) const
    {
        if (!top_ || !children)
            return nullptr;
        const std::vector<Row>* v = top_;
        for (int i : p)
        {
            if (i < 0 || (size_t)i >= v->size())
                return nullptr;
            v = &children((*v)[(size_t)i]);
        }
        return v;
    }

    const std::vector<Row>* top_ = nullptr;
};

// What a TreeView's expanded and collapsed are: said by the rows when a node
// opens or closes through the view's methods or keys. `ctx` is the view.
struct TreeEvents
{
    void* ctx = nullptr;
    void (*expanded)(void* ctx, int row, int depth)         = nullptr;
    void (*collapsed)(void* ctx, int row, bool recursively) = nullptr;
};

// The non-template half of TreeRows: which rows show which nodes, and which
// nodes are expanded. Defined in dil_tree.cpp.
class TreeRowsBase : public TreeListener
{
public:
    int  rows_count() const { return (int)rows_.size(); }
    int  depth(int row) const;            // 0 at the top level; -1 for no row
    bool has_children(int row) const;
    bool is_expanded(int row) const;

    // The row showing a node, or -1 when it does not show.
    int row_of(const TreePath& path) const;
    const TreePath& path_of(int row) const;

    // Opens a row's node, a level or `levels` of them below it (-1: all); row -1
    // is every top-level node. Says so to `events` when something opened.
    void expand_row(int row, int levels);
    void collapse_row(int row, bool recursively);

    // Opens every node above `path`, so the node shows (if it is under the root).
    void expand_to(const TreePath& path);

    // rootIndex: the nodes shown as the top level are the children of this
    // node. Empty, the default, is the whole tree. A node taken out from under it
    // puts the root back.
    void set_root(const TreePath& path);
    const TreePath& root() const { return root_; }

    // expanded and collapsed.
    TreeEvents events;

    // expandKey: what names a node apart from where it is, which lets what is
    // expanded outlive the tree being replaced (a sort, a refetch), for the
    // nodes whose keys from the top are the same. Empty is the node's position,
    // as without it. Set once, before the rows are used.
    std::function<std::string(const TreePath&)> key_of;

protected:
    struct Flat
    {
        TreePath path;
    };

    // What the derived class does with the rows: tells its own listeners.
    virtual void rows_inserted(int first, int last) = 0;
    virtual void rows_removed(int first, int last) = 0;
    virtual void rows_changed(int first, int last, uint64_t fields) = 0;
    virtual void rows_reset() = 0;

    void attach(TreeModelBase* m);
    void rebuild();
    void expand_at(int row, int levels);   // levels < 0: every level below
    void collapse_at(int row, bool recursively);

    // TreeListener
    void tree_inserted(const TreePath& parent, int first, int last) override;
    void tree_removed(const TreePath& parent, int first, int last) override;
    void tree_moved(const TreePath& from, int first, int last, const TreePath& to, int child) override;
    void tree_changed(const TreePath& node, uint64_t fields) override;
    void tree_reset() override;
    void tree_gone() override;

    TreeModelBase*      src_ = nullptr;
    std::vector<Flat>   rows_;
    std::set<TreePath>  open_;   // expanded nodes
    TreePath            root_;   // the node the top level is the children of

private:
    void visible_under(const TreePath& node, std::vector<Flat>& out) const;
    int  subtree_end(int row) const;   // the row after a row's visible descendants
    // Opens `path` and, `levels` deep (< 0: all), what is under it; the paths
    // it opened go to `opened`.
    void open_below(const TreePath& path, int levels, std::vector<TreePath>& opened);
    // The rows [lo, hi) are what shows under `node`; after open_below() more
    // do. Brings them in -- one splice and one notice per run of new rows --
    // and says that the opened ones that show changed.
    void show_opened(const TreePath& node, int lo, int hi, const std::vector<TreePath>& opened);
    static bool under(const TreePath& p, const TreePath& parent);
    void shift(const TreePath& parent, int from, int by);

    // The rows [lo, hi) of the children first..last of `parent` and everything
    // under them: one run, found by binary search (the rows are in path order).
    void block_rows(const TreePath& parent, int first, int last, int& lo, int& hi) const;

    // expandKey's: what is open, by keys from the top, as of the last change --
    // each open node's keys beside its path, moved along with open_ (shift(),
    // tree_moved()), so a change asks key_of only for the nodes it opened,
    // renamed or moved. It was every open node's keys again on every change.
    std::vector<std::string> keys_of(const TreePath& p) const;
    void keep_keys();                               // keyed_ in step with open_
    void rekey_under(const TreePath& node);         // node and every open one under it
    void reopen_by_keys();
    std::map<TreePath, std::vector<std::string>> keyed_;
};

template <class Row>
class TreeRows final : public Model<Row>, public TreeRowsBase
{
public:
    TreeRows() = default;
    ~TreeRows() override
    {
        if (src_)
            src_->unlisten(this);
    }

    void set_source(TreeModel<Row>* m)
    {
        tree_ = m;
        attach(m);
    }

    TreeModel<Row>* model() const { return tree_; }

    int count() const override { return rows_count(); }
    const Row& row(int i) const override { return tree_->node(rows_[(size_t)i].path); }

    void expand(int row) { expand_row(row, 1); }
    void collapse(int row) { collapse_row(row, false); }
    void toggle_expanded(int row)
    {
        if (is_expanded(row))
            collapse(row);
        else
            expand(row);
    }

    // Every level, or `levels` of them, below a row; row -1 is every top-level node.
    void expand_recursively(int row, int levels = -1) { expand_row(row, levels); }
    void collapse_recursively(int row) { collapse_row(row, true); }

protected:
    void rows_inserted(int first, int last) override { this->inserted(first, last); }
    void rows_removed(int first, int last) override { this->removed(first, last); }
    void rows_changed(int first, int last, uint64_t fields) override { this->changed(first, last, fields); }
    void rows_reset() override { this->reset(); }

private:
    TreeModel<Row>* tree_ = nullptr;
};

// The children of one node of a tree, as a flat model -- what a DelegateModel's
// `rootIndex` shows of a tree<T>. The tree's notices about that
// node's children become rows inserted, removed and changed. The node is
// followed as a lasting index is: siblings coming or
// going before it, or a move that takes it along, change its path and not
// what is shown; the node itself going takes the view back to the top
// (review 2026-11-02g -- it kept the path and showed another node's children).
template <class Row>
class TreeChildren final : public Model<Row>, public TreeListener
{
public:
    ~TreeChildren() override
    {
        if (tree_)
            tree_->unlisten(this);
    }

    void set_tree(TreeModel<Row>* t)
    {
        if (t == tree_)
            return;
        if (tree_)
            tree_->unlisten(this);
        tree_ = t;
        if (tree_)
            tree_->listen(this);
        this->reset();
    }

    void set_root(const TreePath& p)
    {
        if (p == root_)
            return;
        root_ = p;
        this->reset();
    }
    const TreePath& root() const { return root_; }

    int count() const override { return tree_ ? tree_->child_count(root_) : 0; }
    const Row& row(int i) const override
    {
        TreePath p = root_;
        p.push_back(i);
        return tree_->node(p);
    }

    void tree_inserted(const TreePath& parent, int first, int last) override
    {
        if (parent == root_)
            this->inserted(first, last);
        else if (above(parent) && root_[parent.size()] >= first)
            root_[parent.size()] += last - first + 1;   // the same node, further along
    }
    void tree_removed(const TreePath& parent, int first, int last) override
    {
        if (parent == root_)
        {
            this->removed(first, last);
            return;
        }
        if (!above(parent))
            return;
        int& at = root_[parent.size()];
        if (at > last)
            at -= last - first + 1;   // the same node, nearer the front
        else if (at >= first)
        {
            root_.clear();   // it went: the top, as a rootIndex that names nothing
            this->reset();
        }
    }
    void tree_moved(const TreePath& from, int first, int last, const TreePath& to, int child) override
    {
        // Where the node shown is now, by the rule TreeRows uses; its children
        // are the same rows unless it is a parent of the block.
        const int    k = last - first + 1;
        const size_t d = from.size();
        auto in_from = [&](const TreePath& p) {
            return p.size() > d && std::equal(from.begin(), from.end(), p.begin());
        };
        auto take_out = [&](TreePath p) {
            if (in_from(p) && p[d] > last)
                p[d] -= k;
            return p;
        };
        const TreePath dest    = take_out(to);
        const size_t   dd      = dest.size();
        const int      dest_at = (to == from && child > last) ? child - k : child;
        TreePath       now;
        if (in_from(root_) && root_[d] >= first && root_[d] <= last)
        {
            now = dest;
            now.push_back(dest_at + (root_[d] - first));
            now.insert(now.end(), root_.begin() + (long)d + 1, root_.end());
        }
        else
        {
            now = take_out(root_);
            if (now.size() > dd && std::equal(dest.begin(), dest.end(), now.begin()) && now[dd] >= dest_at)
                now[dd] += k;
        }
        const bool touches = from == root_ || to == root_;
        root_ = now;
        if (touches)
            this->reset();   // rows left or came under it
    }
    void tree_changed(const TreePath& node, uint64_t fields) override
    {
        if (node.size() == root_.size() + 1 && std::equal(root_.begin(), root_.end(), node.begin()))
            this->changed(node.back(), node.back(), fields);
    }
    void tree_reset() override { this->reset(); }
    void tree_gone() override
    {
        tree_ = nullptr;
        this->reset();
    }

private:
    // Whether `p` is a node on the way to the root, whose children moving can
    // move the root itself.
    bool above(const TreePath& p) const
    {
        return p.size() < root_.size() && std::equal(p.begin(), p.end(), root_.begin());
    }

    TreeModel<Row>* tree_ = nullptr;
    TreePath        root_;
};

} // namespace dil
